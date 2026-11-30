#include "FakeNetworkPlaySession.hpp"

#include <cmath>
#include <utility>

namespace mario::editor::testing {

std::shared_ptr<FakeNetwork::Server> FakeNetwork::createServer(const std::uint16_t requestedPort) {
    const std::uint16_t port = requestedPort == 0 ? nextEphemeralPort_++ : requestedPort;
    if (servers_.contains(port)) {
        return nullptr;
    }
    auto server = std::make_shared<Server>();
    server->port = port;
    servers_[port] = server;
    return server;
}

std::shared_ptr<FakeNetwork::Server> FakeNetwork::findServer(const std::uint16_t port) const {
    const auto found = servers_.find(port);
    return found == servers_.end() ? nullptr : found->second;
}

void FakeNetwork::removeServer(const std::uint16_t port) {
    servers_.erase(port);
}

FakeNetworkPlaySession::FakeNetworkPlaySession(std::shared_ptr<FakeNetwork> network)
    : network_(std::move(network)) {}

FakeNetworkPlaySession::~FakeNetworkPlaySession() {
    stop();
}

bool FakeNetworkPlaySession::available() const noexcept {
    return true;
}

bool FakeNetworkPlaySession::running() const noexcept {
    return server_ != nullptr;
}

std::string FakeNetworkPlaySession::status() const {
    return state_.status;
}

PlaySessionState FakeNetworkPlaySession::state() const {
    return state_;
}

bool FakeNetworkPlaySession::start(const PlaySessionConfig& config, std::string& error) {
    stop();
    state_ = {};
    state_.role = config.role;
    if (network_->failNextStart) {
        network_->failNextStart = false;
        error = network_->failMessage;
        state_.connection = PlayConnectionState::Error;
        state_.status = error;
        state_.latestError = error;
        return false;
    }

    if (config.role == PlaySessionRole::Host) {
        server_ = network_->createServer(config.port);
        if (!server_) {
            error = "Server start failed: port in use";
        }
        ownsServer_ = true;
        state_.endpoint = "127.0.0.1";
    } else {
        if (config.host.empty() || config.port == 0) {
            error = "Client start failed: host and port are required";
        } else {
            server_ = network_->findServer(config.port);
            if (!server_) {
                error = "Client start failed: no server on port " + std::to_string(config.port);
            }
        }
        state_.endpoint = config.host;
    }
    if (!server_) {
        ownsServer_ = false;
        state_.connection = PlayConnectionState::Error;
        state_.status = error;
        state_.latestError = error;
        return false;
    }

    const auto id = server_->nextPlayerId++;
    PlayEntityState player;
    player.id = id;
    player.sceneId = scene_.sceneId;
    server_->players[id] = player;
    server_->inputs[id] = {};
    server_->planes[id] = scene_.plane;
    playerId_ = id;
    state_.port = server_->port;
    state_.connected = true;
    state_.assigned = true;
    state_.connection = PlayConnectionState::Assigned;
    state_.status = "Playing";
    events_.push_back({PlaySessionEventKind::PlayerAssigned, "Assigned player " + std::to_string(id)});
    error.clear();
    return true;
}

void FakeNetworkPlaySession::pump(const float deltaSeconds) {
    if (!server_) {
        return;
    }
    ++pumpCount_;
    server_->inputs[*playerId_] = input_;
    // Only the hosting session advances the simulation, like the real server.
    if (ownsServer_) {
        for (auto& [id, player] : server_->players) {
            const auto input = server_->inputs[id];
            const float step = server_->movementSpeed * deltaSeconds;
            player.x += input.x * step;
            if (server_->planes[id] == PlayPlane::XZ) {
                player.z -= input.y * step;
            } else {
                player.y += input.y * step;
            }
        }
        ++server_->tick;
    }
    state_.tick = server_->tick;
}

void FakeNetworkPlaySession::submitInput(const PlayInput input) {
    if (!server_) {
        return;
    }
    const float length = std::hypot(input.x, input.y);
    input_ = length > 1.0F ? PlayInput{input.x / length, input.y / length} : input;
}

void FakeNetworkPlaySession::setLocalScene(const PlaySceneBinding scene) {
    scene_ = scene;
    if (server_ && playerId_) {
        server_->players[*playerId_].sceneId = scene.sceneId;
        server_->planes[*playerId_] = scene.plane;
    }
}

bool FakeNetworkPlaySession::replicatesScenes() const noexcept {
    return true;
}

void FakeNetworkPlaySession::stop() noexcept {
    if (server_ && playerId_) {
        server_->players.erase(*playerId_);
        server_->inputs.erase(*playerId_);
        server_->planes.erase(*playerId_);
    }
    if (server_ && ownsServer_ && network_) {
        network_->removeServer(server_->port);
    }
    server_.reset();
    ownsServer_ = false;
    playerId_.reset();
    input_ = {};
    state_.connected = false;
    state_.assigned = false;
    state_.connection = PlayConnectionState::Stopped;
    state_.status = "Stopped";
    state_.tick = 0;
}

std::optional<std::uint16_t> FakeNetworkPlaySession::boundPort() const {
    return server_ ? std::optional<std::uint16_t>{server_->port} : std::nullopt;
}

std::optional<std::uint32_t> FakeNetworkPlaySession::localPlayerId() const {
    return playerId_;
}

std::optional<PlaySnapshot> FakeNetworkPlaySession::latestSnapshot() const {
    if (!server_) {
        return std::nullopt;
    }
    PlaySnapshot snapshot;
    snapshot.tick = server_->tick;
    for (const auto& [id, player] : server_->players) {
        snapshot.entities.push_back(player);
    }
    return snapshot;
}

std::vector<PlaySessionEvent> FakeNetworkPlaySession::drainEvents() {
    std::vector<PlaySessionEvent> result;
    result.swap(events_);
    return result;
}

PlayInput FakeNetworkPlaySession::lastSubmittedInput() const noexcept {
    return input_;
}

int FakeNetworkPlaySession::pumpCount() const noexcept {
    return pumpCount_;
}

} // namespace mario::editor::testing
