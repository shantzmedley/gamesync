#include "mario/core/LevelIO.hpp"
#include "mario/core/LevelStore.hpp"
#include "mario/editor/EditorPlayIntegration.hpp"
#include "mario/editor/EditorSession.hpp"
#include "mario/editor/INetworkPlaySession.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using mario::core::LevelIO;
using mario::core::ProjectPaths;
using mario::editor::EditorPlayIntegration;
using mario::editor::PlayConnectionState;
using mario::editor::ViewportInputState;

std::filesystem::path uniqueTestPath(const std::string& stem) {
    static std::atomic<std::uint64_t> counter{0};
    return std::filesystem::current_path() /
           (stem + "_" + std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()) + "_" +
            std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
}

void require(const bool condition, const std::string& message) {
    if (!condition) { throw std::runtime_error(message); }
}

template <typename Predicate>
void pumpUntil(EditorPlayIntegration& integration, Predicate&& predicate, const std::string& failure) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!predicate() && std::chrono::steady_clock::now() < deadline) {
        integration.pump(1.0F / 60.0F);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    require(predicate(), failure + ": " + integration.status());
}

float localPlayerX(const EditorPlayIntegration& integration) {
    const auto playerId = integration.localPlayerId();
    const auto snapshot = integration.latestSnapshot();
    require(playerId.has_value(), "Local player ID is unavailable");
    require(snapshot.has_value(), "Play snapshot is unavailable");
    for (const auto& entity : snapshot->entities) {
        if (entity.id == *playerId) { return entity.x; }
    }
    throw std::runtime_error("Local player is missing from snapshot");
}

void testLoopbackAndIsolation(const ProjectPaths& paths) {
    auto world = LevelIO::loadLevelFile(paths.levelFile(), paths).activeScene().world;
    const auto authoringBefore = LevelIO::saveString(world, paths);
    const auto objectCount = world.objects().size();

    EditorPlayIntegration integration{mario::editor::createDefaultNetworkPlaySession()};
    require(integration.available(), "SyncVibe adapter is unavailable");
    std::string error;
    require(integration.startLocalHost(error), "Local host failed to start: " + error);
    require(integration.running(), "Integration is not running after successful start");
    require(integration.boundPort().value_or(0) != 0, "Local host has no bound port");

    pumpUntil(
        integration,
        [&] { return integration.localPlayerId().has_value() && integration.latestSnapshot().has_value(); },
        "Loopback client never reached assigned state");
    require(integration.state().connection == PlayConnectionState::Assigned,
            "Integration did not report assigned/playing state");

    const auto proxies = integration.runtimePlayers();
    require(!proxies.empty(), "Presentation path did not produce runtime proxies");
    require(std::any_of(proxies.begin(), proxies.end(), [](const auto& proxy) { return proxy.local; }),
            "Presentation path did not identify the local player");
    require(world.objects().size() == objectCount, "Presentation proxies entered the authoring world");

    const float initialX = localPlayerX(integration);
    ViewportInputState rightInput;
    rightInput.hovered = true;
    rightInput.moveRight = true;
    integration.submitViewportInput(rightInput);
    pumpUntil(
        integration, [&] { return localPlayerX(integration) > initialX; },
        "Rightward input did not increase authoritative X");
    const float releaseX = localPlayerX(integration);

    ViewportInputState released;
    released.focused = true;
    integration.submitViewportInput(released);
    for (int index = 0; index < 12; ++index) { integration.pump(1.0F / 60.0F); }
    require(std::abs(localPlayerX(integration) - releaseX) < 0.001F,
            "Authoritative X continued moving after zero input release");

    const auto stopStart = std::chrono::steady_clock::now();
    integration.stop();
    integration.stop();
    const auto stopDuration = std::chrono::steady_clock::now() - stopStart;
    require(stopDuration < std::chrono::seconds(1), "Stop was not bounded");
    require(!integration.running(), "Integration remained running after Stop");
    require(integration.runtimePlayers().empty(), "Stopped integration retained runtime presentation proxies");

    require(world.objects().size() == objectCount, "Runtime changed authoring object count");
    require(LevelIO::saveString(world, paths) == authoringBefore, "Runtime changed authoring world data");

    const auto roundTripPath = uniqueTestPath("mario_network_authoring_roundtrip.json");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code errorCode;
            std::filesystem::remove(path, errorCode);
        }
    } cleanup{roundTripPath};
    LevelIO::saveFile(roundTripPath, world, paths);
    const auto reloaded = LevelIO::loadFile(roundTripPath, paths);
    require(reloaded.objects().size() == objectCount, "Runtime proxies entered saved authoring object data");
    require(LevelIO::saveString(reloaded, paths) == authoringBefore, "Stop/save round trip changed authoring data");
}

