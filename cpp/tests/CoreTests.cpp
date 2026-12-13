#include "mario/core/LevelIO.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

#include "mario/core/Level.hpp"
#include "mario/core/Math3D.hpp"
#include "mario/core/MeshAsset.hpp"

namespace {

using mario::core::LevelFileOperations;
using mario::core::LevelFormatError;
using mario::core::LevelIO;
using mario::core::ProjectPaths;
using mario::core::UnknownComponent;
using mario::core::World;
using Json = nlohmann::json;

std::filesystem::path uniqueTestPath(const std::string& stem) {
    static std::atomic<std::uint64_t> counter{0};
    return std::filesystem::current_path() /
           (stem + "_" + std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()) + "_" +
            std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
}

void require(const bool condition, const std::string& message) {
    if (!condition) { throw std::runtime_error(message); }
}

template <typename Function> void requireFormatError(Function&& function, const std::string& expectedText) {
    try {
        function();
    } catch (const LevelFormatError& error) {
        require(std::string(error.what()).find(expectedText) != std::string::npos,
                "Format error did not mention '" + expectedText + "': " + error.what());
        return;
    }
    throw std::runtime_error("Expected LevelFormatError containing: " + expectedText);
}

// The checked-in level may be in any supported format, including multi-scene.
World checkedInWorld(const ProjectPaths& paths) {
    return LevelIO::loadLevelFile(paths.levelFile(), paths).activeScene().world;
}

void testCheckedInLevel(const ProjectPaths& paths) {
    // The checked-in level may be empty; it only has to load.
    static_cast<void>(checkedInWorld(paths));

    const std::string legacyLevel = R"([
      {
        "UniqueId": 1,
        "name": "Sprite_Object_Gen",
        "components": [
          {
            "type": "tsea.components.SpriteRenderer",
            "properties": {
              "UniqueId": 2,
              "color": {"x": 1, "y": 1, "z": 1, "w": 1},
              "sprite": {
                "width": 16, "height": 16,
                "texture": {
                  "filepath": "C:\\Users\\Shantz\\old\\assets\\images\\spritesheet.png",
                  "width": 224, "height": 32
                },
                "textureCoords": [
                  {"x": 1, "y": 1}, {"x": 1, "y": 0}, {"x": 0, "y": 0}, {"x": 0, "y": 1}
                ]
              }
            }
          }
        ],
        "transform": {"position": {"x": 0, "y": 0}, "scale": {"x": 32, "y": 32}},
        "zIndex": 0
      },
      {
        "UniqueId": 5,
        "name": "Second",
        "components": [],
        "transform": {"position": {"x": 32, "y": 0}, "scale": {"x": 32, "y": 32}},
        "zIndex": 0
      }
    ])";
    const auto world = LevelIO::loadString(legacyLevel, paths, "legacy-fixture");
    require(world.objects().front().id == 1, "First object ID was not preserved");
    require(world.nextObjectId() == 6, "Next object ID must follow the maximum loaded ID");

    const auto* firstRenderer = world.objects().front().spriteRenderer();
    require(firstRenderer != nullptr, "First object must have a SpriteRenderer");
    require(firstRenderer->id == 2, "Component ID was not preserved");
    require(firstRenderer->sprite.texture.resolvedPath == paths.spriteSheet(),
            "Legacy absolute spritesheet path did not resolve to repository fallback");
    require(firstRenderer->sprite.texture.assetId == "spritesheet",
            "Legacy spritesheet did not acquire portable asset ID");
    require(!firstRenderer->sprite.animation, "Legacy sprite unexpectedly acquired animation settings");
    const auto migrated = LevelIO::saveString(world, paths);
    require(Json::parse(migrated)["objects"][0]["components"][0]["type"] ==
                "gamesync.components.SpriteRenderer",
            "Legacy SpriteRenderer type was not migrated on save");
    const auto reloaded = LevelIO::loadString(migrated, paths, "gamesync-fixture");
    const auto* migratedRenderer = reloaded.objects().front().spriteRenderer();
    require(migratedRenderer != nullptr && migratedRenderer->id == firstRenderer->id,
            "Renamed SpriteRenderer did not load with its original component ID");
    require(paths.resolveTexture("", R"(Z:\another-machine\spritesheet.png)") == paths.spriteSheet(),
            "Foreign Windows path did not use the cross-platform spritesheet fallback");
}

