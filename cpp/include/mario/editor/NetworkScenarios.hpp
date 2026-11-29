#pragma once

#include <functional>
#include <memory>
#include <string>

#include "mario/core/World.hpp"
#include "mario/editor/INetworkPlaySession.hpp"

namespace mario::editor {

using SessionFactory = std::function<std::unique_ptr<INetworkPlaySession>()>;

struct ScenarioOptions {
    // Upper bound on pump iterations before a wait is declared failed.
    int maxPumps = 5000;
    float deltaSeconds = 1.0F / 60.0F;
    // Called between pumps; real networking passes a short sleep, mocks pass nothing.
    std::function<void()> idle;
};

struct ScenarioResult {
    bool passed = false;
    std::string message;
};

// Starts one local host, drives the local player right, releases input, and
// verifies the authoring world is never modified.
[[nodiscard]] ScenarioResult runLoopbackScenario(
    const core::World& world,
    const SessionFactory& factory,
    const ScenarioOptions& options = {});

// Starts a host and a separate client, verifies both see two players, and that
// the client's movement is replicated to the host.
[[nodiscard]] ScenarioResult runTwoPlayerScenario(
    const core::World& world,
    const SessionFactory& factory,
    const ScenarioOptions& options = {});

} // namespace mario::editor