void testInputPolicy() {
    ViewportInputState diagonal;
    diagonal.hovered = true;
    diagonal.moveRight = true;
    diagonal.moveUp = true;
    const auto normalized = mario::editor::normalizedViewportInput(diagonal, true);
    require(std::abs(std::hypot(normalized.x, normalized.y) - 1.0F) < 0.0001F,
            "Diagonal viewport input was not normalized");
    require(normalized.x > 0.0F && normalized.y > 0.0F, "Diagonal viewport input has the wrong direction");

    ViewportInputState inactive = diagonal;
    inactive.hovered = false;
    inactive.focused = false;
    const auto suppressed = mario::editor::normalizedViewportInput(inactive, true);
    require(suppressed.x == 0.0F && suppressed.y == 0.0F, "Inactive viewport leaked gameplay input");

    diagonal.hovered = false;
    diagonal.focused = true;
    const auto focused = mario::editor::normalizedViewportInput(diagonal, true);
    require(focused.x > 0.0F && focused.y > 0.0F, "Focused viewport did not accept gameplay input");

    const auto stopped = mario::editor::normalizedViewportInput(diagonal, false);
    require(stopped.x == 0.0F && stopped.y == 0.0F, "Stopped Play mode accepted gameplay input");
}

void testFailuresSurfaceErrors() {
    EditorPlayIntegration unavailable{mario::editor::createUnavailableNetworkPlaySession()};
    std::string error;
    require(!unavailable.startLocalHost(error), "Unavailable adapter unexpectedly started");
    require(!error.empty(), "Unavailable adapter did not surface an error");

    EditorPlayIntegration invalid{mario::editor::createDefaultNetworkPlaySession()};
    error.clear();
    require(!invalid.startClient("", 0, error), "Invalid remote client configuration unexpectedly started");
    require(!invalid.running(), "Failed start reported a running session");
    require(!error.empty(), "Failed start did not surface an error");
    require(invalid.state().connection == PlayConnectionState::Error, "Failed start did not retain error state");
}