void testSpriteAnimationRoundTrip(const ProjectPaths& paths) {
    World world;
    auto& object = world.createSpriteObject(0, {}, paths.spriteSheet());
    auto* renderer = object.spriteRenderer();
    require(renderer != nullptr, "Animated sprite renderer was not created");
    renderer->sprite.width = 64.0F;
    renderer->sprite.height = 64.0F;
    renderer->sprite.texture.assetId = "lantern_seed_idle";
    renderer->sprite.texture.resolvedPath = paths.repositoryRoot() / "assets" / "sprites" / "lantern_seed_idle.png";
    renderer->sprite.texture.pixelWidth = 3840;
    renderer->sprite.texture.pixelHeight = 64;
    renderer->sprite.animation = mario::core::SpriteAnimation{64, 64, 60, 60.0F, true};

    const auto text = LevelIO::saveString(world, paths);
    require(Json::parse(text)["objects"][0]["components"][0]["type"] ==
                "gamesync.components.SpriteRenderer",
            "New sprites did not use the gamesync component type");
    const auto loaded = LevelIO::loadString(text, paths, "animated-sprite");
    const auto& animation = loaded.objects().front().spriteRenderer()->sprite.animation;
    require(animation.has_value(), "Sprite animation did not survive save and load");
    require(animation->frameWidth == 64 && animation->frameHeight == 64 && animation->frameCount == 60,
            "Sprite animation frame geometry changed during save and load");
    require(animation->framesPerSecond == 60.0F && animation->loop,
            "Sprite animation timing changed during save and load");
    require(loaded.objects().front().spriteRenderer()->sprite.texture.resolvedPath ==
                renderer->sprite.texture.resolvedPath,
            "Animated sprite texture path changed during save and load: expected " +
                renderer->sprite.texture.resolvedPath.string() + ", got " +
                loaded.objects().front().spriteRenderer()->sprite.texture.resolvedPath.string());
}

void testMalformedInput(const ProjectPaths& paths) {
    requireFormatError([&] { static_cast<void>(LevelIO::loadString("{", paths, "invalid-json")); }, "JSON");
    requireFormatError(
        [&] { static_cast<void>(LevelIO::loadString(R"([{"UniqueId":1,"name":"broken"}])", paths, "missing-fields")); },
        "zIndex");
    requireFormatError(
        [&] {
            static_cast<void>(LevelIO::loadString(R"({"schemaVersion":99,"objects":[]})", paths, "future-version"));
        },
        "unsupported version");
}

void testUnknownComponentPreservation(const ProjectPaths& paths) {
    const std::string level = R"([
      {
        "UniqueId": 41,
        "name": "Mystery",
        "components": [
          {
            "type": "third.party.CustomComponent",
            "properties": {
              "UniqueId": 91,
              "nested": {"message": "preserve me", "values": [1, 2, 3]}
            },
            "vendorMetadata": true
          }
        ],
        "transform": {
          "position": {"x": 32, "y": 64},
          "scale": {"x": 32, "y": 32}
        },
        "zIndex": 7
      }
    ])";
    const auto world = LevelIO::loadString(level, paths, "unknown-component");
    require(world.objects().size() == 1, "Unknown component test object not loaded");
    const auto* unknown = std::get_if<UnknownComponent>(&world.objects()[0].components[0]);
    require(unknown != nullptr, "Unknown component was not retained as opaque data");
    require(unknown->id == 91, "Unknown component ID was not retained");

    const auto saved = Json::parse(LevelIO::saveString(world, paths));
    const auto& payload = saved["objects"][0]["components"][0];
    require(payload["properties"]["nested"]["message"] == "preserve me",
            "Unknown component nested payload was changed");
    require(payload["vendorMetadata"] == true, "Unknown component metadata was lost");

    const auto reloaded = LevelIO::loadString(saved.dump(), paths, "unknown-reload");
    const auto* reloadedUnknown = std::get_if<UnknownComponent>(&reloaded.objects()[0].components[0]);
    require(reloadedUnknown != nullptr && reloadedUnknown->payload == payload,
            "Unknown component changed after save/reload");
}

