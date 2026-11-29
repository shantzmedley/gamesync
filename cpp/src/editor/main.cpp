#include "EditorApp.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

#include "EditorApp.hpp"
#include "mario/core/LevelIO.hpp"
#include "mario/editor/EditorPlayIntegration.hpp"
#include "mario/editor/INetworkPlaySession.hpp"

namespace {

float findLocalX(const mario::editor::EditorPlayIntegration& integration) {
    const auto playerId = integration.localPlayerId();
    const auto snapshot = integration.latestSnapshot();
    if (!playerId.has_value() || !snapshot.has_value()) {
        throw std::runtime_error("local player snapshot is unavailable");
    }
    for (const auto& entity : snapshot->entities) {
        if (entity.id == *playerId) {
            return entity.x;
        }
    }
    throw std::runtime_error("local player is missing from the snapshot");
}

int runNetworkSmoke(const std::filesystem::path& projectRoot) {
    try {
        const mario::core::ProjectPaths paths{projectRoot};
        const auto world = mario::core::LevelIO::loadFile(paths.levelFile(), paths);
        const auto authoringBefore = mario::core::LevelIO::saveString(world, paths);

        auto smokeWorld = world;
        mario::editor::EditorPlayIntegration integration{
            smokeWorld,
            mario::editor::createDefaultNetworkPlaySession()};
        std::string error;
        if (!integration.startLocalHost(error)) {
            throw std::runtime_error("Play failed to start: " + error);
        }

        const auto assignmentDeadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while ((!integration.localPlayerId() || !integration.latestSnapshot()) &&
               std::chrono::steady_clock::now() < assignmentDeadline) {
            integration.pump(1.0F / 60.0F);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const float initialX = findLocalX(integration);

        bool moved = false;
        const auto movementDeadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!moved && std::chrono::steady_clock::now() < movementDeadline) {
            mario::editor::ViewportInputState input;
            input.hovered = true;
            input.moveRight = true;
            integration.submitViewportInput(input);
            integration.pump(1.0F / 60.0F);
            moved = findLocalX(integration) > initialX;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!moved) {
            throw std::runtime_error("right input did not move the authoritative player");
        }

        mario::editor::ViewportInputState released;
        released.hovered = true;
        const float releaseX = findLocalX(integration);
        integration.submitViewportInput(released);
        for (int index = 0; index < 8; ++index) {
            integration.pump(1.0F / 60.0F);
        }
        if (std::abs(findLocalX(integration) - releaseX) >= 0.001F) {
            throw std::runtime_error(
                "authoritative player continued moving after input release");
        }
        integration.stop();
        integration.stop();

        const auto authoringAfter =
            mario::core::LevelIO::saveString(integration.authoringWorld(), paths);
        if (authoringAfter != authoringBefore) {
            throw std::runtime_error("runtime players leaked into authoring level data");
        }
        std::cout << "Mario network smoke passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Mario network smoke failed: " << error.what() << '\n';
        return 1;
    }
}

} // namespace

namespace {

std::optional<float> entityX(
    const mario::editor::EditorPlayIntegration& integration,
    const std::uint32_t id) {
    const auto snapshot = integration.latestSnapshot();
    if (!snapshot.has_value()) {
        return std::nullopt;
    }
    for (const auto& entity : snapshot->entities) {
        if (entity.id == id) {
            return entity.x;
        }
    }
    return std::nullopt;
}

int runTwoPlayerSmoke(const std::filesystem::path& projectRoot) {
    try {
        const mario::core::ProjectPaths paths{projectRoot};
        auto hostWorld = mario::core::LevelIO::loadFile(paths.levelFile(), paths);
        auto clientWorld = hostWorld;
        mario::editor::EditorPlayIntegration host{
            hostWorld, mario::editor::createDefaultNetworkPlaySession()};
        mario::editor::EditorPlayIntegration client{
            clientWorld, mario::editor::createDefaultNetworkPlaySession()};

        std::string error;
        if (!host.startLocalHost(error, 0)) {
            throw std::runtime_error("host failed to start: " + error);
        }
        const auto port = host.boundPort();
        if (!port.has_value()) {
            throw std::runtime_error("host has no bound port");
        }
        if (!client.startClient("127.0.0.1", *port, error)) {
            throw std::runtime_error("client failed to start: " + error);
        }

        const auto pumpBoth = [&host, &client] {
            host.pump(1.0F / 60.0F);
            client.pump(1.0F / 60.0F);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        };

        const auto bothSee = [&host, &client] {
            const auto a = host.latestSnapshot();
            const auto b = client.latestSnapshot();
            return host.localPlayerId() && client.localPlayerId() &&
                a && b && a->entities.size() == 2 && b->entities.size() == 2;
        };
        const auto connectDeadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!bothSee() && std::chrono::steady_clock::now() < connectDeadline) {
            pumpBoth();
        }
        if (!bothSee()) {
            throw std::runtime_error("host and client did not both see two players");
        }

        const auto clientId = *client.localPlayerId();
        const auto startX = entityX(host, clientId);
        if (!startX) {
            throw std::runtime_error("host cannot see the client player");
        }
        bool replicated = false;
        const auto moveDeadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!replicated && std::chrono::steady_clock::now() < moveDeadline) {
            mario::editor::ViewportInputState input;
            input.focused = true;
            input.moveRight = true;
            client.submitViewportInput(input);
            pumpBoth();
            const auto hostView = entityX(host, clientId);
            replicated = hostView && *hostView > *startX + 1.0F;
        }
        if (!replicated) {
            throw std::runtime_error("client movement did not reach the host");
        }

