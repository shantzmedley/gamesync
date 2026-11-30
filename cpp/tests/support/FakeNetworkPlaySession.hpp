#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mario/editor/INetworkPlaySession.hpp"

namespace mario::editor::testing {

// An in-process, deterministic stand-in for the SyncVibe server. Sessions
// created from the same FakeNetwork can host and join each other by port,
// with no sockets, threads, or timing involved.
class FakeNetwork {
public:
    struct Server {
        std::uint16_t port = 0;
        std::uint64_t tick = 0;
        std::uint32_t nextPlayerId = 1;
        std::map<std::uint32_t, PlayEntityState> players;
        std::map<std::uint32_t, PlayInput> inputs;
        std::map<std::uint32_t, PlayPlane> planes;
        float movementSpeed = 120.0F;
    };

    std::shared_ptr<Server> createServer(std::uint16_t requestedPort);
    std::shared_ptr<Server> findServer(std::uint16_t port) const;
    void removeServer(std::uint16_t port);

    // Failure injection.
    bool failNextStart = false;
    std::string failMessage = "Injected start failure";

private:
    std::map<std::uint16_t, std::shared_ptr<Server>> servers_;
    std::uint16_t nextEphemeralPort_ = 40000;
};

class FakeNetworkPlaySession final : public INetworkPlaySession {
public:
    explicit FakeNetworkPlaySession(std::shared_ptr<FakeNetwork> network);
    ~FakeNetworkPlaySession() override;

    [[nodiscard]] bool available() const noexcept override;
    [[nodiscard]] bool running() const noexcept override;
    [[nodiscard]] std::string status() const override;
    [[nodiscard]] PlaySessionState state() const override;

    bool start(const PlaySessionConfig& config, std::string& error) override;
    void pump(float deltaSeconds) override;
    void submitInput(PlayInput input) override;
    void setLocalScene(PlaySceneBinding scene) override;
    [[nodiscard]] bool replicatesScenes() const noexcept override;
    void stop() noexcept override;

    [[nodiscard]] std::optional<std::uint16_t> boundPort() const override;
    [[nodiscard]] std::optional<std::uint32_t> localPlayerId() const override;
    [[nodiscard]] std::optional<PlaySnapshot> latestSnapshot() const override;
    [[nodiscard]] std::vector<PlaySessionEvent> drainEvents() override;

    // Inspection for tests.
    [[nodiscard]] PlayInput lastSubmittedInput() const noexcept;
    [[nodiscard]] int pumpCount() const noexcept;

private:
    std::shared_ptr<FakeNetwork> network_;
    std::shared_ptr<FakeNetwork::Server> server_;
    bool ownsServer_ = false;
    std::optional<std::uint32_t> playerId_;
    PlayInput input_{};
    PlaySceneBinding scene_{};
    PlaySessionState state_{};
    std::vector<PlaySessionEvent> events_;
    int pumpCount_ = 0;
};

} // namespace mario::editor::testing