void testRoundTrip(const ProjectPaths& paths) {
    auto original = checkedInWorld(paths);
    if (std::none_of(original.objects().begin(), original.objects().end(), [&paths](const auto& object) {
            const auto* sprite = object.spriteRenderer();
            return sprite != nullptr && sprite->sprite.texture.resolvedPath == paths.spriteSheet();
        })) {
        original.createSpriteObject(0, {}, paths.spriteSheet());
    }
    const auto outputPath = uniqueTestPath("mario_core_roundtrip_level.json");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove(path, error);
        }
    } cleanup{outputPath};

    LevelIO::saveFile(outputPath, original, paths);
    const auto roundTrip = LevelIO::loadFile(outputPath, paths);
    require(roundTrip.objects().size() == original.objects().size(), "Round-trip object count changed");
    for (std::size_t index = 0; index < original.objects().size(); ++index) {
        const auto& before = original.objects()[index];
        const auto& after = roundTrip.objects()[index];
        require(after.id == before.id, "Round-trip object ID changed");
        require(after.components.size() == before.components.size(), "Round-trip component count changed");
        const auto* beforeSprite = before.spriteRenderer();
        const auto* afterSprite = after.spriteRenderer();
        require((beforeSprite == nullptr) == (afterSprite == nullptr), "Round-trip sprite component presence changed");
        if (beforeSprite != nullptr && afterSprite != nullptr) {
            require(afterSprite->id == beforeSprite->id, "Round-trip sprite component ID changed");
            require(afterSprite->sprite.texture.resolvedPath == beforeSprite->sprite.texture.resolvedPath,
                    "Round-trip portable asset path did not resolve");
        }
    }

    const auto text = LevelIO::saveString(original, paths);
    require(text.find("\"schemaVersion\": 1") != std::string::npos, "New writes must include schema version");
    require(text.find("C:\\\\Users\\\\Shant") == std::string::npos,
            "New writes must not retain legacy absolute texture paths");
    require(text.find("assets/images/spritesheet.png") != std::string::npos,
            "New writes must contain portable asset path");
}

class ForcedFailureOperations final : public LevelFileOperations {
public:
    enum class Stage { Write, Replace };

    ForcedFailureOperations(const Stage failureStage, std::filesystem::path temporaryFile)
        : failureStage_(failureStage),
          temporaryFile_(std::move(temporaryFile)) {}

    std::filesystem::path temporaryPathFor(const std::filesystem::path&) override { return temporaryFile_; }

    void writeDurably(const std::filesystem::path& temporaryFile, const std::string_view contents) override {
        std::ofstream output(temporaryFile, std::ios::binary | std::ios::trunc);
        if (!output) { throw std::runtime_error("Test could not create injected temporary file"); }
        if (failureStage_ == Stage::Write) {
            output << "partial";
            output.close();
            throw std::runtime_error("Injected durable-write failure");
        }
        output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        output.flush();
        output.close();
        if (!output) { throw std::runtime_error("Test temporary write failed unexpectedly"); }
    }

    void replace(const std::filesystem::path&, const std::filesystem::path&) override {
        throw std::runtime_error("Injected atomic-replace failure");
    }

    void removeTemporary(const std::filesystem::path& temporaryFile) noexcept override {
        std::error_code error;
        std::filesystem::remove(temporaryFile, error);
    }

private:
    Stage failureStage_;
    std::filesystem::path temporaryFile_;
};

