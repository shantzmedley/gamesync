#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>

#include "mario/core/LevelStore.hpp"
#include "mario/core/Math3D.hpp"
#include "mario/editor/CommandLine.hpp"
#include "mario/editor/EditorSession.hpp"
#include "mario/editor/NetworkScenarios.hpp"
#include "mario/editor/Viewport.hpp"
#include "mario/gamescripts/Script.hpp"
#include "mario/render/Geometry.hpp"
#include "mario/render/RecordingRenderer.hpp"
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

constexpr float Aspect = 16.0F / 9.0F;

bool near(const float a, const float b, const float tolerance = 0.01F) { return std::abs(a - b) <= tolerance; }

struct Fixture {
    std::shared_ptr<FakeNetwork> network = std::make_shared<FakeNetwork>();
    core::MemoryLevelStore* store = nullptr;

    std::unique_ptr<EditorSession> makeSession() {
        auto ownedStore = std::make_unique<core::MemoryLevelStore>(core::ProjectPaths{"."});
        store = ownedStore.get();
        auto session =
            std::make_unique<EditorSession>(std::move(ownedStore), std::make_unique<FakeNetworkPlaySession>(network));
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
    const auto world = reload.load().activeScene().world;
    REQUIRE(world.objects().size() == 1);
    REQUIRE(world.playerTile() == 5);
}

void testAnimatedSpritePlayback() {
    Fixture fixture;
    auto session = fixture.makeSession();
    session->beginPlacement(0);
    session->beginLanternSeedPlacement();
    REQUIRE(!session->pendingTile());
    REQUIRE(session->pendingLanternSeed());
    const auto sheet = session->paths().assetsRoot() / "sprites" / "lantern_seed_idle.png";
    const core::Vec2 cursor{69.0F, 71.0F};
    const auto preview = session->renderSprites(cursor);
    REQUIRE(preview.size() == 1);
    if (!preview.empty()) {
        REQUIRE(preview.front().preview && preview.front().texturePath == sheet);
        REQUIRE(preview.front().position.x == 64.0F && preview.front().position.y == 64.0F);
    }
    session->clickAt(cursor);
    REQUIRE(!session->pendingLanternSeed());
    const auto* object = session->selectedObject();
    REQUIRE(object != nullptr && object->name == "Lantern Seed");
    if (object != nullptr) {
        REQUIRE(object->transform.position.x == 64.0F && object->transform.position.y == 64.0F);
    }
    REQUIRE(session->useSelectedSpriteForPlayer());
    REQUIRE(session->save());
    REQUIRE(session->loadLevel());

    REQUIRE(session->startLocalPlay());
    session->update(0.1F);
    render::RecordingRenderer recorder;
    session->render(recorder, Aspect);
    REQUIRE(recorder.sprites.size() == 2);
    for (const auto& draw : recorder.sprites) {
        REQUIRE(draw.texturePath == sheet);
        REQUIRE(draw.size.x == GridSize && draw.size.y == GridSize);
        REQUIRE(near(draw.textureCoordinates[2].x, 6.0F / 60.0F, 0.0001F));
    }

    session->update(0.91F);
    const auto players = session->renderPlayers();
    REQUIRE(players.size() == 1);
    if (!players.empty()) { REQUIRE(near(players.front().textureCoordinates[2].x, 0.0F, 0.0001F)); }
    session->stopPlay();

    session->setPlayerTile(3);
    REQUIRE(session->save());
    REQUIRE(session->loadLevel());
    REQUIRE(session->startLocalPlay());
    session->update(0.1F);
    recorder.clear();
    session->render(recorder, Aspect);
    REQUIRE(recorder.sprites.size() == 2);
    if (recorder.sprites.size() == 2) {
        REQUIRE(recorder.sprites.back().texturePath.empty());
        REQUIRE(near(recorder.sprites.back().textureCoordinates[2].x, 3.0F / 14.0F, 0.0001F));
    }
    session->stopPlay();
}

void testMaskWardenPlacement() {
    Fixture fixture;
    auto session = fixture.makeSession();
    session->beginLanternSeedPlacement();
    session->beginMaskWardenPlacement();
    REQUIRE(session->pendingMaskWarden());
    REQUIRE(!session->pendingLanternSeed());
    REQUIRE(!session->pendingTile());
    const auto sheet = session->paths().assetsRoot() / "sprites" / "mask_warden_idle_down.png";
    const auto preview = session->renderSprites(core::Vec2{69.0F, 71.0F});
    REQUIRE(preview.size() == 1);
    if (!preview.empty()) {
        REQUIRE(preview.front().preview);
        REQUIRE(preview.front().texturePath == sheet);
        REQUIRE(preview.front().position.x == 64.0F && preview.front().position.y == 64.0F);
    }
    session->cancelPlacement();
    REQUIRE(!session->pendingMaskWarden());
    session->beginMaskWardenPlacement();
    session->clickAt({69.0F, 71.0F});
    REQUIRE(!session->pendingMaskWarden());
    const auto* object = session->selectedObject();
    REQUIRE(object != nullptr && object->name == "Mask Warden");
    if (object != nullptr) {
        REQUIRE(object->transform.position.x == 64.0F && object->transform.position.y == 64.0F);
        REQUIRE(object->spriteRenderer() != nullptr);
    }
    REQUIRE(session->useSelectedSpriteForPlayer());
    REQUIRE(session->save());
    REQUIRE(session->loadLevel());
    REQUIRE(session->startLocalPlay());
    session->update(0.2F);
    const auto sprites = session->renderSprites();
    REQUIRE(sprites.size() == 1);
    if (!sprites.empty()) {
        REQUIRE(sprites.front().texturePath == sheet);
        REQUIRE(near(sprites.front().textureCoordinates[2].x, 1.0F / 18.0F, 0.0001F));
        REQUIRE(sprites.front().size.x == GridSize && sprites.front().size.y == GridSize);
    }
    const auto players = session->renderPlayers();
    REQUIRE(players.size() == 1);
    if (!players.empty()) { REQUIRE(players.front().texturePath.filename() == "mask_warden_idle_down.png"); }
    session->stopPlay();
}

void testForestSpritePlacement() {
    Fixture fixture;
    auto session = fixture.makeSession();
    const auto& palette = session->forestSprites();
    REQUIRE(palette.size() == 64);
    if (palette.size() != 64) { return; }

    constexpr std::size_t LightFloor = 16;
    constexpr std::size_t DarkArch = 32 + 26;
    session->beginForestSpritePlacement(DarkArch);
    REQUIRE(session->pendingForestSprite(DarkArch));
    const auto preview = session->renderSprites(core::Vec2{395.0F, 340.0F});
    REQUIRE(preview.size() == 1);
    if (!preview.empty()) {
        REQUIRE(preview.front().preview);
        REQUIRE(preview.front().texturePath.filename() == "forest_ruins_dark.png");
        REQUIRE(preview.front().size.x == 128.0F);
        REQUIRE(preview.front().textureCoordinates[2].x == 0.25F);
    }

    session->click({0.0F, 0.0F}, Aspect);
    REQUIRE(!session->hasPendingSpritePlacement());
    session->beginForestSpritePlacement(LightFloor);
    session->click({0.0F, 0.0F}, Aspect);
    REQUIRE(session->save());
    REQUIRE(session->loadLevel());

    const auto sprites = session->renderSprites();
    REQUIRE(sprites.size() == 2);
    if (sprites.size() == 2) {
        REQUIRE(sprites[0].texturePath.filename() == "forest_ruins_light.png");
        REQUIRE(sprites[0].size.x == 64.0F && sprites[0].zIndex < sprites[1].zIndex);
        REQUIRE(sprites[1].texturePath.filename() == "forest_ruins_dark.png");
        REQUIRE(sprites[1].size.x == 128.0F);
        REQUIRE(sprites[1].textureCoordinates[2].x == 0.25F);
        REQUIRE(sprites[1].position.x == 384.0F && sprites[1].position.y == 320.0F);
    }
}

void testMaskWardenPlayerAnimation() {
    Fixture fixture;
    auto session = fixture.makeSession();
    session->useMaskWardenForPlayer();
    REQUIRE(session->save());
    REQUIRE(session->loadLevel());
    REQUIRE(session->world().playerSprite().has_value());
    REQUIRE(session->startLocalPlay());

    const auto player = [&]() {
        const auto players = session->renderPlayers();
        REQUIRE(players.size() == 1);
        return players.empty() ? RenderPlayer{} : players.front();
    };
    REQUIRE(player().texturePath.filename() == "mask_warden_idle_down.png");
    session->update(0.5F);
    REQUIRE(near(player().textureCoordinates[2].x, 3.0F / 18.0F, 0.0001F));

    ViewportInputState input;
    input.focused = true;
    input.moveRight = true;
    session->submitInput(input);
    REQUIRE(player().texturePath.filename() == "mask_warden_move_right.png");
    REQUIRE(near(player().textureCoordinates[2].x, 0.0F, 0.0001F));
    session->update(0.2F);
    REQUIRE(near(player().textureCoordinates[2].x, 1.0F / 18.0F, 0.0001F));

    input.moveRight = false;
    input.moveUp = true;
    session->submitInput(input);
    REQUIRE(player().texturePath.filename() == "mask_warden_move_up.png");
    REQUIRE(near(player().textureCoordinates[2].x, 0.0F, 0.0001F));
    input.moveUp = false;
    input.moveLeft = true;
    session->submitInput(input);
    REQUIRE(player().texturePath.filename() == "mask_warden_move_left.png");
    input.moveLeft = false;
    input.moveDown = true;
    session->submitInput(input);
    REQUIRE(player().texturePath.filename() == "mask_warden_move_down.png");

    input.moveDown = false;
    session->submitInput(input);
    REQUIRE(player().texturePath.filename() == "mask_warden_idle_down.png");
    input.leftStick = {-0.9F, 0.3F};
    session->submitInput(input);
    REQUIRE(player().texturePath.filename() == "mask_warden_move_left.png");
    input.focused = false;
    session->submitInput(input);
    REQUIRE(player().texturePath.filename() == "mask_warden_idle_left.png");
    session->stopPlay();

    auto client = fixture.makeSession();
    REQUIRE(session->startHost(7779));
    REQUIRE(client->startJoin("127.0.0.1", 7779));
    session->update(0.1F);
    client->update(0.1F);
    input = {};
    input.focused = true;
    input.moveRight = true;
    session->submitInput(input);
    const auto players = session->renderPlayers();
    REQUIRE(players.size() == 2);
    for (const auto& visible : players) {
        REQUIRE(visible.texturePath.filename() ==
                (visible.local ? "mask_warden_move_right.png" : "mask_warden_idle_down.png"));
    }
    client->stopPlay();
    session->stopPlay();

    session->setPlayerTile(0);
    REQUIRE(session->startLocalPlay());
    REQUIRE(player().texturePath.empty());
    session->stopPlay();
}

void testPlayerAppearanceAcrossScenes() {
    Fixture fixture;
    auto session = fixture.makeSession();
    const auto firstId = session->activeScene().id;
    session->useMaskWardenForPlayer();
    const auto* second = session->addScene("Second", core::SceneKind::TwoD);
    REQUIRE(second != nullptr);
    const auto secondId = second->id;
    session->setPlayerTile(3);
    const auto* third = session->addScene("3D", core::SceneKind::ThreeD);
    REQUIRE(third != nullptr);
    const auto thirdId = third->id;

    const auto localPlayer = [&]() {
        const auto players = session->renderPlayers();
        REQUIRE(players.size() == 1);
        return players.empty() ? RenderPlayer{} : players.front();
    };

    REQUIRE(session->switchScene(firstId));
    REQUIRE(session->startLocalPlay());
    ViewportInputState left;
    left.focused = true;
    left.moveLeft = true;
    session->submitInput(left);
    session->update(0.2F);
    const auto before = localPlayer();
    REQUIRE(before.texturePath.filename() == "mask_warden_move_left.png");
    REQUIRE(session->switchScene(secondId));
    const auto after = localPlayer();
    REQUIRE(after.texturePath == before.texturePath);
    REQUIRE(near(after.textureCoordinates[2].x, before.textureCoordinates[2].x, 0.0001F));
    session->submitInput({});
    REQUIRE(localPlayer().texturePath.filename() == "mask_warden_idle_left.png");
    REQUIRE(session->switchScene(thirdId));
    REQUIRE(session->switchScene(secondId));
    REQUIRE(localPlayer().texturePath.filename() == "mask_warden_idle_left.png");
    session->stopPlay();

    // A new play session uses its starting scene, including the tile fallback.
    REQUIRE(session->startLocalPlay());
    REQUIRE(localPlayer().texturePath.empty());
    REQUIRE(near(localPlayer().textureCoordinates[2].x, 3.0F / 14.0F, 0.0001F));
    REQUIRE(session->switchScene(firstId));
    REQUIRE(localPlayer().texturePath.empty());
    REQUIRE(near(localPlayer().textureCoordinates[2].x, 3.0F / 14.0F, 0.0001F));
    session->stopPlay();

    // Starting in 3D chooses the first 2D scene encountered.
    REQUIRE(session->switchScene(thirdId));
    REQUIRE(session->startLocalPlay());
    REQUIRE(session->switchScene(secondId));
    REQUIRE(session->switchScene(firstId));
    REQUIRE(localPlayer().texturePath.empty());
    REQUIRE(near(localPlayer().textureCoordinates[2].x, 3.0F / 14.0F, 0.0001F));
    session->stopPlay();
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
    REQUIRE(reload.load().activeScene().world.objects().size() == 1);
}

void testSnapToGrid() {
    REQUIRE(snapToGrid(0.0F) == 0.0F);
    REQUIRE(std::fmod(snapToGrid(47.0F), GridSize) == 0.0F);
    REQUIRE(std::fmod(snapToGrid(-47.0F), GridSize) == 0.0F);
    // A custom step snaps to multiples of that step.
    REQUIRE(snapToGrid(47.0F, 16.0F) == 32.0F);
    REQUIRE(snapToGrid(40.0F, 64.0F) == 0.0F);
}

void test2DCamera() {
    Fixture fixture;
    auto session = fixture.makeSession();
    const Camera2D initial = session->camera2D();
    REQUIRE(near(initial.zoom, 1.0F));
    // The default camera centers the level rectangle.
    const core::Vec2 levelCenter{CameraPosition.x + WorldWidth * 0.5F, CameraPosition.y + WorldHeight * 0.5F};
    REQUIRE(near(session->camera2D().center.x, levelCenter.x));
    REQUIRE(near(session->camera2D().center.y, levelCenter.y));

    // The pointer maps onto the corners of the framed level.
    const auto bottomLeft = pointerToWorld2D({-1.0F, -1.0F}, session->camera2D(), Aspect);
    REQUIRE(near(bottomLeft.x, CameraPosition.x, 0.001F));
    REQUIRE(near(bottomLeft.y, CameraPosition.y, 0.001F));

    // Wheel zoom multiplies the zoom, clamped to [0.25, 8].
    session->zoomCamera2D(1.0F, ViewPointer{0.5F, -0.5F});
    REQUIRE(near(session->camera2D().zoom, 1.0F / 1.1F, 0.001F));
    session->zoomCamera2D(-100.0F, std::nullopt);
    REQUIRE(near(session->camera2D().zoom, 8.0F, 0.001F));
    session->zoomCamera2D(100.0F, std::nullopt);
    REQUIRE(near(session->camera2D().zoom, 0.25F, 0.001F));

    // Anchored zoom keeps the world point under the anchor fixed.
    session->resetCamera2D();
    const ViewPointer anchor{0.5F, 0.5F};
    const auto underAnchor = pointerToWorld2D(anchor, session->camera2D(), Aspect);
    session->zoomCamera2D(1.0F, anchor);
    const auto stillUnderAnchor = pointerToWorld2D(anchor, session->camera2D(), Aspect);
    REQUIRE(near(stillUnderAnchor.x, underAnchor.x, 0.01F));
    REQUIRE(near(stillUnderAnchor.y, underAnchor.y, 0.01F));

    // Pan moves the camera center.
    session->panCamera2D(100.0F, 50.0F);
    REQUIRE(!near(session->camera2D().center.x, levelCenter.x, 0.01F));

    session->resetCamera2D();
    REQUIRE(near(session->camera2D().center.x, levelCenter.x, 0.01F));
    REQUIRE(near(session->camera2D().zoom, 1.0F));

    // Snap step cycles through 16, 32, 64.
    REQUIRE(near(session->snapStep(), GridSize));
    session->cycleSnapStep(1);
    REQUIRE(near(session->snapStep(), 64.0F));
    session->cycleSnapStep(1);
    REQUIRE(near(session->snapStep(), 64.0F));
    session->cycleSnapStep(-1);
    session->cycleSnapStep(-1);
    REQUIRE(near(session->snapStep(), 16.0F));
    session->cycleSnapStep(-1);
    REQUIRE(near(session->snapStep(), 16.0F));
    session->setSnapStep(32.0F);

    // Placement snaps to the configured step.
    session->setSnapStep(64.0F);
    session->beginPlacement(2);
    session->clickAt(pointerToWorld2D({-0.5F, -0.5F}, session->camera2D(), Aspect));
    const auto* placed = session->selectedObject();
    REQUIRE(placed != nullptr);
    REQUIRE(std::fmod(placed->transform.position.x, 64.0F) == 0.0F);
    REQUIRE(std::fmod(placed->transform.position.y, 64.0F) == 0.0F);

    // The view scales the whole level rectangle by 1 / zoom: zooming in (a
    // negative wheel notch) shrinks the visible world.
    session->zoomCamera2D(-1.0F, std::nullopt);
    const core::Vec2 size = viewSize2D(session->camera2D().zoom, Aspect);
    REQUIRE(size.x < WorldWidth);
    REQUIRE(size.y < WorldHeight);
    REQUIRE(near(size.x, WorldWidth / session->camera2D().zoom, 0.001F));
    REQUIRE(near(size.y, WorldHeight / session->camera2D().zoom, 0.001F));
}

void testScriptedComponents() {
    using mario::gamescripts::ScriptRegistry;
    Fixture fixture;
    auto session = fixture.makeSession();
    session->beginPlacement(0);
    session->clickAt({0.0F, 0.0F});
    auto* object = session->selectedObject();
    REQUIRE(object != nullptr);

    // Both gamescripts are registered at load time.
    const auto& registry = ScriptRegistry::instance();
    const auto sineType = registry.find("mario.components.SineWaveMovement");
    const auto circularType = registry.find("mario.components.CircularMovement");
    REQUIRE(sineType != nullptr);
    REQUIRE(circularType != nullptr);
    REQUIRE(registry.all().size() >= 2);

    // Attach, edit and remove a sine wave component.
    auto* sine = session->addScriptedToSelected("mario.components.SineWaveMovement");
    REQUIRE(sine != nullptr);
    REQUIRE(object->scriptedMovement() == sine);
    REQUIRE(sine->properties.at("amplitude") == 64.0F);
    REQUIRE(sine->properties.at("frequency") == 1.0F);
    sine->properties["amplitude"] = 32.0F;
    REQUIRE(session->removeScriptedFromSelected());
    REQUIRE(object->scriptedMovement() == nullptr);
    REQUIRE(!session->removeScriptedFromSelected());

    // Attach a circular movement component and check its offsets.
    auto* circular = session->addScriptedToSelected("mario.components.CircularMovement");
    REQUIRE(circular != nullptr);
    REQUIRE(object->scriptedMovement() == circular);
    REQUIRE(circular->properties.at("radius") == 64.0F);
    REQUIRE(circular->properties.at("speed") == 90.0F);
    // A quarter period at 90 deg/s is (0, radius).
    const auto quarter = circularType->offset(circular->properties, 1.0);
    REQUIRE(near(quarter.x, 0.0F, 0.001F));
    REQUIRE(near(quarter.y, 64.0F, 0.001F));

    // Sine wave offsets are vertical and bounded by the amplitude.
    std::map<std::string, float> sineProperties;
    for (const auto& property : sineType->properties) { sineProperties[property.name] = property.default_value; }
    sineProperties["amplitude"] = 32.0F;
    const auto peak = sineType->offset(sineProperties, 0.25);
    REQUIRE(near(peak.x, 0.0F, 0.001F));
    REQUIRE(near(peak.y, 32.0F, 0.001F));

    // Scripted components persist through save and load with their values.
    REQUIRE(session->save());
    core::MemoryLevelStore reload{core::ProjectPaths{"."}, fixture.store->contents()};
    const core::Level reloadedLevel = reload.load();
    const auto& reloaded = reloadedLevel.activeScene().world;
    REQUIRE(reloaded.objects().size() == 1);
    const auto& loaded = reloaded.objects().front();
    REQUIRE(loaded.scriptedMovement() != nullptr);
    REQUIRE(loaded.scriptedMovement()->typeName == "mario.components.CircularMovement");
    REQUIRE(near(loaded.scriptedMovement()->properties.at("radius"), 64.0F, 0.001F));

    // Play applies the circular offset to the rendered position.
    REQUIRE(session->startLocalPlay());
    for (int i = 0; i < 30; ++i) { session->update(1.0F / 60.0F); }
    const auto sprites = session->renderSprites();
    REQUIRE(sprites.size() == 1);
    const auto& sprite = sprites.front();
    // Somewhere along the first 90 degrees of the circle.
    const auto expected = circularType->offset(circular->properties, session->playElapsedSeconds());
    REQUIRE(near(sprite.position.x, expected.x + object->transform.position.x, 0.01F));
    REQUIRE(near(sprite.position.y, expected.y + object->transform.position.y, 0.01F));
    session->stopPlay();
}

void testScriptControlledPlayer() {
    Fixture fixture;
    auto session = fixture.makeSession();
    REQUIRE(session->startLocalPlay());
    REQUIRE(!session->hasPlayerControlScript());
    REQUIRE(!session->setPlayerControlMode(PlayerControlMode::Script));
    REQUIRE(session->playerControlMode() == PlayerControlMode::Human);
    session->stopPlay();

    session->beginPlacement(0);
    session->clickAt({128.0F, 0.0F});
    auto* controller = session->selectedObject();
    REQUIRE(controller != nullptr);
    controller->name = "User";

    auto* script = session->addScriptedToSelected("mario.components.PlayerTargetController");
    REQUIRE(script != nullptr);
    REQUIRE(script->properties.at("arrivalRadius") == 16.0F);
    REQUIRE(session->hasPlayerControlScript());
    REQUIRE(session->startLocalPlay());
    REQUIRE(session->playerControlMode() == PlayerControlMode::Human);
    REQUIRE(session->setPlayerControlMode(PlayerControlMode::Script));

    ViewportInputState input;
    input.focused = true;
    input.moveLeft = true;
    session->submitInput(input);
    session->update(1.0F);
    auto players = session->renderPlayers();
    REQUIRE(players.size() == 1);
    REQUIRE(near(players.front().position.x, 120.0F));
    REQUIRE(near(players.front().position.y, 0.0F));

    session->submitInput(input);
    session->update(1.0F);
    players = session->renderPlayers();
    REQUIRE(players.size() == 1);
    REQUIRE(near(players.front().position.x, 120.0F));

    REQUIRE(session->setPlayerControlMode(PlayerControlMode::Human));
    session->submitInput(input);
    session->update(1.0F);
    players = session->renderPlayers();
    REQUIRE(players.size() == 1);
    REQUIRE(near(players.front().position.x, 0.0F));
    REQUIRE(near(players.front().position.y, 0.0F));

    session->stopPlay();
    REQUIRE(session->playerControlMode() == PlayerControlMode::Human);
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

    if (!session->playing()) { REQUIRE(session->startLocalPlay()); }
    for (int i = 0; i < 30; ++i) { session->update(1.0F / 60.0F); }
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

void testGamepadMovement() {
    Fixture fixture;
    auto session = fixture.makeSession();
    REQUIRE(session->startLocalPlay());

    const auto step = [&](const ViewportInputState& input) {
        session->submitInput(input);
        session->update(1.0F / 60.0F);
        const auto players = session->renderPlayers();
        REQUIRE(players.size() == 1);
        return players.empty() ? core::Vec2{} : players.front().position.xy();
    };

    ViewportInputState input;
    input.focused = true;
    input.leftStick = {0.15F, 0.15F};
    const auto start = step({});
    const auto centered = step(input);
    REQUIRE(near(centered.x, start.x) && near(centered.y, start.y));

    input.leftStick = {0.5F, 0.0F};
    const auto partial = step(input);
    input.leftStick = {1.0F, 0.0F};
    const auto full = step(input);
    REQUIRE(partial.x > centered.x);
    REQUIRE(full.x - partial.x > partial.x - centered.x);
    REQUIRE(near(full.y, centered.y));

    input.leftStick = {1.0F, 1.0F};
    const auto diagonal = step(input);
    REQUIRE(diagonal.x > full.x && diagonal.y > full.y);
    REQUIRE(near(std::hypot(diagonal.x - full.x, diagonal.y - full.y), full.x - partial.x));

    input.moveLeft = true;
    const auto digital = step(input);
    REQUIRE(digital.x < diagonal.x && near(digital.y, diagonal.y));

    input.focused = false;
    const auto unfocused = step(input);
    REQUIRE(near(unfocused.x, digital.x) && near(unfocused.y, digital.y));
    input = {};
    input.focused = true;
    const auto released = step(input);
    REQUIRE(near(released.x, digital.x) && near(released.y, digital.y));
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
    REQUIRE(std::abs(back.x - world.x) < 0.01F ||
            std::abs(projection.screenToWorld(rect.x, rect.y).x - world.x) < 0.01F);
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
    const SessionFactory factory = [network] { return std::make_unique<FakeNetworkPlaySession>(network); };
    const core::Level level;
    const auto loopback = runLoopbackScenario(level, factory);
    REQUIRE(loopback.passed);
    if (!loopback.passed) { std::cerr << loopback.message << '\n'; }
    const auto twoPlayer = runTwoPlayerScenario(level, factory);
    REQUIRE(twoPlayer.passed);
    if (!twoPlayer.passed) { std::cerr << twoPlayer.message << '\n'; }
}

void testScenesAnd3DEditing() {
    Fixture fixture;
    auto session = fixture.makeSession();
    const auto mainId = session->activeScene().id;
    REQUIRE(!session->is3D());
    REQUIRE(!session->removeScene(mainId));
    session->beginPlacement(0);
    session->clickAt({0.0F, 0.0F});
    REQUIRE(session->world().objects().size() == 1);

    const auto* arena = session->addScene("Arena", core::SceneKind::ThreeD);
    REQUIRE(arena != nullptr);
    const auto arenaId = session->activeScene().id;
    REQUIRE(arenaId != mainId);
    REQUIRE(session->is3D());
    REQUIRE(session->world().objects().empty());
    REQUIRE(!session->selectedId());

    // Sprites belong to 2D scenes and meshes to 3D scenes.
    session->beginPlacement(0);
    REQUIRE(!session->pendingTile());
    session->beginMeshPlacement(core::MeshShape::Cube);
    REQUIRE(session->pendingMesh() == core::MeshShape::Cube);
    session->click({0.0F, 0.0F}, Aspect);
    REQUIRE(session->world().objects().size() == 1);
    REQUIRE(!session->pendingMesh());
    const auto* cube = session->selectedObject();
    REQUIRE(cube != nullptr && cube->meshRenderer() != nullptr);
    REQUIRE(cube->transform.position.y == GridSize * 0.5F);
    REQUIRE(std::abs(cube->transform.position.x) <= GridSize);
    REQUIRE(std::abs(cube->transform.position.z) <= GridSize);
    const auto cubePosition = cube->transform.position;

    REQUIRE(!session->selectWithRay({{1000.0F, 500.0F, 1000.0F}, {0.0F, -1.0F, 0.0F}}));
    REQUIRE(!session->selectedId());
    REQUIRE(session->selectWithRay({cubePosition + core::Vec3{0.0F, 500.0F, 0.0F}, {0.0F, -1.0F, 0.0F}}));
    REQUIRE(session->addMovementToSelected() != nullptr);

    const auto placement = meshPlacementPosition(core::MeshShape::Cube, {40.0F, 0.0F, -40.0F});
    REQUIRE(placement.x == 48.0F && placement.y == 16.0F && placement.z == -48.0F);

    session->zoomCamera(0.0001F);
    REQUIRE(session->activeScene().camera.distance == 100.0F);
    session->orbitCamera(0.0F, 500.0F);
    REQUIRE(session->activeScene().camera.pitchDegrees == 85.0F);

    REQUIRE(session->switchScene(mainId));
    REQUIRE(!session->is3D());
    REQUIRE(!session->selectedId());
    REQUIRE(session->world().objects().size() == 1);
    session->beginMeshPlacement(core::MeshShape::Cube);
    REQUIRE(!session->pendingMesh());
    REQUIRE(!session->switchScene(999));

    REQUIRE(session->save());
    core::MemoryLevelStore reload{core::ProjectPaths{"."}, fixture.store->contents()};
    const auto level = reload.load();
    REQUIRE(level.scenes().size() == 2);
    REQUIRE(level.activeSceneId() == mainId);
    REQUIRE(level.find(arenaId)->kind == core::SceneKind::ThreeD);
    REQUIRE(level.find(arenaId)->world.objects().size() == 1);
    REQUIRE(level.find(arenaId)->world.objects().front().movement() != nullptr);
    REQUIRE(level.find(arenaId)->camera.distance == 100.0F);

    REQUIRE(session->startLocalPlay());
    REQUIRE(session->addScene("Blocked", core::SceneKind::TwoD) == nullptr);
    REQUIRE(!session->removeScene(arenaId));
    REQUIRE(session->switchScene(arenaId));
    session->stopPlay();

    REQUIRE(session->removeScene(arenaId));
    REQUIRE(session->level().scenes().size() == 1);
    REQUIRE(session->activeScene().id == mainId);
}

void testSceneRendering() {
    using Command = render::RecordingRenderer::Command;
    Fixture fixture;
    auto session = fixture.makeSession();
    session->beginPlacement(3);
    session->clickAt({64.0F, 96.0F});

    render::RecordingRenderer recorder;
    session->render(recorder, Aspect);
    REQUIRE(recorder.cameras.size() == 1);
    REQUIRE(recorder.commands.front() == Command::Begin);
    REQUIRE(recorder.commands.back() == Command::End);
    REQUIRE(recorder.sprites.size() == 1);
    REQUIRE(recorder.meshes.empty());
    REQUIRE(recorder.sprites.front().position.x == 64.0F);
    REQUIRE(recorder.sprites.front().position.y == 96.0F);
    // Grid first, then the sprite, then its selection outline.
    REQUIRE(recorder.commands[1] == Command::Line);
    REQUIRE(recorder.commands[recorder.commands.size() - 2] == Command::Line);
    const auto gridLines = recorder.lines.size() - 4;
    REQUIRE(gridLines > 20);
    const auto& view = recorder.cameras.front().viewProjection;
    // The default 2D camera still frames the whole level: the world corners sit
    // at the NDC corners.
    const auto bottomLeft2 = core::transformPoint(view, {CameraPosition.x, CameraPosition.y, 0.0F});
    REQUIRE(near(bottomLeft2.x, -1.0F) && near(bottomLeft2.y, -1.0F));
    const auto topRight2 = core::transformPoint(view,
                                                {CameraPosition.x + WorldWidth, CameraPosition.y + WorldHeight, 0.0F});
    REQUIRE(near(topRight2.x, 1.0F) && near(topRight2.y, 1.0F));

    // The pointer maps back to the same world the camera shows.
    const auto pointed = pointerToWorld2D({-1.0F, 1.0F}, session->camera2D(), Aspect);
    REQUIRE(pointed.x == CameraPosition.x && pointed.y == CameraPosition.y + WorldHeight);

    session->beginPlacement(1);
    recorder.clear();
    session->render(recorder, Aspect, ViewPointer{0.0F, 0.0F});
    REQUIRE(recorder.sprites.size() == 2);
    REQUIRE(recorder.sprites.back().tint.a < 1.0F);
    session->cancelPlacement();

    REQUIRE(session->addScene("Arena", core::SceneKind::ThreeD) != nullptr);
    session->beginMeshPlacement(core::MeshShape::Cube);
    REQUIRE(session->placeMeshAt({0.0F, 0.0F, 0.0F}) != nullptr);
    recorder.clear();
    session->render(recorder, Aspect);
    REQUIRE(recorder.sprites.empty());
    REQUIRE(recorder.meshes.size() == 1);
    REQUIRE(recorder.meshes.front().shape == core::MeshShape::Cube);
    const auto& model = recorder.meshes.front().model.m;
    REQUIRE(model[12] == 16.0F && model[13] == 16.0F && model[14] == 16.0F);
    REQUIRE(model[0] == 32.0F);
    // 12 edges outline the selected cube.
    const auto groundLines = recorder.lines.size() - 12;
    REQUIRE(groundLines > 20);
    const auto center =
        core::transformPoint(recorder.cameras.front().viewProjection, session->activeScene().camera.target);
    REQUIRE(near(center.x, 0.0F) && near(center.y, 0.0F));

    session->beginMeshPlacement(core::MeshShape::Plane);
    recorder.clear();
    session->render(recorder, Aspect, ViewPointer{0.0F, 0.0F});
    REQUIRE(recorder.meshes.size() == 2);
    REQUIRE(recorder.meshes.back().shape == core::MeshShape::Plane);
    REQUIRE(recorder.meshes.back().color.a < 1.0F);
    session->cancelPlacement();

    REQUIRE(session->startLocalPlay());
    session->update(1.0F / 60.0F);
    recorder.clear();
    session->render(recorder, Aspect);
    // The local player is drawn as a cube standing on the ground.
    REQUIRE(recorder.meshes.size() == 2);
    REQUIRE(recorder.meshes.back().model.m[13] == 16.0F);
    session->stopPlay();

    std::vector<render::ColorVertex> colorVertices;
    render::appendMesh({core::MeshShape::Cube, {}, {}}, colorVertices);
    REQUIRE(colorVertices.size() == 36);
    render::appendMesh({core::MeshShape::Plane, {}, {}}, colorVertices);
    REQUIRE(colorVertices.size() == 42);
    const auto customMesh = core::parseObjString("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
    render::appendMesh({core::MeshShape::Custom, {}, {}, &customMesh}, colorVertices);
    REQUIRE(colorVertices.size() == 45);
    render::appendLine({{}, {1.0F, 0.0F, 0.0F}, {}}, colorVertices);
    REQUIRE(colorVertices.size() == 47);
    REQUIRE(render::faceLight({0.0F, 1.0F, 0.0F}) > render::faceLight({0.0F, -1.0F, 0.0F}));

    std::vector<render::SpriteVertex> spriteVertices;
    render::SpriteDraw sprite;
    sprite.position = {10.0F, 20.0F, 0.0F};
    sprite.textureCoordinates = core::spriteCoordinatesForTile(0);
    render::appendSprite(sprite, spriteVertices);
    REQUIRE(spriteVertices.size() == 6);
    // First corner is the top-right of the quad and of the first tile.
    REQUIRE(spriteVertices[0].position[0] == 42.0F && spriteVertices[0].position[1] == 52.0F);
    REQUIRE(near(spriteVertices[0].texCoord[0], 16.0F / 224.0F));
    REQUIRE(near(spriteVertices[0].texCoord[1], 0.0F));
}

void testNetworkedScenes() {
    Fixture fixture;
    auto host = fixture.makeSession();
    auto client = fixture.makeSession();
    const auto mainId = host->activeScene().id;
    REQUIRE(host->addScene("Arena", core::SceneKind::ThreeD) != nullptr);
    REQUIRE(client->addScene("Arena", core::SceneKind::ThreeD) != nullptr);
    const auto arenaId = host->activeScene().id;
    REQUIRE(client->activeScene().id == arenaId);
    REQUIRE(host->switchScene(mainId));

    const auto step = [&] {
        host->update(1.0F / 60.0F);
        client->update(1.0F / 60.0F);
    };
    REQUIRE(host->startHost(7777));
    REQUIRE(client->startJoin("127.0.0.1", 7777));
    REQUIRE(host->playReplicatesScenes());
    step();

    // Host is in the 2D scene and the client in the 3D scene.
    REQUIRE(host->renderPlayers().size() == 1);
    REQUIRE(host->renderPlayers().front().local);
    REQUIRE(client->renderPlayers().size() == 1);
    REQUIRE(client->renderPlayers().front().local);

    // Scene changes during play are replicated.
    REQUIRE(host->switchScene(arenaId));
    step();
    REQUIRE(host->renderPlayers().size() == 2);
    REQUIRE(client->renderPlayers().size() == 2);

    ViewportInputState forward;
    forward.focused = true;
    forward.moveUp = true;
    for (int index = 0; index < 30; ++index) {
        client->submitInput(forward);
        step();
    }
    const auto remoteOnHost = [&] {
        for (const auto& player : host->renderPlayers()) {
            if (!player.local) { return player; }
        }
        return RenderPlayer{};
    };
    // In a 3D scene "up" walks away from the camera along the ground.
    auto remote = remoteOnHost();
    REQUIRE(remote.position.z < -1.0F);
    REQUIRE(near(remote.position.y, 0.0F));
    REQUIRE(near(remote.position.x, 0.0F));

    render::RecordingRenderer recorder;
    host->render(recorder, Aspect);
    REQUIRE(recorder.meshes.size() == 2);
    REQUIRE(recorder.sprites.empty());

    // Turning the camera turns the walking direction with it. The host applies
    // a client's input one tick after it is submitted.
    client->orbitCamera(90.0F, 0.0F);
    client->submitInput(forward);
    step();
    const float zBefore = remoteOnHost().position.z;
    for (int index = 0; index < 30; ++index) {
        client->submitInput(forward);
        step();
    }
    remote = remoteOnHost();
    REQUIRE(remote.position.x < -1.0F);
    REQUIRE(near(remote.position.z, zBefore, 0.1F));

    // Both move to the 2D scene, where "up" raises the player.
    client->submitInput({});
    REQUIRE(host->switchScene(mainId));
    REQUIRE(client->switchScene(mainId));
    step();
    const float yBefore = remoteOnHost().position.y;
    for (int index = 0; index < 30; ++index) {
        client->submitInput(forward);
        step();
    }
    REQUIRE(remoteOnHost().position.y > yBefore + 1.0F);
    recorder.clear();
    host->render(recorder, Aspect);
    REQUIRE(recorder.sprites.size() == 2);
    REQUIRE(recorder.meshes.empty());

    client->stopPlay();
    host->stopPlay();
}

void testScenePortalTransitions() {
    Fixture fixture;
    auto session = fixture.makeSession();
    const auto scene1Id = session->activeScene().id;

    // Place portal sprite on scene 1 at (0, 64) targeting scene 2.
    const auto* scene2 = session->addScene("Scene 3", core::SceneKind::TwoD);
    REQUIRE(scene2 != nullptr);
    const auto scene2Id = scene2->id;

    // Place return portal sprite on scene 2 at (96, 64) targeting scene 1.
    session->beginPlacement(1);
    session->clickAt({96.0F, 64.0F});
    auto* returnPortal = session->addScriptedToSelected("mario.components.ScenePortal");
    REQUIRE(returnPortal != nullptr);
    returnPortal->properties["targetSceneId"] = static_cast<float>(scene1Id);

    // Switch back to scene 1 and place forward portal sprite at (0, 64).
    REQUIRE(session->switchScene(scene1Id));
    session->beginPlacement(0);
    session->clickAt({0.0F, 64.0F});
    auto* forwardPortal = session->addScriptedToSelected("mario.components.ScenePortal");
    REQUIRE(forwardPortal != nullptr);
    forwardPortal->properties["targetSceneId"] = static_cast<float>(scene2Id);
    session->useMaskWardenForPlayer();

    // Portal properties survive save/reload.
    REQUIRE(session->save());
    REQUIRE(session->loadLevel());
    REQUIRE(session->activeScene().id == scene1Id);

    REQUIRE(session->startLocalPlay());
    session->update(1.0F / 60.0F);
    REQUIRE(session->activeScene().id == scene1Id);

    const auto localPos = [&] {
        for (const auto& player : session->renderPlayers()) {
            if (player.local) { return player.position.xy(); }
        }
        return core::Vec2{};
    };

    // Walk up from (0, 0) until touching the portal at (0, 64).
    ViewportInputState up;
    up.focused = true;
    up.moveUp = true;
    core::Vec2 touchPos1{};
    for (int step = 0; step < 60 && session->activeScene().id == scene1Id; ++step) {
        session->submitInput(up);
        session->update(1.0F / 60.0F);
        touchPos1 = localPos();
    }
    REQUIRE(session->activeScene().id == scene2Id);
    const auto playersAfterPortal = session->renderPlayers();
    REQUIRE(playersAfterPortal.size() == 1);
    if (!playersAfterPortal.empty()) {
        REQUIRE(playersAfterPortal.front().texturePath.filename() == "mask_warden_move_up.png");
    }
    // Player stays at the exact same position on the new map.
    REQUIRE(near(localPos().x, touchPos1.x, 0.001F));
    REQUIRE(near(localPos().y, touchPos1.y, 0.001F));

    // Walk right from (0, ~34) to touch the return portal at (96, 64).
    ViewportInputState right;
    right.focused = true;
    right.moveRight = true;
    core::Vec2 touchPos2{};
    for (int step = 0; step < 90 && session->activeScene().id == scene2Id; ++step) {
        session->submitInput(right);
        session->update(1.0F / 60.0F);
        touchPos2 = localPos();
    }
    REQUIRE(session->activeScene().id == scene1Id);
    REQUIRE(near(localPos().x, touchPos2.x, 0.001F));
    REQUIRE(near(localPos().y, touchPos2.y, 0.001F));

    // Also verify no ping-pong bounce when arriving directly on top of a portal.
    session->stopPlay();
    REQUIRE(session->switchScene(scene2Id));
    session->beginPlacement(2);
    session->clickAt({0.0F, 64.0F});
    auto* overlappingPortal = session->addScriptedToSelected("mario.components.ScenePortal");
    REQUIRE(overlappingPortal != nullptr);
    overlappingPortal->properties["targetSceneId"] = static_cast<float>(scene1Id);

    REQUIRE(session->switchScene(scene1Id));
    REQUIRE(session->startLocalPlay());
    session->update(1.0F / 60.0F);
    for (int step = 0; step < 60 && session->activeScene().id == scene1Id; ++step) {
        session->submitInput(up);
        session->update(1.0F / 60.0F);
    }
    REQUIRE(session->activeScene().id == scene2Id);
    // Standing still on the overlapping return portal must not bounce back.
    session->submitInput({});
    session->update(1.0F / 60.0F);
    REQUIRE(session->activeScene().id == scene2Id);

    session->stopPlay();
}

void testCustomModelPlacementAndRendering() {
    const auto tempRoot = std::filesystem::temp_directory_path() / "mario_editor_custom_model_test";
    std::error_code error;
    std::filesystem::remove_all(tempRoot, error);
    std::filesystem::create_directories(tempRoot / "assets" / "models");
    {
        std::ofstream out(tempRoot / "assets" / "models" / "pyramid.obj");
        out << "v -1 0 -1\nv 1 0 -1\nv 1 0 1\nv -1 0 1\nv 0 2 0\n"
               "f 1 2 3 4\nf 1 5 2\nf 2 5 3\nf 3 5 4\nf 4 5 1\n";
    }

    const auto network = std::make_shared<FakeNetwork>();
    auto store = std::make_unique<core::MemoryLevelStore>(core::ProjectPaths{tempRoot});
    auto session = std::make_unique<EditorSession>(std::move(store), std::make_unique<FakeNetworkPlaySession>(network));
    REQUIRE(session->loadLevel());

    const auto models = session->availableModels();
    REQUIRE(models.size() == 1);
    REQUIRE(models.front().filename() == "pyramid.obj");

    REQUIRE(session->addScene("ModelArena", core::SceneKind::ThreeD) != nullptr);
    session->beginCustomMeshPlacement(models.front());
    REQUIRE(session->pendingMesh() == core::MeshShape::Custom);
    REQUIRE(session->pendingModel().has_value() && *session->pendingModel() == models.front());

    const auto* placed = session->placeMeshAt({32.0F, 0.0F, 0.0F});
    REQUIRE(placed != nullptr && placed->meshRenderer() != nullptr);
    REQUIRE(placed->meshRenderer()->shape == core::MeshShape::Custom);
    REQUIRE(placed->meshRenderer()->modelPath == models.front());
    REQUIRE(!session->pendingModel().has_value());

    render::RecordingRenderer recorder;
    session->render(recorder, Aspect);
    REQUIRE(recorder.meshes.size() == 1);
    REQUIRE(recorder.meshes.front().shape == core::MeshShape::Custom);
    REQUIRE(recorder.meshes.front().customMesh != nullptr);
    REQUIRE(recorder.meshes.front().customMesh->triangles.size() == 6);

    std::filesystem::remove_all(tempRoot, error);
}

} // namespace

int main() {
    testPlaceSelectAndSave();
    testAnimatedSpritePlayback();
    testMaskWardenPlacement();
    testForestSpritePlacement();
    testMaskWardenPlayerAnimation();
    testPlayerAppearanceAcrossScenes();
    testDeleteSelected();
    testSnapToGrid();
    test2DCamera();
    testPlayLifecycleAndEditingLock();
    testGamepadMovement();
    testHostAndJoinThroughFakeNetwork();
    testStartFailures();
    testViewport();
    testCommandLine();
    testScenariosWithFakeNetwork();
    testScenesAnd3DEditing();
    testScriptedComponents();
    testScriptControlledPlayer();
    testSceneRendering();
    testNetworkedScenes();
    testScenePortalTransitions();
    testCustomModelPlacementAndRendering();
    if (failures != 0) {
        std::cerr << failures << " editor test failure(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "Mario editor tests passed\n";
    return EXIT_SUCCESS;
}
