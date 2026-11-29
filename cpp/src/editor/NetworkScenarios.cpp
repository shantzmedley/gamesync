#include "mario/editor/NetworkScenarios.hpp"

#include <cmath>
#include <optional>
#include <stdexcept>

#include "mario/editor/EditorPlayIntegration.hpp"

namespace mario::editor {
namespace {

class ScenarioFailure final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw ScenarioFailure(message);
    }
}

std::optional<float> entityX(
    const EditorPlayIntegration& integration,
    const std::uint32_t id) {
    const auto snapshot = integration.latestSnapshot();
    if (!snapshot) {
        return std::nullopt;
    }
    for (const auto& entity : snapshot->entities) {
        if (entity.id == id) {
            return entity.x;
        }
    }
    return std::nullopt;
}

std::optional<float> localX(const EditorPlayIntegration& integration) {
    const auto id = integration.localPlayerId();
    return id ? entityX(integration, *id) : std::nullopt;
}

template <typename Pump, typename Predicate>
bool pumpUntil(const ScenarioOptions& options, Pump&& pump, Predicate&& predicate) {
    for (int index = 0; index < options.maxPumps && !predicate(); ++index) {
        pump();
        if (options.idle) {
            options.idle();
        }
    }
    return predicate();
}

std::size_t authoredObjectCount(const core::World& world) {
    return world.objects().size();
}

} // namespace

ScenarioResult runLoopbackScenario(
    const core::World& world,
    const SessionFactory& factory,
    const ScenarioOptions& options) {
    try {
        auto authoring = world;
        const auto objectCount = authoredObjectCount(authoring);
        EditorPlayIntegration integration{authoring, factory()};
        std::string error;
        require(integration.startLocalHost(error), "Play failed to start: " + error);

        const auto pump = [&] { integration.pump(options.deltaSeconds); };
        require(
            pumpUntil(options, pump, [&] { return localX(integration).has_value(); }),
            "local player was never assigned: " + integration.status());
        const float initialX = *localX(integration);

        ViewportInputState right;
        right.hovered = true;
        right.moveRight = true;
        require(
            pumpUntil(
                options,
                [&] {
                    integration.submitViewportInput(right);
                    pump();
                },
                [&] { return localX(integration).value_or(initialX) > initialX; }),
            "right input did not move the authoritative player");

        ViewportInputState released;
        released.hovered = true;
        integration.submitViewportInput(released);
        pump();
        const float releaseX = *localX(integration);
        for (int index = 0; index < 8; ++index) {
            pump();
        }
        require(
            std::abs(localX(integration).value_or(releaseX) - releaseX) < 0.001F,
            "authoritative player continued moving after input release");

        integration.stop();
        integration.stop();
        require(!integration.running(), "session still running after stop");
        require(
            authoredObjectCount(authoring) == objectCount,
            "runtime players leaked into authoring data");
        return {true, "Mario network smoke passed"};
    } catch (const std::exception& error) {
        return {false, std::string("Mario network smoke failed: ") + error.what()};
    }
}

ScenarioResult runTwoPlayerScenario(
    const core::World& world,
    const SessionFactory& factory,
    const ScenarioOptions& options) {
    try {
        auto hostWorld = world;
        auto clientWorld = world;
        EditorPlayIntegration host{hostWorld, factory()};
        EditorPlayIntegration client{clientWorld, factory()};

        std::string error;
        require(host.startLocalHost(error, 0), "host failed to start: " + error);
        const auto port = host.boundPort();
        require(port.has_value(), "host has no bound port");
        require(client.startClient("127.0.0.1", *port, error), "client failed to start: " + error);

        const auto pumpBoth = [&] {
            host.pump(options.deltaSeconds);
            client.pump(options.deltaSeconds);
        };
        const auto bothSeeTwo = [&] {
            const auto a = host.latestSnapshot();
            const auto b = client.latestSnapshot();
            return host.localPlayerId() && client.localPlayerId() &&
                a && b && a->entities.size() == 2 && b->entities.size() == 2;
        };
        require(
            pumpUntil(options, pumpBoth, bothSeeTwo),
            "host and client did not both see two players");

        const auto clientId = *client.localPlayerId();
        const auto startX = entityX(host, clientId);
        require(startX.has_value(), "host cannot see the client player");

        ViewportInputState right;
        right.focused = true;
        right.moveRight = true;
        require(
            pumpUntil(
                options,
                [&] {
                    client.submitViewportInput(right);
                    pumpBoth();
                },
                [&] { return entityX(host, clientId).value_or(*startX) > *startX + 1.0F; }),
            "client movement did not reach the host");

        client.stop();
        host.stop();
        return {
            true,
            "Mario two-player smoke passed (port " + std::to_string(*port) + ")"
        };
    } catch (const std::exception& error) {
        return {false, std::string("Mario two-player smoke failed: ") + error.what()};
    }
}

} // namespace mario::editor