std::string readTextFile(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) { throw std::runtime_error("Unable to read test file: " + file.string()); }
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void testAtomicSave(const ProjectPaths& paths) {
    const auto testDirectory = uniqueTestPath("mario_atomic_save_tests");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } cleanup{testDirectory};
    std::error_code cleanupError;
    std::filesystem::remove_all(testDirectory, cleanupError);
    std::filesystem::create_directories(testDirectory);

    const auto world = checkedInWorld(paths);
    const auto destination = testDirectory / "level.txt";
    const std::string priorValid = R"({"schemaVersion":1,"objects":[]})";
    {
        std::ofstream output(destination, std::ios::binary | std::ios::trunc);
        output << priorValid;
    }

    LevelIO::saveFile(destination, world, paths);
    require(LevelIO::loadFile(destination, paths).objects().size() == world.objects().size(),
            "Atomic save did not replace the existing destination");
    require(readTextFile(destination) != priorValid, "Atomic save left the prior destination unchanged");

    const auto preserved = readTextFile(destination);
    for (const auto stage : {ForcedFailureOperations::Stage::Write, ForcedFailureOperations::Stage::Replace}) {
        const auto temporary = testDirectory / (stage == ForcedFailureOperations::Stage::Write ? "forced-write.tmp"
                                                                                               : "forced-replace.tmp");
        ForcedFailureOperations operations{stage, temporary};
        bool failed = false;
        try {
            LevelIO::saveFileWithOperations(destination, world, paths, operations);
        } catch (const std::runtime_error& error) {
            failed = true;
            require(std::string(error.what()).find("Injected") != std::string::npos,
                    "Atomic-save test caught an unexpected error");
        }
        require(failed, "Injected atomic-save failure did not fail");
        require(readTextFile(destination) == preserved, "Pre-replace failure corrupted the prior valid destination");
        require(!std::filesystem::exists(temporary), "Failed save left its specific temporary file behind");
    }
}

void testMovementAndPlayerTile(const ProjectPaths& paths) {
    World world;
    auto& object = world.createSpriteObject(3, {64.0F, 32.0F}, paths.spriteSheet());
    const auto objectId = object.id;
    auto& movement = world.addMovement(object);
    movement.pattern = mario::core::MovementPattern::Vertical;
    movement.distance = 100.0F;
    movement.speed = 50.0F;
    require(&world.addMovement(*world.find(objectId)) == world.find(objectId)->movement(),
            "addMovement must not duplicate the component");
    world.setPlayerTile(7);

    const auto offsetAt = [&movement](const double seconds) { return mario::core::movementOffset(movement, seconds); };
    require(offsetAt(0.0).y == 0.0F, "Movement must start at the authored position");
    require(std::abs(offsetAt(1.0).y - 50.0F) < 0.01F, "Movement must advance at speed");
    require(std::abs(offsetAt(2.0).y - 100.0F) < 0.01F, "Movement must reach distance");
    require(std::abs(offsetAt(3.0).y - 50.0F) < 0.01F, "Movement must ping-pong back");
    require(offsetAt(1.0).x == 0.0F, "Vertical movement must not move horizontally");

    const auto saved = LevelIO::saveString(world, paths);
    const auto reloaded = LevelIO::loadString(saved, paths, "movement-roundtrip");
    require(reloaded.playerTile() == 7, "Player tile did not round-trip");
    const auto* reloadedMovement = reloaded.objects().front().movement();
    require(reloadedMovement != nullptr, "Movement component did not round-trip");
    require(reloadedMovement->pattern == mario::core::MovementPattern::Vertical &&
                reloadedMovement->distance == 100.0F && reloadedMovement->speed == 50.0F,
            "Movement properties changed after round-trip");
    require(reloaded.nextComponentId() == world.nextComponentId(), "Movement component ID was not tracked");

    require(world.removeMovement(*world.find(objectId)), "removeMovement failed");
    require(world.find(objectId)->movement() == nullptr, "Movement was not removed");
    requireFormatError(
        [&] {
            static_cast<void>(LevelIO::loadString(
                R"({"schemaVersion":1,"objects":[{"UniqueId":1,"name":"m","zIndex":0,
                "transform":{"position":{"x":0,"y":0},"scale":{"x":32,"y":32}},
                "components":[{"type":"mario.components.Movement",
                "properties":{"UniqueId":2,"pattern":"diagonal","distance":1,"speed":1}}]}]})",
                paths, "bad-movement"));
        },
        "pattern");
}