void testCheckedInLevelScenePortals(const ProjectPaths& paths) {
    mario::editor::EditorSession session{std::make_unique<mario::core::FileLevelStore>(paths),
                                         mario::editor::createDefaultNetworkPlaySession()};
    require(session.loadLevel(), "Failed to load checked-in level: " + session.status());
    require(session.switchScene(1), "Failed to select Main before testing scene portals");
    require(session.startLocalPlay(), "Failed to start local SyncVibe play: " + session.status());

    const auto localPos = [&]() -> std::optional<mario::core::Vec2> {
        for (const auto& player : session.renderPlayers()) {
            if (player.local) { return player.position.xy(); }
        }
        return std::nullopt;
    };

    // Wait for local player assignment from SyncVibe.
    const auto waitDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!localPos().has_value() && std::chrono::steady_clock::now() < waitDeadline) {
        session.update(1.0F / 60.0F);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    require(localPos().has_value(), "SyncVibe never assigned local player");

    // Walk toward the square portal on Main until Scene 3 loads.
    const auto walkToward = [&](const mario::core::Vec2 target, const mario::core::StableId expectedScene) {
        mario::core::Vec2 lastPos = *localPos();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (session.activeScene().id != expectedScene && std::chrono::steady_clock::now() < deadline) {
            const auto pos = *localPos();
            lastPos = pos;
            ViewportInputState input;
            input.focused = true;
            if (pos.x + 8.0F < target.x) { input.leftStick.x = 0.75F; }
            if (pos.x - 8.0F > target.x) { input.leftStick.x = -0.75F; }
            if (pos.y + 8.0F < target.y) { input.leftStick.y = 0.75F; }
            if (pos.y - 8.0F > target.y) { input.leftStick.y = -0.75F; }
            session.submitInput(input);
            session.update(1.0F / 60.0F);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(session.activeScene().id == expectedScene,
                "Player never transitioned to scene " + std::to_string(expectedScene) +
                    " (stopped at scene " + std::to_string(session.activeScene().id) + ", pos " +
                    std::to_string(lastPos.x) + "," + std::to_string(lastPos.y) + ")");
        return lastPos;
    };

    const auto posAtForwardPortal = walkToward({0.0F, 384.0F}, 7);
    const auto posInScene3 = *localPos();
    require(std::abs(posInScene3.x - posAtForwardPortal.x) < 10.0F &&
                std::abs(posInScene3.y - posAtForwardPortal.y) < 10.0F,
            "Player position was not preserved when entering Scene 3");

    // Walk toward the square portal on Scene 3 until Main loads.
    const auto posAtReturnPortal = walkToward({864.0F, 160.0F}, 1);
    const auto posBackInMain = *localPos();
    require(std::abs(posBackInMain.x - posAtReturnPortal.x) < 10.0F &&
                std::abs(posBackInMain.y - posAtReturnPortal.y) < 10.0F,
            "Player position was not preserved when returning to Main");

    session.stopPlay();
}

void testHostClientSceneVisibility(const ProjectPaths& paths) {
    mario::editor::EditorSession host{std::make_unique<mario::core::FileLevelStore>(paths),
                                      mario::editor::createDefaultNetworkPlaySession()};
    mario::editor::EditorSession client{std::make_unique<mario::core::FileLevelStore>(paths),
                                        mario::editor::createDefaultNetworkPlaySession()};
    require(host.loadLevel(), "Host failed to load level");
    require(client.loadLevel(), "Client failed to load level");
    require(host.playReplicatesScenes(), "SyncVibe session must report scene replication");
    require(host.switchScene(1), "Host failed to select Main");
    require(client.switchScene(1), "Client failed to select Main");

    require(host.startHost(0), "Host failed to start: " + host.status());
    const auto port = host.playState().port;
    require(port != 0, "Host did not bind an ephemeral port");
    require(client.startJoin("127.0.0.1", port), "Client failed to join: " + client.status());

    const auto pumpBothUntil = [&](auto&& predicate, const std::string& failure) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!predicate() && std::chrono::steady_clock::now() < deadline) {
            host.update(1.0F / 60.0F);
            client.update(1.0F / 60.0F);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(predicate(), failure);
    };

    // Both in Main (id 1): each sees both players.
    pumpBothUntil(
        [&] { return host.renderPlayers().size() == 2 && client.renderPlayers().size() == 2; },
        "Host and client did not both see 2 players in the same scene");

    // Client switches to Scene 3 (id 7): neither sees the other.
    require(client.switchScene(7), "Client failed to switch to Scene 3");
    pumpBothUntil(
        [&] {
            return host.renderPlayers().size() == 1 && host.renderPlayers().front().local &&
                   client.renderPlayers().size() == 1 && client.renderPlayers().front().local;
        },
        "Host and client remained visible to each other across different scenes");

    // Host switches to Scene 3 (id 7): both see each other again.
    require(host.switchScene(7), "Host failed to switch to Scene 3");
    pumpBothUntil(
        [&] { return host.renderPlayers().size() == 2 && client.renderPlayers().size() == 2; },
        "Host and client did not reappear after entering the same scene");

    client.stopPlay();
    host.stopPlay();
}

} // namespace

int main() {
    try {
        const ProjectPaths paths{std::filesystem::path{MARIO_SOURCE_DIR}};
        testLoopbackAndIsolation(paths);
        testInputPolicy();
        testFailuresSurfaceErrors();
        testCheckedInLevelScenePortals(paths);
        testHostClientSceneVisibility(paths);
        std::cout << "All Mario network play tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Mario network play tests failed: " << error.what() << '\n';
        return 1;
    }
}