        client.stop();
        host.stop();
        std::cout << "Mario two-player smoke passed (port " << *port << ")\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Mario two-player smoke failed: " << error.what() << '\n';
        return 1;
    }
}

} // namespace

bool parsePort(const std::string& text, std::uint16_t& port) {
    try {
        std::size_t consumed = 0;
        const int value = std::stoi(text, &consumed);
        if (consumed != text.size() || value < 1 || value > 65535) {
            return false;
        }
        port = static_cast<std::uint16_t>(value);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

int usage() {
    std::cerr
        << "Usage: mario_editor [--project <repository-root>] [--smoke-test]\n"
           "                    [--network-smoke-test] [--two-player-smoke-test]\n"
           "                    [--host [port]] [--join <address>[:port]]\n"
           "  --host  start as the server (default port 7777)\n"
           "  --join  connect as a client (default port 7777)\n";
    return 2;
}

int main(int argc, char** argv) {
    std::filesystem::path projectRoot{MARIO_DEFAULT_PROJECT_ROOT};
    int frameLimit = 0;
    bool networkSmoke = false;
    bool twoPlayerSmoke = false;
    mario::editor::EditorRunOptions options;

    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--project" && index + 1 < argc) {
            projectRoot = argv[++index];
        } else if (argument == "--smoke-test") {
            frameLimit = 3;
        } else if (argument == "--network-smoke-test") {
            networkSmoke = true;
        } else if (argument == "--two-player-smoke-test") {
            twoPlayerSmoke = true;
        } else if (argument == "--host") {
            options.autoPlay = mario::editor::AutoPlayMode::Host;
            if (index + 1 < argc && argv[index + 1][0] != '-') {
                if (!parsePort(argv[++index], options.port)) {
                    return usage();
                }
            }
        } else if (argument == "--join" && index + 1 < argc) {
            options.autoPlay = mario::editor::AutoPlayMode::Join;
            const std::string target = argv[++index];
            const auto colon = target.rfind(':');
            if (colon == std::string::npos) {
                options.joinHost = target;
            } else {
                options.joinHost = target.substr(0, colon);
                if (!parsePort(target.substr(colon + 1), options.port)) {
                    return usage();
                }
            }
            if (options.joinHost.empty()) {
                return usage();
            }
        } else {
            return usage();
        }
    }

    if (networkSmoke) {
        return runNetworkSmoke(projectRoot);
    }
    if (twoPlayerSmoke) {
        return runTwoPlayerSmoke(projectRoot);
    }

    options.frameLimit = frameLimit;
    options.persistLevelOnExit = frameLimit == 0;
    options.persistImGuiLayout = frameLimit == 0;
    if (options.autoPlay == mario::editor::AutoPlayMode::Join) {
        // A joining editor must not overwrite the host's level file on exit.
        options.persistLevelOnExit = false;
        options.windowTitle = "Mario C++ Editor - Client";
    } else if (options.autoPlay == mario::editor::AutoPlayMode::Host) {
        options.windowTitle = "Mario C++ Editor - Host";
    }

    mario::editor::EditorApp app{
        std::move(projectRoot),
        mario::editor::createDefaultNetworkPlaySession(),
        std::move(options)};
    return app.run();
}