bool near(const float a, const float b, const float tolerance = 0.01F) { return std::abs(a - b) <= tolerance; }

void testScenesAndMeshes(const ProjectPaths& paths) {
    using mario::core::Level;
    using mario::core::MeshShape;
    using mario::core::SceneKind;

    Level level;
    require(level.scenes().size() == 1, "A new level must have one scene");
    require(level.activeScene().kind == SceneKind::TwoD, "The default scene must be 2D");
    const auto mainId = level.activeSceneId();
    require(!level.removeScene(mainId), "The last scene must not be removable");

    level.activeScene().world.createSpriteObject(2, {32.0F, 64.0F}, paths.spriteSheet());
    level.activeScene().world.setPlayerTile(4);
    const auto arenaId = level.addScene("Arena", SceneKind::ThreeD).id;
    require(arenaId != mainId && arenaId != 0, "Scene IDs must be unique and positive");
    auto* arena = level.find(arenaId);
    arena->world.createMeshObject(MeshShape::Cube, {16.0F, 16.0F, 48.0F});
    arena->world.createMeshObject(MeshShape::Plane, {});
    arena->camera.distance = 900.0F;
    require(level.setActiveScene(arenaId), "Switching to an existing scene failed");
    require(!level.setActiveScene(999), "Switching to a missing scene succeeded");

    const auto text = LevelIO::saveLevelString(level, paths);
    require(text.find("\"schemaVersion\": 2") != std::string::npos,
            "Multi-scene levels must be written as schema version 2");
    const auto reloaded = LevelIO::loadLevelString(text, paths, "scene-roundtrip");
    require(reloaded.scenes().size() == 2, "Scene count changed after round-trip");
    require(reloaded.activeSceneId() == arenaId, "Active scene changed after round-trip");
    const auto& reloadedArena = reloaded.activeScene();
    require(reloadedArena.kind == SceneKind::ThreeD && reloadedArena.name == "Arena",
            "Scene kind or name changed after round-trip");
    require(reloadedArena.camera.distance == 900.0F, "Scene camera did not round-trip");
    require(reloadedArena.world.objects().size() == 2, "3D objects did not round-trip");
    const auto& cube = reloadedArena.world.objects().front();
    require(cube.meshRenderer() != nullptr && cube.meshRenderer()->shape == MeshShape::Cube,
            "Mesh component did not round-trip");
    require(cube.transform.position.z == 48.0F, "3D position did not round-trip");
    require(reloadedArena.world.objects().back().meshRenderer()->shape == MeshShape::Plane,
            "Plane shape did not round-trip");
    const auto* reloadedMain = reloaded.find(mainId);
    require(reloadedMain != nullptr && reloadedMain->world.playerTile() == 4,
            "Per-scene player tile did not round-trip");
    require(reloadedMain->world.objects().front().transform.position.y == 64.0F, "2D position did not round-trip");
    require(LevelIO::saveLevelString(reloaded, paths) == text, "Saving a reloaded level changed its contents");

    // Objects in different scenes are independent, so IDs may repeat.
    require(reloadedMain->world.objects().front().id == cube.id, "Each scene must number its own objects");

    const auto migrated = LevelIO::loadLevelString(R"({"schemaVersion":1,"playerTile":3,"objects":[]})", paths, "v1");
    require(migrated.scenes().size() == 1 && migrated.activeScene().kind == SceneKind::TwoD &&
                migrated.activeScene().world.playerTile() == 3,
            "A version 1 file must load as one 2D scene");
    require(LevelIO::loadLevelString("[]", paths, "legacy").scenes().size() == 1,
            "A legacy array file must load as one scene");

    auto removable = reloaded;
    require(removable.removeScene(arenaId), "Removing the active scene failed");
    require(removable.activeSceneId() == mainId, "Removal did not activate another scene");

    requireFormatError([&] { static_cast<void>(LevelIO::loadString(text, paths, "world-v2")); }, "unsupported version");
    requireFormatError(
        [&] { static_cast<void>(LevelIO::loadLevelString(R"({"schemaVersion":3,"scenes":[]})", paths, "future")); },
        "unsupported version");
    requireFormatError(
        [&] {
            static_cast<void>(
                LevelIO::loadLevelString(R"({"schemaVersion":2,"activeScene":1,"scenes":[]})", paths, "empty"));
        },
        "scenes");
    requireFormatError(
        [&] {
            static_cast<void>(LevelIO::loadLevelString(
                R"({"schemaVersion":2,"activeScene":7,"scenes":[
                {"id":1,"name":"a","kind":"2d","objects":[]}]})",
                paths, "active"));
        },
        "activeScene");
    requireFormatError(
        [&] {
            static_cast<void>(LevelIO::loadLevelString(
                R"({"schemaVersion":2,"activeScene":1,"scenes":[
                {"id":1,"name":"a","kind":"4d","objects":[]}]})",
                paths, "kind"));
        },
        "kind");
    requireFormatError(
        [&] {
            static_cast<void>(LevelIO::loadLevelString(
                R"({"schemaVersion":2,"activeScene":1,"scenes":[
                {"id":1,"name":"a","kind":"2d","objects":[]},
                {"id":1,"name":"b","kind":"3d","objects":[]}]})",
                paths, "duplicate"));
        },
        "duplicate scene ID");
}

