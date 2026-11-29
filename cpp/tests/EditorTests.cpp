#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

#include "mario/core/LevelStore.hpp"
#include "mario/editor/CommandLine.hpp"
#include "mario/editor/EditorSession.hpp"
#include "mario/editor/NetworkScenarios.hpp"
#include "mario/editor/Viewport.hpp"
#include "support/FakeNetworkPlaySession.hpp"

using namespace mario;
using namespace mario::editor;
using mario::editor::testing::FakeNetwork;
using mario::editor::testing::FakeNetworkPlaySession;

namespace {

int failures = 0;

void require(const bool condition, const char* expression, const int line) {
    if (!condition) {
        std::cerr << "EditorTests.cpp:" << line << ": requirement failed: " << expression << '\n';
        ++failures;
    }
}

#define REQUIRE(expr) require(static_cast<bool>(expr), #expr, __LINE__)

struct Fixture {
    std::shared_ptr<FakeNetwork> network = std::make_shared<FakeNetwork>();
    core::MemoryLevelStore* store = nullptr;

    std::unique_ptr<EditorSession> makeSession() {
        auto ownedStore = std::make_unique<core::MemoryLevelStore>(core::ProjectPaths{"."});
        store = ownedStore.get();
        auto session = std::make_unique<EditorSession>(
            std::move(ownedStore), std::make_unique<FakeNetworkPlaySession>(network));
        REQUIRE(session->loadLevel());
        return session;
    }
};

void testPlaceSelectAndSave() {
    Fixture fixture;
    auto session = fixture.makeSession();
    REQUIRE(session->levelLoaded());
    REQUIRE(session->world().objects().empty());

    session->beginPlacement(3);
    REQUIRE(session->pendingTile() == std::size_t{3});
    session->clickAt({40.0F, 70.0F});
    REQUIRE(session->world().objects().size() == 1);
    REQUIRE(session->selectedId().has_value());

    session->cancelPlacement();
    REQUIRE(!session->pendingTile());
    REQUIRE(session->selectAt({40.0F, 70.0F}));

    REQUIRE(session->addMovementToSelected() != nullptr);
    REQUIRE(session->selectedObject()->movement() != nullptr);
    REQUIRE(session->removeMovementFromSelected());
    REQUIRE(session->selectedObject()->movement() == nullptr);

    session->setPlayerTile(5);
    REQUIRE(session->world().playerTile() == 5);

    REQUIRE(session->save());
    REQUIRE(fixture.store->saveCount() == 1);

    core::MemoryLevelStore reload{core::ProjectPaths{"."}, fixture.store->contents()};
    const auto world = reload.load();
    REQUIRE(world.objects().size() == 1);
    REQUIRE(world.playerTile() == 5);
}

void testDeleteSelected() {
    Fixture fixture;
    auto session = fixture.makeSession();
    REQUIRE(!session->deleteSelected());
    session->beginPlacement(0);
    session->clickAt({0.0F, 0.0F});
    session->beginPlacement(1);
    session->clickAt({64.0F, 0.0F});
    REQUIRE(session->world().objects().size() == 2);

    REQUIRE(session->selectAt({0.0F, 0.0F}));
    REQUIRE(session->deleteSelected());
    REQUIRE(session->world().objects().size() == 1);
    REQUIRE(!session->selectedId());
    REQUIRE(!session->selectAt({0.0F, 0.0F}));

    REQUIRE(session->selectAt({64.0F, 0.0F}));
    REQUIRE(session->startLocalPlay());
    REQUIRE(!session->deleteSelected());
    REQUIRE(session->world().objects().size() == 1);
    session->stopPlay();

    REQUIRE(session->save());
    core::MemoryLevelStore reload{core::ProjectPaths{"."}, fixture.store->contents()};
    REQUIRE(reload.load().objects().size() == 1);
}

void testSnapToGrid() {
    REQUIRE(snapToGrid(0.0F) == 0.0F);
    REQUIRE(std::fmod(snapToGrid(47.0F), GridSize) == 0.0F);
    REQUIRE(std::fmod(snapToGrid(-47.0F), GridSize) == 0.0F);
}

void testPlayLifecycleAndEditingLock() {
    Fixture fixture;
    auto session = fixture.makeSession();
    session->beginPlacement(0);
    session->clickAt({0.0F, 0.0F});
    REQUIRE(session->addMovementToSelected() != nullptr);
    const auto before = session->renderSprites();

    REQUIRE(session->playAvailable());
    REQUIRE(session->canStartPlay());
    REQUIRE(session->startLocalPlay());
    REQUIRE(session->playing());
    REQUIRE(session->editingLocked());
    REQUIRE(!session->handleEscape() || !session->playing());

    if (!session->playing()) {
        REQUIRE(session->startLocalPlay());
    }
    for (int i = 0; i < 30; ++i) {
        session->update(1.0F / 60.0F);
    }
    REQUIRE(session->playElapsedSeconds() > 0.0);
    REQUIRE(!session->renderPlayers().empty());

    const auto during = session->renderSprites();
    REQUIRE(during.size() == before.size());
    REQUIRE(during.front().position.x != before.front().position.x ||
            during.front().position.y != before.front().position.y);

    const auto objectCount = session->world().objects().size();
    session->beginPlacement(1);
    session->clickAt({200.0F, 200.0F});
    REQUIRE(session->world().objects().size() == objectCount);

    session->stopPlay();
    REQUIRE(!session->playing());
    REQUIRE(!session->editingLocked());
    REQUIRE(session->handleEscape());
}

void testHostAndJoinThroughFakeNetwork() {
    Fixture fixture;
    auto host = fixture.makeSession();
    auto client = fixture.makeSession();
    REQUIRE(host->startHost(7777));
    REQUIRE(client->startJoin("127.0.0.1", 7777));
    for (int i = 0; i < 10; ++i) {
        host->update(1.0F / 60.0F);
        client->update(1.0F / 60.0F);
    }
    REQUIRE(host->renderPlayers().size() == 2);
    REQUIRE(client->renderPlayers().size() == 2);
    client->stopPlay();
    host->stopPlay();
}

void testStartFailures() {
    Fixture fixture;
    auto session = fixture.makeSession();
    REQUIRE(!session->startJoin("127.0.0.1", 1234));
    REQUIRE(!session->playing());

    fixture.network->failNextStart = true;
    REQUIRE(!session->startHost(7777));
    REQUIRE(!session->playing());
    REQUIRE(session->startHost(7777));
}

void testViewport() {
    const ViewportProjection projection{WorldWidth, WorldHeight};
    const core::Vec2 world{100.0F, 64.0F};
    const auto rect = projection.worldToScreen(world, {32.0F, 32.0F});
    const auto back = projection.screenToWorld(rect.x, rect.y + rect.height);
    REQUIRE(std::abs(back.x - world.x) < 0.01F || std::abs(projection.screenToWorld(rect.x, rect.y).x - world.x) < 0.01F);
    REQUIRE(!projection.gridLines(GridSize).empty());

    const auto fitted = fitViewport(2000.0F, 500.0F);
    REQUIRE(fitted.height <= 500.0F);
    REQUIRE(std::abs(fitted.width / fitted.height - ViewAspect) < 0.01F);
}

void testCommandLine() {
    REQUIRE(parsePort("7777") == std::uint16_t{7777});
    REQUIRE(!parsePort("0"));
    REQUIRE(!parsePort("99999"));
    REQUIRE(!parsePort("abc"));

    const auto defaults = parseCommandLine({}, "root");
    REQUIRE(defaults && defaults->mode == CommandMode::Editor);
    REQUIRE(defaults->projectRoot == "root");

    const auto join = parseCommandLine({"--join", "10.0.0.2:9000"}, "root");
    REQUIRE(join && join->options.autoPlay == AutoPlayMode::Join);
    REQUIRE(join->options.joinHost == "10.0.0.2");
    REQUIRE(join->options.port == 9000);
    REQUIRE(!join->options.persistLevelOnExit);

    const auto host = parseCommandLine({"--host", "8000"}, "root");
    REQUIRE(host && host->options.autoPlay == AutoPlayMode::Host);
    REQUIRE(host->options.port == 8000);

    const auto smoke = parseCommandLine({"--two-player-smoke-test"}, "root");
    REQUIRE(smoke && smoke->mode == CommandMode::TwoPlayerSmoke);
    REQUIRE(!parseCommandLine({"--bogus"}, "root"));
}

void testScenariosWithFakeNetwork() {
    const auto network = std::make_shared<FakeNetwork>();
    const SessionFactory factory = [network] {
        return std::make_unique<FakeNetworkPlaySession>(network);
    };
    const core::World world;
    const auto loopback = runLoopbackScenario(world, factory);
    REQUIRE(loopback.passed);
    if (!loopback.passed) {
        std::cerr << loopback.message << '\n';
    }
    const auto twoPlayer = runTwoPlayerScenario(world, factory);
    REQUIRE(twoPlayer.passed);
    if (!twoPlayer.passed) {
        std::cerr << twoPlayer.message << '\n';
    }
}

} // namespace

int main() {
    testPlaceSelectAndSave();
    testDeleteSelected();
    testSnapToGrid();
    testPlayLifecycleAndEditingLock();
    testHostAndJoinThroughFakeNetwork();
    testStartFailures();
    testViewport();
    testCommandLine();
    testScenariosWithFakeNetwork();
    if (failures != 0) {
        std::cerr << failures << " editor test failure(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "Mario editor tests passed\n";
    return EXIT_SUCCESS;
}