void testMath3D() {
    using namespace mario::core;

    const auto ortho = orthographic(0.0F, 10.0F, 0.0F, 20.0F, -1.0F, 1.0F);
    const auto center = transformPoint(ortho, {5.0F, 10.0F, 0.0F});
    require(near(center.x, 0.0F) && near(center.y, 0.0F) && near(center.z, 0.5F),
            "Orthographic projection did not center the view");
    const auto corner = transformPoint(ortho, {10.0F, 20.0F, 0.0F});
    require(near(corner.x, 1.0F) && near(corner.y, 1.0F), "Orthographic projection did not map the top-right corner");

    const auto placed = transformPoint(composeTransform({10.0F, 0.0F, 0.0F}, {0.0F, 90.0F, 0.0F}, {2.0F, 2.0F, 2.0F}),
                                       {1.0F, 0.0F, 0.0F});
    require(near(placed.x, 10.0F) && near(placed.y, 0.0F) && near(placed.z, -2.0F),
            "composeTransform must scale, then rotate, then translate");

    const OrbitCamera camera;
    const float aspect = 16.0F / 9.0F;
    const auto viewProjection = orbitViewProjection(camera, aspect);
    const auto target = transformPoint(viewProjection, camera.target);
    require(near(target.x, 0.0F) && near(target.y, 0.0F) && target.z > 0.0F && target.z < 1.0F,
            "The orbit camera must look at its target");
    require(orbitCameraFrame(camera).eye.y > 0.0F, "The orbit camera must sit above the ground");

    // Projecting a ground point and picking through the result must agree.
    const Vec3 ground{100.0F, 0.0F, -50.0F};
    const auto projected = transformPoint(viewProjection, ground);
    const auto ray = orbitPickRay(camera, aspect, projected.x, projected.y);
    const auto distance = intersectGround(ray);
    require(distance.has_value(), "A ray toward the ground must hit it");
    const auto hit = ray.at(*distance);
    require(near(hit.x, ground.x, 0.5F) && near(hit.z, ground.z, 0.5F), "Picking did not invert the camera projection");
    require(!intersectGround({{0.0F, 10.0F, 0.0F}, {0.0F, 1.0F, 0.0F}}).has_value(),
            "A ray pointing up must miss the ground");

    const Ray down{{0.0F, 100.0F, 0.0F}, {0.0F, -1.0F, 0.0F}};
    const auto boxHit = intersectBox(down, {-1.0F, -1.0F, -1.0F}, {1.0F, 1.0F, 1.0F});
    require(boxHit.has_value() && near(*boxHit, 99.0F), "Ray-box intersection distance is wrong");
    require(!intersectBox(down, {5.0F, -1.0F, -1.0F}, {7.0F, 1.0F, 1.0F}).has_value(),
            "A ray beside a box must miss it");
}

void testObjLoadingAndCustomMeshRoundTrip(const ProjectPaths& paths) {
    using namespace mario::core;

    const std::string obj = R"(
# Blender-style quad + triangle with negative indices and v/vt/vn faces
v 0 0 0
v 2 0 0
v 2 0 2
v 0 0 2
v 1 2 1
vt 0 0
vn 0 1 0
f 1/1/1 2/1/1 3/1/1 4/1/1
f -5 -4 -1
)";
    const auto mesh = parseObjString(obj);
    require(mesh.triangles.size() == 3, "Quad must triangulate into 2 triangles plus 1 triangle = 3");
    for (const auto& tri : mesh.triangles) {
        for (const auto& v : tri.vertices) {
            require(v.x >= -0.51F && v.x <= 0.51F && v.y >= -0.51F && v.y <= 0.51F && v.z >= -0.51F && v.z <= 0.51F,
                    "Normalized OBJ vertices must fit within [-0.5, 0.5]");
        }
    }

    const auto samplePath = paths.resolveModel("assets/models/pyramid.obj");
    const auto sampleMesh = loadObjFile(samplePath);
    require(sampleMesh.triangles.size() == 6,
            "Sample pyramid.obj must load with 6 triangles (2 base + 4 sides)");

    const auto snowmanPath = paths.resolveModel("assets/models/snowman.obj");
    const auto snowmanMesh = loadObjFile(snowmanPath);
    require(!snowmanMesh.triangles.empty(), "snowman.obj must load non-empty triangles");
    const bool hasCarrotOrange = std::any_of(snowmanMesh.triangles.begin(), snowmanMesh.triangles.end(), [](const auto& t) {
        return t.color.r > 0.9F && t.color.g < 0.5F && t.color.b < 0.2F;
    });
    require(hasCarrotOrange, "snowman.obj must load Kd material colors from snowman.mtl");

    Level level;
    auto& arena = level.addScene("Arena", SceneKind::ThreeD);
    arena.world.createCustomMeshObject(samplePath, {16.0F, 16.0F, 16.0F});
    const auto saved = LevelIO::saveLevelString(level, paths);
    require(saved.find("\"shape\": \"custom\"") != std::string::npos, "Custom mesh shape was not serialized");
    require(saved.find("assets/models/pyramid.obj") != std::string::npos,
            "Custom mesh model path was not serialized portably");

    const auto reloaded = LevelIO::loadLevelString(saved, paths, "custom-mesh-roundtrip");
    const auto* reloadedArena = reloaded.find(arena.id);
    require(reloadedArena != nullptr && reloadedArena->world.objects().size() == 1,
            "Custom mesh object did not round-trip");
    const auto* renderer = reloadedArena->world.objects().front().meshRenderer();
    require(renderer != nullptr && renderer->shape == MeshShape::Custom,
            "Custom mesh shape did not round-trip");
    require(renderer->modelPath == samplePath, "Custom mesh modelPath did not resolve back to the file");
}

} // namespace

int main() {
    try {
        const ProjectPaths paths{std::filesystem::path{MARIO_SOURCE_DIR}};
        testCheckedInLevel(paths);
        testSpriteAnimationRoundTrip(paths);
        testMalformedInput(paths);
        testUnknownComponentPreservation(paths);
        testRoundTrip(paths);
        testAtomicSave(paths);
        testMovementAndPlayerTile(paths);
        testScenesAndMeshes(paths);
        testMath3D();
        testObjLoadingAndCustomMeshRoundTrip(paths);
        std::cout << "All Mario core tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Mario core tests failed: " << error.what() << '\n';
        return 1;
    }
}
