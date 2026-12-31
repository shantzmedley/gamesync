#include "mario/editor/EditorSession.hpp"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cmath>
#include <exception>
#include <utility>

#include "mario/RuntimeLog.hpp"
#include "mario/editor/Viewport.hpp"
#include "mario/gamescripts/Script.hpp"

namespace mario::editor {

using core::Color;
using core::GameObject;
using core::ScriptedMovement;
using core::StableId;
using core::Vec2;
using core::Vec3;

namespace {

// The un-zoomed 2D view is centered on the level's center: the left edge sits
// at CameraPosition and the view spans WorldWidth x WorldHeight.
Vec2 defaultCameraCenter2D() {
    return {CameraPosition.x + WorldWidth * 0.5F, CameraPosition.y + WorldHeight * 0.5F};
}

constexpr Color GridColor{0.24F, 0.26F, 0.31F, 1.0F};
constexpr Color AxisColor{0.42F, 0.45F, 0.52F, 1.0F};
constexpr Color SelectionColor{1.0F, 0.82F, 0.24F, 1.0F};
constexpr Color MovementColor{0.35F, 0.67F, 1.0F, 1.0F};
constexpr Color LocalPlayerColor{1.0F, 1.0F, 1.0F, 1.0F};
constexpr float GroundExtent = 640.0F;
constexpr float DegreesToRadians = 3.14159265358979323846F / 180.0F;
// Wheel notches apply 10% steps; the range keeps the level legible.
constexpr float ZoomStep = 1.1F;
constexpr float MinZoom = 0.25F;
constexpr float MaxZoom = 8.0F;
// Hide the grid when a cell would be smaller than this on a 720p-tall view.
constexpr float MinGridPixels = 6.0F;
constexpr auto MaskWardenAssetId = "mask_warden_idle_down";
constexpr int MaskWardenFrameSize = 128;
constexpr int MaskWardenFrameCount = 18;
constexpr int MaskWardenSheetWidth = MaskWardenFrameSize * MaskWardenFrameCount;

void drawRectangle(render::IRenderer& renderer, const Vec2 position, const Vec2 size, const Color color) {
    const Vec3 a{position.x, position.y, 0.0F};
    const Vec3 b{position.x + size.x, position.y, 0.0F};
    const Vec3 c{position.x + size.x, position.y + size.y, 0.0F};
    const Vec3 d{position.x, position.y + size.y, 0.0F};
    renderer.drawLine({a, b, color});
    renderer.drawLine({b, c, color});
    renderer.drawLine({c, d, color});
    renderer.drawLine({d, a, color});
}

// Outline of the unit cube placed by `model`.
void drawWireBox(render::IRenderer& renderer, const core::Mat4& model, const Color color) {
    std::array<Vec3, 8> corners;
    for (std::size_t index = 0; index < corners.size(); ++index) {
        corners[index] =
            core::transformPoint(model, {(index & 1U) != 0 ? 0.5F : -0.5F, (index & 2U) != 0 ? 0.5F : -0.5F,
                                         (index & 4U) != 0 ? 0.5F : -0.5F});
    }
    for (std::size_t index = 0; index < corners.size(); ++index) {
        for (const std::size_t bit : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
            if ((index & bit) == 0) { renderer.drawLine({corners[index], corners[index | bit], color}); }
        }
    }
}

core::Mat4 meshModel(const RenderMesh& mesh, const float inflate = 1.0F) {
    return core::composeTransform(mesh.position, mesh.rotation, mesh.scale * inflate);
}

std::array<Vec2, 4> spriteCoordinatesAt(const core::Sprite& sprite, const double seconds) {
    if (!sprite.animation) { return sprite.textureCoordinates; }
    const auto& animation = *sprite.animation;
    const double elapsedFrames = std::floor(seconds * animation.framesPerSecond);
    const double frame = animation.loop
                             ? std::fmod(elapsedFrames, animation.frameCount)
                             : std::min(elapsedFrames, static_cast<double>(animation.frameCount - 1));
    return core::spriteCoordinatesForTile(static_cast<std::size_t>(frame), sprite.texture.pixelWidth,
                                          sprite.texture.pixelHeight, animation.frameWidth, animation.frameHeight);
}

#ifdef MARIO_ENABLE_RUNTIME_LOGGING
bool animationActive(const core::SpriteAnimation& animation, const double seconds) {
    return animation.frameCount > 1 && animation.framesPerSecond > 0.0F &&
           (animation.loop || seconds * animation.framesPerSecond < animation.frameCount);
}

void logObject(const char* action, const StableId sceneId, const GameObject& object) {
    const auto& position = object.transform.position;
    MARIO_RUNTIME_LOG("scene", "Object %s: scene=%" PRIu64 " object=%" PRIu64 " name=\"%s\" position=(%g, %g, %g)",
                      action, sceneId, object.id, object.name.c_str(), position.x, position.y, position.z);
}

void logObjectAnimation(const char* action, const StableId sceneId, const GameObject& object,
                        const core::Sprite& sprite) {
    MARIO_RUNTIME_LOG("animation", "Object animation %s: scene=%" PRIu64 " object=%" PRIu64 " asset=%s", action,
                      sceneId, object.id, sprite.texture.assetId.c_str());
}
#endif

} // namespace

float snapToGrid(const float value) { return snapToGrid(value, GridSize); }

float snapToGrid(const float value, const float snapStep) {
    const float step = snapStep > 0.0F ? snapStep : GridSize;
    return std::floor(value / step) * step;
}

Vec3 meshPlacementPosition(const core::MeshShape shape, const Vec3 ground) {
    if (shape == core::MeshShape::Cube || shape == core::MeshShape::Custom) {
        const float half = GridSize * 0.5F;
        return {snapToGrid(ground.x) + half, half, snapToGrid(ground.z) + half};
    }
    return {snapToGrid(ground.x + GridSize * 0.5F), 0.0F, snapToGrid(ground.z + GridSize * 0.5F)};
}

Vec2 viewSize2D(const float zoom, const float aspect) {
    // The un-zoomed view frames the whole level rectangle; zoom divides it.
    // `aspect` is the level aspect (WorldWidth / WorldHeight) and only scales
    // the width so a non-level aspect still shows the full level height.
    static_cast<void>(aspect);
    const float clamped = std::clamp(zoom, MinZoom, MaxZoom);
    return {WorldWidth / clamped, WorldHeight / clamped};
}

Vec2 pointerToWorld2D(const ViewPointer pointer, const Camera2D& camera, const float aspect) {
    const Vec2 size = viewSize2D(camera.zoom, aspect);
    return {camera.center.x + std::clamp(pointer.x, -1.0F, 1.0F) * 0.5F * size.x,
            camera.center.y + std::clamp(pointer.y, -1.0F, 1.0F) * 0.5F * size.y};
}

EditorSession::EditorSession(std::unique_ptr<core::ILevelStore> store, std::unique_ptr<INetworkPlaySession> playSession)
    : store_(std::move(store)),
      play_(std::move(playSession)) {
    camera2D_.center = defaultCameraCenter2D();
    lanternSeedSprite_.width = lanternSeedSprite_.height = 64.0F;
    lanternSeedSprite_.texture = {"lantern_seed_idle", paths().assetsRoot() / "sprites" / "lantern_seed_idle.png",
                                  3840, 64};
    lanternSeedSprite_.textureCoordinates = core::spriteCoordinatesForTile(0, 3840, 64, 64, 64);
    lanternSeedSprite_.animation = core::SpriteAnimation{64, 64, 60, 60.0F, true};
    maskWardenSprite_.width = maskWardenSprite_.height = static_cast<float>(MaskWardenFrameSize);
    maskWardenSprite_.texture = {MaskWardenAssetId, paths().assetsRoot() / "sprites" / "mask_warden_idle_down.png",
                                 MaskWardenSheetWidth, MaskWardenFrameSize};
    maskWardenSprite_.textureCoordinates = core::spriteCoordinatesForTile(0, MaskWardenSheetWidth, MaskWardenFrameSize,
                                                                          MaskWardenFrameSize, MaskWardenFrameSize);
    maskWardenSprite_.animation =
        core::SpriteAnimation{MaskWardenFrameSize, MaskWardenFrameSize, MaskWardenFrameCount, 6.0F, true};

    constexpr int Cell = 64;
    constexpr int Columns = 8;
    constexpr int Rows = 4;
    constexpr const char* Labels[] = {
        "Paving island", "Path north end", "Path east end", "Path north-east",
        "Path south end", "Path north-south", "Path south-east", "Path east junction",
        "Path west end", "Path north-west", "Path east-west", "Path north junction",
        "Path south-west", "Path west junction", "Path south junction", "Crossroads",
        "Forest floor", "Grass tufts", "Wildflower floor", "Mossy floor",
        "Spire tree", "Canopy tree", "Boulders", "Bloom cluster",
        "Ruined pillar", "Broken wall", "Portal arch", "Spring pool",
        "Wayside shrine", "Trail lantern", "Portal seal", "Ferns",
    };
    constexpr int Sizes[] = {96, 112, 64, 48, 64, 80, 128, 128, 96, 48, 32, 48};
    static_assert(std::size(Labels) == Columns * Rows);
    for (const char* theme : {"light", "dark"}) {
        const std::string sheet = std::string{"forest_ruins_"} + theme;
        const core::TextureReference texture{sheet, paths().assetsRoot() / "sprites" / (sheet + ".png"),
                                             Columns * Cell, Rows * Cell};
        for (std::size_t tile = 0; tile < std::size(Labels); ++tile) {
            const float size = tile < 20 ? 64.0F : static_cast<float>(Sizes[tile - 20]);
            core::Sprite sprite;
            sprite.width = sprite.height = Cell;
            sprite.texture = texture;
            sprite.textureCoordinates = core::spriteCoordinatesForTile(tile, texture.pixelWidth, texture.pixelHeight,
                                                                       Cell, Cell);
            forestSprites_.push_back({Labels[tile], std::move(sprite), size, tile < 20 ? -10 : 0});
        }
    }
}

bool EditorSession::loadLevel() {
    MARIO_RUNTIME_LOG("engine", "Loading level");
    try {
        level_ = store_->load();
        levelLoaded_ = true;
        clearSceneState();
        if (!world().objects().empty()) { selected_ = world().objects().front().id; }
        bindPlayScene();
        std::size_t objectCount = 0;
        for (const auto& scene : level_.scenes()) { objectCount += scene.world.objects().size(); }
        status_ = "Loaded " + std::to_string(objectCount) + " objects in " + std::to_string(level_.scenes().size()) +
                  " scene(s)";
        MARIO_RUNTIME_LOG("scene", "%s (active scene=%" PRIu64 ")", status_.c_str(), level_.activeSceneId());
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
        for (const auto& scene : level_.scenes()) {
            for (const auto& object : scene.world.objects()) { logObject("loaded", scene.id, object); }
        }
#endif
        return true;
    } catch (const std::exception& error) {
        levelLoaded_ = false;
        status_ = std::string("Level load failed: ") + error.what();
        MARIO_RUNTIME_LOG("engine", "%s", status_.c_str());
        return false;
    }
}

bool EditorSession::save(const std::string& successMessage) {
    if (!levelLoaded_) {
        status_ = "Save disabled because the level did not load successfully";
        return false;
    }
    try {
        store_->save(level_);
        status_ = successMessage;
        MARIO_RUNTIME_LOG("engine", "%s", status_.c_str());
        return true;
    } catch (const std::exception& error) {
        status_ = std::string("Save failed: ") + error.what();
        MARIO_RUNTIME_LOG("engine", "%s", status_.c_str());
        return false;
    }
}

bool EditorSession::levelLoaded() const noexcept { return levelLoaded_; }

const core::Level& EditorSession::level() const noexcept { return level_; }

const core::ProjectPaths& EditorSession::paths() const noexcept { return store_->paths(); }

const core::Scene& EditorSession::activeScene() const noexcept { return level_.activeScene(); }

bool EditorSession::is3D() const noexcept { return level_.activeScene().kind == core::SceneKind::ThreeD; }

core::World& EditorSession::world() noexcept { return level_.activeScene().world; }

const core::World& EditorSession::world() const noexcept { return level_.activeScene().world; }

void EditorSession::clearSceneState() {
    selected_.reset();
    pendingTile_.reset();
    pendingSprite_.reset();
    pendingMesh_.reset();
    pendingModel_.reset();
}

void EditorSession::bindPlayScene() {
    play_.setLocalScene({static_cast<std::uint32_t>(level_.activeSceneId()), is3D() ? PlayPlane::XZ : PlayPlane::XY});
}

core::Scene* EditorSession::addScene(const std::string& name, const core::SceneKind kind) {
    if (!levelLoaded_ || editingLocked()) { return nullptr; }
    auto& scene = level_.addScene(name.empty() ? "Scene " + std::to_string(level_.scenes().size() + 1) : name, kind);
    const auto id = scene.id;
    static_cast<void>(level_.setActiveScene(id));
    clearSceneState();
    bindPlayScene();
    status_ = std::string("Added ") + (kind == core::SceneKind::ThreeD ? "3D" : "2D") + " scene '" +
              level_.activeScene().name + "'";
    MARIO_RUNTIME_LOG("scene", "%s (scene=%" PRIu64 ")", status_.c_str(), id);
    return level_.find(id);
}

bool EditorSession::removeScene(const StableId id) {
    if (!levelLoaded_ || editingLocked()) { return false; }
    const bool wasActive = id == level_.activeSceneId();
    if (!level_.removeScene(id)) {
        status_ = level_.scenes().size() <= 1 ? "A level needs at least one scene" : "Scene not found";
        return false;
    }
    if (wasActive) {
        clearSceneState();
        bindPlayScene();
    }
    status_ = "Removed scene";
    MARIO_RUNTIME_LOG("scene", "Removed scene=%" PRIu64 " (active scene=%" PRIu64 ")", id, level_.activeSceneId());
    return true;
}

bool EditorSession::switchScene(const StableId id) {
    if (id == level_.activeSceneId()) { return true; }
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
    const auto previousSceneId = level_.activeSceneId();
    if (play_.running() && level_.find(id)) { logSceneActivity(false); }
#endif
    if (!level_.setActiveScene(id)) { return false; }
    MARIO_RUNTIME_LOG("scene", "Switched from scene=%" PRIu64 " to scene=%" PRIu64 " (\"%s\")", previousSceneId, id,
                      activeScene().name.c_str());
    clearSceneState();
    bindPlayScene();
    const bool lostPlayerControlScript =
        play_.running() && playerControlMode_ == PlayerControlMode::Script && !hasPlayerControlScript();
    if (lostPlayerControlScript) { playerControlMode_ = PlayerControlMode::Human; }
    if (play_.running()) {
        if (!is3D() && !playPlayerAppearanceInitialized_) { capturePlayerAppearance(); }
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
        logSceneActivity(true);
        updatePlayerAnimationLog();
#endif
        seedOverlappingScripts();
    } else {
        overlappingScripts_.clear();
    }
    status_ = "Switched to scene '" + level_.activeScene().name + "'";
    if (lostPlayerControlScript) { status_ += " (no player-control script here; switched to Human)"; }
    return true;
}

const std::string& EditorSession::status() const noexcept { return status_; }

void EditorSession::setStatus(std::string message) { status_ = std::move(message); }

std::optional<StableId> EditorSession::selectedId() const noexcept { return selected_; }

GameObject* EditorSession::selectedObject() { return selected_ ? world().find(*selected_) : nullptr; }

bool EditorSession::selectAt(const Vec2 worldPosition) {
    const GameObject* best = nullptr;
    for (const auto& object : world().objects()) {
        if (object.spriteRenderer() == nullptr) { continue; }
        const auto& position = object.transform.position;
        const auto& scale = object.transform.scale;
        const bool inside = worldPosition.x >= position.x && worldPosition.x <= position.x + scale.x &&
                            worldPosition.y >= position.y && worldPosition.y <= position.y + scale.y;
        if (!inside) { continue; }
        if (best == nullptr || object.zIndex > best->zIndex ||
            (object.zIndex == best->zIndex && object.id > best->id)) {
            best = &object;
        }
    }
    if (best == nullptr) {
        selected_.reset();
        status_ = "Selection cleared";
        return false;
    }
    selected_ = best->id;
    status_ = "Selected object " + std::to_string(*selected_);
    return true;
}

bool EditorSession::selectWithRay(const core::Ray& ray) {
    const GameObject* best = nullptr;
    float bestDistance = 0.0F;
    for (const auto& object : world().objects()) {
        if (object.meshRenderer() == nullptr) { continue; }
        // Test in the mesh's local frame so rotated meshes pick correctly.
        const auto inverseRotation = core::transposed(core::rotationEuler(object.transform.rotation));
        const core::Ray local{core::transformDirection(inverseRotation, ray.origin - object.transform.position),
                              core::transformDirection(inverseRotation, ray.direction)};
        const auto& scale = object.transform.scale;
        const Vec3 half{std::max(std::abs(scale.x) * 0.5F, 0.5F), std::max(std::abs(scale.y) * 0.5F, 0.5F),
                        std::max(std::abs(scale.z) * 0.5F, 0.5F)};
        const auto distance = core::intersectBox(local, half * -1.0F, half);
        if (distance && (best == nullptr || *distance < bestDistance)) {
            best = &object;
            bestDistance = *distance;
        }
    }
    if (best == nullptr) {
        selected_.reset();
        status_ = "Selection cleared";
        return false;
    }
    selected_ = best->id;
    status_ = "Selected object " + std::to_string(*selected_);
    return true;
}

bool EditorSession::deleteSelected() {
    if (!selected_ || editingLocked() || !world().removeObject(*selected_)) { return false; }
    status_ = "Deleted object " + std::to_string(*selected_);
    MARIO_RUNTIME_LOG("scene", "Object removed: scene=%" PRIu64 " object=%" PRIu64, level_.activeSceneId(), *selected_);
    selected_.reset();
    return true;
}

bool EditorSession::editingLocked() const noexcept { return play_.running(); }

void EditorSession::beginPlacement(const std::size_t tileIndex) {
    if (tileIndex >= core::PaletteTileCount || editingLocked() || is3D()) { return; }
    pendingMesh_.reset();
    pendingModel_.reset();
    pendingTile_ = tileIndex;
    pendingSprite_.reset();
    status_ = "Tile " + std::to_string(tileIndex) + " selected; click the viewport to place";
}

void EditorSession::beginLanternSeedPlacement() {
    beginSpritePlacement(LanternSeedSlot);
}

void EditorSession::beginMaskWardenPlacement() {
    beginSpritePlacement(MaskWardenSlot);
}

void EditorSession::beginForestSpritePlacement(const std::size_t index) {
    if (index >= forestSprites_.size()) {
        status_ = "Forest sprite is not in the palette";
        return;
    }
    beginSpritePlacement(FirstForestSlot + index);
}

EditorSession::SpritePlacement EditorSession::spritePlacement(const std::size_t slot) const {
    if (slot == LanternSeedSlot) { return {&lanternSeedSprite_, "Lantern Seed"}; }
    if (slot == MaskWardenSlot) { return {&maskWardenSprite_, "Mask Warden"}; }
    const auto& entry = forestSprites_[slot - FirstForestSlot];
    return {&entry.sprite, entry.label, entry.size, entry.layer};
}

void EditorSession::beginSpritePlacement(const std::size_t slot) {
    if (editingLocked() || is3D()) { return; }
    pendingMesh_.reset();
    pendingModel_.reset();
    pendingTile_.reset();
    pendingSprite_ = slot;
    status_ = std::string{spritePlacement(slot).label} + " selected; click the viewport to place";
}

const core::Sprite& EditorSession::lanternSeedSprite() const noexcept { return lanternSeedSprite_; }

const core::Sprite& EditorSession::maskWardenSprite() const noexcept { return maskWardenSprite_; }

bool EditorSession::pendingLanternSeed() const noexcept {
    return pendingSprite_ == LanternSeedSlot;
}

bool EditorSession::pendingMaskWarden() const noexcept {
    return pendingSprite_ == MaskWardenSlot;
}

bool EditorSession::pendingForestSprite(const std::size_t index) const noexcept {
    return index < forestSprites_.size() && pendingSprite_ == FirstForestSlot + index;
}

std::optional<std::size_t> EditorSession::pendingTile() const noexcept { return pendingTile_; }

GameObject* EditorSession::placeAt(const Vec2 worldPosition) {
    if ((!pendingTile_ && !pendingSprite_) || !levelLoaded_ || editingLocked() || is3D()) { return nullptr; }
    const Vec2 snapped{snapToGrid(worldPosition.x, snapStep_), snapToGrid(worldPosition.y, snapStep_)};
    auto& placed = [&]() -> GameObject& {
        if (!pendingSprite_) { return world().createSpriteObject(*pendingTile_, snapped, paths().spriteSheet()); }
        const auto placement = spritePlacement(*pendingSprite_);
        auto& object = world().createSpriteObject(*placement.sprite, snapped, placement.label);
        object.transform.scale = {placement.size, placement.size, placement.size};
        object.zIndex = placement.layer;
        return object;
    }();
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
    logObject("added", level_.activeSceneId(), placed);
#endif
    selected_ = placed.id;
    pendingTile_.reset();
    pendingSprite_.reset();
    status_ = "Placed object " + std::to_string(placed.id) + " on the " + std::to_string(static_cast<int>(snapStep_)) +
              "-unit grid";
    return &placed;
}

void EditorSession::clickAt(const Vec2 worldPosition) {
    if (editingLocked()) {
        status_ = "Editing is locked while Play is running";
    } else if ((pendingTile_ || pendingSprite_) && levelLoaded_) {
        placeAt(worldPosition);
    } else {
        selectAt(worldPosition);
    }
}

void EditorSession::beginMeshPlacement(const core::MeshShape shape) {
    if (editingLocked() || !is3D() || shape == core::MeshShape::Custom) { return; }
    pendingTile_.reset();
    pendingSprite_.reset();
    pendingModel_.reset();
    pendingMesh_ = shape;
    status_ = std::string(shape == core::MeshShape::Cube ? "Cube" : "Plane") + " selected; click the ground to place";
}

void EditorSession::beginCustomMeshPlacement(const std::filesystem::path& modelPath) {
    if (editingLocked() || !is3D() || modelPath.empty()) { return; }
    pendingTile_.reset();
    pendingSprite_.reset();
    pendingMesh_ = core::MeshShape::Custom;
    pendingModel_ = modelPath;
    status_ = "Model '" + modelPath.filename().string() + "' selected; click the ground to place";
}

std::optional<core::MeshShape> EditorSession::pendingMesh() const noexcept { return pendingMesh_; }

const std::optional<std::filesystem::path>& EditorSession::pendingModel() const noexcept { return pendingModel_; }

std::vector<std::filesystem::path> EditorSession::availableModels() const {
    std::vector<std::filesystem::path> models;
    std::error_code error;
    const auto& root = store_->paths().modelsRoot();
    if (!std::filesystem::is_directory(root, error)) { return models; }
    for (const auto& entry : std::filesystem::directory_iterator(root, error)) {
        if (error || !entry.is_regular_file(error)) { continue; }
        auto ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](const unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (ext == ".obj") { models.push_back(entry.path()); }
    }
    std::sort(models.begin(), models.end());
    return models;
}

void EditorSession::reloadModels() {
    meshCache_.clear();
    status_ = "Reloaded 3D models";
}

GameObject* EditorSession::placeMeshAt(const Vec3 groundPosition) {
    if (!pendingMesh_ || !levelLoaded_ || editingLocked() || !is3D()) { return nullptr; }
    const Vec3 position = meshPlacementPosition(*pendingMesh_, groundPosition);
    GameObject* placed = nullptr;
    if (*pendingMesh_ == core::MeshShape::Custom) {
        if (!pendingModel_) { return nullptr; }
        placed = &world().createCustomMeshObject(*pendingModel_, position);
    } else {
        placed = &world().createMeshObject(*pendingMesh_, position);
    }
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
    logObject("added", level_.activeSceneId(), *placed);
#endif
    selected_ = placed->id;
    pendingMesh_.reset();
    pendingModel_.reset();
    status_ = "Placed " + placed->name + " " + std::to_string(placed->id);
    return placed;
}

void EditorSession::clickRay(const core::Ray& ray) {
    if (editingLocked()) {
        status_ = "Editing is locked while Play is running";
    } else if (pendingMesh_ && levelLoaded_) {
        if (const auto distance = core::intersectGround(ray)) {
            placeMeshAt(ray.at(*distance));
        } else {
            status_ = "Click the ground to place";
        }
    } else {
        selectWithRay(ray);
    }
}

void EditorSession::cancelPlacement() {
    if (pendingTile_ || pendingSprite_ || pendingMesh_ || pendingModel_) {
        pendingTile_.reset();
        pendingSprite_.reset();
        pendingMesh_.reset();
        pendingModel_.reset();
        status_ = "Placement cancelled";
    }
}

core::Ray EditorSession::pickRay(const ViewPointer pointer, const float aspect) const {
    return core::orbitPickRay(activeScene().camera, aspect, pointer.x, pointer.y);
}

void EditorSession::click(const ViewPointer pointer, const float aspect) {
    if (is3D()) {
        clickRay(pickRay(pointer, aspect));
    } else {
        clickAt(pointerToWorld2D(pointer, camera2D_, aspect));
    }
}

void EditorSession::orbitCamera(const float yawDeltaDegrees, const float pitchDeltaDegrees) {
    auto& camera = level_.activeScene().camera;
    camera.yawDegrees = std::fmod(camera.yawDegrees + yawDeltaDegrees, 360.0F);
    camera.pitchDegrees = std::clamp(camera.pitchDegrees + pitchDeltaDegrees, 5.0F, 85.0F);
}

void EditorSession::zoomCamera(const float factor) {
    if (!std::isfinite(factor) || factor <= 0.0F) { return; }
    auto& camera = level_.activeScene().camera;
    camera.distance = std::clamp(camera.distance * factor, 100.0F, 4000.0F);
}

void EditorSession::zoomCamera2D(const float wheelDelta, const std::optional<ViewPointer> anchor) {
    if (is3D() || !std::isfinite(wheelDelta) || wheelDelta == 0.0F) { return; }
    const float newZoom = std::clamp(std::pow(ZoomStep, -wheelDelta) * camera2D_.zoom, MinZoom, MaxZoom);
    if (newZoom == camera2D_.zoom) { return; }
    if (anchor) {
        // Keep the world point under the anchor pointer under the pointer: the
        // same NDC point maps to a different world point after the zoom, so
        // shift the center by that difference.
        const Vec2 before = pointerToWorld2D(*anchor, camera2D_, ViewAspect);
        camera2D_.zoom = newZoom;
        const Vec2 after = pointerToWorld2D(*anchor, camera2D_, ViewAspect);
        camera2D_.center.x += before.x - after.x;
        camera2D_.center.y += before.y - after.y;
    } else {
        camera2D_.zoom = newZoom;
    }
}

void EditorSession::panCamera2D(const float deltaX, const float deltaY) {
    if (is3D() || !std::isfinite(deltaX) || !std::isfinite(deltaY)) { return; }
    const Vec2 size = viewSize2D(camera2D_.zoom, ViewAspect);
    // View-space x is right, y is up: dragging the view right moves the world left.
    camera2D_.center.x -= deltaX / size.x * 2.0F;
    camera2D_.center.y += deltaY / size.y * 2.0F;
}

void EditorSession::resetCamera2D() {
    camera2D_ = {defaultCameraCenter2D(), 1.0F};
    status_ = "Camera reset";
}

const Camera2D& EditorSession::camera2D() const noexcept { return camera2D_; }

void EditorSession::setSnapStep(const float step) {
    if (is3D() || step <= 0.0F || !std::isfinite(step)) { return; }
    snapStep_ = step;
    status_ = "Snap step set to " + std::to_string(static_cast<int>(step));
}

float EditorSession::snapStep() const noexcept { return snapStep_; }

void EditorSession::cycleSnapStep(const int direction) {
    // SnapSteps are ordered fine to coarse; positive `direction` goes coarser.
    const auto current = std::find(SnapSteps.begin(), SnapSteps.end(), snapStep_);
    const std::ptrdiff_t index = current == SnapSteps.end() ? 1 : current - SnapSteps.begin();
    const std::ptrdiff_t next = std::clamp(index + direction, std::ptrdiff_t{0},
                                            static_cast<std::ptrdiff_t>(SnapSteps.size() - 1));
    setSnapStep(SnapSteps[static_cast<std::size_t>(next)]);
}

core::Movement* EditorSession::addMovementToSelected() {
    auto* object = selectedObject();
    if (object == nullptr || editingLocked()) { return nullptr; }
    auto& movement = world().addMovement(*object);
    status_ = "Added movement to object " + std::to_string(object->id);
    return &movement;
}

bool EditorSession::removeMovementFromSelected() {
    auto* object = selectedObject();
    if (object == nullptr || editingLocked() || !world().removeMovement(*object)) { return false; }
    status_ = "Removed movement";
    return true;
}

ScriptedMovement* EditorSession::addScriptedToSelected(const std::string& typeName) {
    auto* object = selectedObject();
    const auto* descriptor = gamescripts::ScriptRegistry::instance().find(typeName);
    if (object == nullptr || editingLocked() || object->spriteRenderer() == nullptr || descriptor == nullptr) {
        return nullptr;
    }
    auto& movement = world().addScriptedMovement(*object, typeName);
    for (const auto& property : descriptor->properties) {
        movement.properties[property.name] = property.default_value;
    }
    status_ = "Added " + descriptor->label + " to object " + std::to_string(object->id);
    return &movement;
}

ScriptedMovement* EditorSession::scriptedOnSelected() {
    auto* object = selectedObject();
    return object == nullptr ? nullptr : object->scriptedMovement();
}

bool EditorSession::removeScriptedFromSelected() {
    auto* object = selectedObject();
    if (object == nullptr || editingLocked() || !world().removeScriptedMovement(*object)) { return false; }
    status_ = "Removed scripted movement";
    return true;
}

void EditorSession::setPlayerTile(const std::size_t tileIndex) {
    if (editingLocked() || tileIndex >= core::PaletteTileCount) { return; }
    world().setPlayerTile(tileIndex);
    status_ = "Player sprite set to tile " + std::to_string(tileIndex);
}

bool EditorSession::useSelectedSpriteForPlayer() {
    if (editingLocked() || is3D()) { return false; }
    const auto* object = selectedObject();
    const auto* renderer = object ? object->spriteRenderer() : nullptr;
    if (renderer == nullptr) {
        status_ = "Select a sprite to use as the player";
        return false;
    }
    world().setPlayerSprite(renderer->sprite);
    status_ = "Player sprite set to " + object->name;
    return true;
}

void EditorSession::useMaskWardenForPlayer() {
    if (editingLocked() || is3D()) { return; }
    world().setPlayerSprite(maskWardenSprite_);
    status_ = "Player sprite set to Mask Warden";
}

bool EditorSession::playAvailable() const noexcept { return play_.available(); }

bool EditorSession::playing() const noexcept { return play_.running(); }

bool EditorSession::canStartPlay() const noexcept { return levelLoaded_ && play_.available() && !play_.running(); }

bool EditorSession::playReplicatesScenes() const noexcept { return play_.replicatesScenes(); }

PlayerControlMode EditorSession::playerControlMode() const noexcept { return playerControlMode_; }

bool EditorSession::hasPlayerControlScript() const {
    return std::any_of(world().objects().begin(), world().objects().end(), [](const GameObject& object) {
        const auto* scripted = object.scriptedMovement();
        const auto* descriptor =
            scripted == nullptr ? nullptr : gamescripts::ScriptRegistry::instance().find(scripted->typeName);
        return descriptor != nullptr && static_cast<bool>(descriptor->playerInput);
    });
}

bool EditorSession::setPlayerControlMode(const PlayerControlMode mode) {
    if (!play_.running()) {
        status_ = "Player control mode can only be changed during Play";
        return false;
    }
    if (mode == PlayerControlMode::Script && !hasPlayerControlScript()) {
        status_ = "Add a Player Target Controller to a sprite in the active scene first";
        return false;
    }
    if (playerControlMode_ == mode) { return true; }
    playerControlMode_ = mode;
    status_ = mode == PlayerControlMode::Script ? "Script player control enabled" : "Human player control enabled";
    return true;
}

void EditorSession::onPlayStarted(std::string message) {
    pendingTile_.reset();
    pendingSprite_.reset();
    pendingMesh_.reset();
    pendingModel_.reset();
    overlappingScripts_.clear();
    playElapsed_ = 0.0;
    playerAnimationStarted_ = 0.0;
    playerFacing_ = PlayerFacing::Down;
    playerMoving_ = false;
    playerControlMode_ = PlayerControlMode::Human;
    playPlayerSprite_.reset();
    playPlayerAppearanceInitialized_ = false;
    if (!is3D()) { capturePlayerAppearance(); }
    status_ = std::move(message);
    MARIO_RUNTIME_LOG("play", "Play session started in scene=%" PRIu64 ": %s", level_.activeSceneId(), status_.c_str());
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
    logSceneActivity(true);
    updatePlayerAnimationLog();
#endif
}

void EditorSession::capturePlayerAppearance() {
    playPlayerSprite_ = world().playerSprite();
    playPlayerTile_ = world().playerTile();
    playPlayerAppearanceInitialized_ = true;
}

void EditorSession::reportStartFailure(const std::string& error, const char* fallback) {
    status_ = error.empty() ? fallback : error;
    MARIO_RUNTIME_LOG("play", "Play start failed: %s", status_.c_str());
}

bool EditorSession::startLocalPlay() {
    if (!canStartPlay()) { return false; }
    bindPlayScene();
    std::string error;
    if (!play_.startLocalHost(error)) {
        reportStartFailure(error, "Unable to start play session");
        return false;
    }
    onPlayStarted(play_.status());
    return true;
}

bool EditorSession::startHost(const std::uint16_t port) {
    if (!canStartPlay()) { return false; }
    bindPlayScene();
    std::string error;
    if (!play_.startLocalHost(error, port)) {
        reportStartFailure(error, "Unable to host");
        return false;
    }
    onPlayStarted("Hosting on port " + std::to_string(play_.boundPort().value_or(port)) +
                  "; waiting for another player to join");
    return true;
}

bool EditorSession::startJoin(const std::string& host, const std::uint16_t port) {
    if (!canStartPlay()) { return false; }
    bindPlayScene();
    std::string error;
    if (!play_.startClient(host, port, error)) {
        reportStartFailure(error, "Unable to join");
        return false;
    }
    onPlayStarted(play_.status());
    return true;
}

void EditorSession::stopPlay() {
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
    if (play_.running()) { logPlayStopped(); }
#endif
    play_.stop();
    playerControlMode_ = PlayerControlMode::Human;
    overlappingScripts_.clear();
    playPlayerSprite_.reset();
    playPlayerAppearanceInitialized_ = false;
    status_ = play_.status();
}

void EditorSession::update(const float deltaSeconds) {
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
    const bool wasPlaying = play_.running();
    const auto previousElapsed = playElapsed_;
#endif
    play_.pump(deltaSeconds);
    if (play_.running()) {
        playElapsed_ += deltaSeconds;
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
        logFinishedAnimations(previousElapsed);
#endif
        processScriptTriggers();
    }
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
    if (play_.running()) {
        updatePlayerAnimationLog();
    } else if (wasPlaying) {
        logPlayStopped();
    }
#endif
    for (const auto& event : play_.drainEvents()) {
        if (!event.message.empty()) { status_ = event.message; }
    }
}

void EditorSession::seedOverlappingScripts() {
    overlappingScripts_.clear();
    if (!play_.running() || is3D()) { return; }

    std::optional<RenderPlayer> localPlayer;
    for (const auto& player : renderPlayers()) {
        if (player.local) {
            localPlayer = player;
            break;
        }
    }
    if (!localPlayer) { return; }

    const Vec2 pMin = localPlayer->position.xy();
    const Vec2 pMax{pMin.x + localPlayer->size, pMin.y + localPlayer->size};

    for (const auto& object : world().objects()) {
        if (object.spriteRenderer() == nullptr) { continue; }
        const auto* scripted = object.scriptedMovement();
        if (scripted == nullptr) { continue; }
        const auto* descriptor = gamescripts::ScriptRegistry::instance().find(scripted->typeName);
        if (descriptor == nullptr || !descriptor->onPlayerTouch) { continue; }

        Vec2 sMin = object.transform.position.xy();
        if (const auto* movement = object.movement()) {
            const auto offset = core::movementOffset(*movement, playElapsed_);
            sMin.x += offset.x;
            sMin.y += offset.y;
        } else if (descriptor->offset) {
            const auto offset = descriptor->offset(scripted->properties, playElapsed_);
            sMin.x += offset.x;
            sMin.y += offset.y;
        }
        const Vec2 sMax{sMin.x + object.transform.scale.x, sMin.y + object.transform.scale.y};
        if (pMin.x < sMax.x && pMax.x > sMin.x && pMin.y < sMax.y && pMax.y > sMin.y) {
            overlappingScripts_.insert(object.id);
        }
    }
}

void EditorSession::processScriptTriggers() {
    if (!play_.running() || is3D()) {
        overlappingScripts_.clear();
        return;
    }

    std::optional<RenderPlayer> localPlayer;
    for (const auto& player : renderPlayers()) {
        if (player.local) {
            localPlayer = player;
            break;
        }
    }
    if (!localPlayer) { return; }

    const Vec2 pMin = localPlayer->position.xy();
    const Vec2 pMax{pMin.x + localPlayer->size, pMin.y + localPlayer->size};

    std::set<StableId> currentlyOverlapping;
    std::optional<StableId> pendingSceneSwitch;
    const StableId sceneId = level_.activeSceneId();

    for (const auto& object : world().objects()) {
        if (object.spriteRenderer() == nullptr) { continue; }
        const auto* scripted = object.scriptedMovement();
        if (scripted == nullptr) { continue; }
        const auto* descriptor = gamescripts::ScriptRegistry::instance().find(scripted->typeName);
        if (descriptor == nullptr || !descriptor->onPlayerTouch) { continue; }

        Vec2 sMin = object.transform.position.xy();
        if (const auto* movement = object.movement()) {
            const auto offset = core::movementOffset(*movement, playElapsed_);
            sMin.x += offset.x;
            sMin.y += offset.y;
        } else if (descriptor->offset) {
            const auto offset = descriptor->offset(scripted->properties, playElapsed_);
            sMin.x += offset.x;
            sMin.y += offset.y;
        }
        const Vec2 sMax{sMin.x + object.transform.scale.x, sMin.y + object.transform.scale.y};
        if (!(pMin.x < sMax.x && pMax.x > sMin.x && pMin.y < sMax.y && pMax.y > sMin.y)) { continue; }

        currentlyOverlapping.insert(object.id);
        if (overlappingScripts_.contains(object.id)) { continue; }

        gamescripts::ScriptContext context;
        context.currentSceneId = sceneId;
        context.playerPosition = pMin;
        context.switchScene = [&pendingSceneSwitch](const StableId targetSceneId) {
            pendingSceneSwitch = targetSceneId;
        };
        MARIO_RUNTIME_LOG("script", "Player touched scene=%" PRIu64 " object=%" PRIu64 " script=%s", sceneId, object.id,
                          scripted->typeName.c_str());
        descriptor->onPlayerTouch(scripted->properties, context);
        if (pendingSceneSwitch) { break; }
    }

    if (pendingSceneSwitch && switchScene(*pendingSceneSwitch)) { return; }
    overlappingScripts_ = std::move(currentlyOverlapping);
}

Vec2 EditorSession::scriptedPlayerInput() const {
    const auto players = play_.runtimePlayers();
    const auto localPlayer = std::find_if(players.begin(), players.end(), [](const RuntimePlayerProxy& player) {
        return player.local;
    });
    if (localPlayer == players.end()) { return {}; }

    gamescripts::ScriptContext context;
    context.currentSceneId = level_.activeSceneId();
    context.playerPosition = {localPlayer->x, localPlayer->y};
    for (const auto& object : world().objects()) {
        const auto* scripted = object.scriptedMovement();
        const auto* descriptor =
            scripted == nullptr ? nullptr : gamescripts::ScriptRegistry::instance().find(scripted->typeName);
        if (descriptor == nullptr || !descriptor->playerInput) { continue; }
        context.controllerPosition = object.transform.position.xy();
        return descriptor->playerInput(scripted->properties, context);
    }
    return {};
}

void EditorSession::submitInput(const ViewportInputState& input) {
    if (!play_.running()) { return; }
    auto direction = playerControlMode_ == PlayerControlMode::Script
                         ? scriptedPlayerInput()
                         : [&] {
                               const auto humanInput = normalizedViewportInput(input, true);
                               return Vec2{humanInput.x, humanInput.y};
                           }();
    const bool moving = direction.x != 0.0F || direction.y != 0.0F;
    auto facing = playerFacing_;
    if (moving) {
        facing = std::abs(direction.x) > std::abs(direction.y)
                     ? (direction.x > 0.0F ? PlayerFacing::Right : PlayerFacing::Left)
                     : (direction.y > 0.0F ? PlayerFacing::Up : PlayerFacing::Down);
    }
    if (moving != playerMoving_ || facing != playerFacing_) {
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
        if (moving != playerMoving_) {
            MARIO_RUNTIME_LOG("movement", "Local player movement input %s (scene=%" PRIu64 ")",
                              moving ? "started" : "stopped", level_.activeSceneId());
        }
#endif
        playerAnimationStarted_ = playElapsed_;
        playerMoving_ = moving;
        playerFacing_ = facing;
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
        updatePlayerAnimationLog();
#endif
    }
    if (is3D()) {
        // Make movement relative to where the camera is looking.
        const float yaw = activeScene().camera.yawDegrees * DegreesToRadians;
        direction = {direction.x * std::cos(yaw) - direction.y * std::sin(yaw),
                     direction.x * std::sin(yaw) + direction.y * std::cos(yaw)};
    }
    play_.submitInput({direction.x, direction.y});
}

double EditorSession::playElapsedSeconds() const noexcept { return playElapsed_; }

PlaySessionState EditorSession::playState() const { return play_.state(); }

std::string EditorSession::playStatus() const { return play_.status(); }

bool EditorSession::handleEscape() {
    if (play_.running()) {
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
        logPlayStopped();
#endif
        play_.stop();
        status_ = "Play stopped";
        return false;
    }
    return true;
}

const char* EditorSession::maskWardenAnimationId() const noexcept {
    constexpr std::array idle{"mask_warden_idle_down", "mask_warden_idle_up", "mask_warden_idle_left",
                              "mask_warden_idle_right"};
    constexpr std::array move{"mask_warden_move_down", "mask_warden_move_up", "mask_warden_move_left",
                              "mask_warden_move_right"};
    return (playerMoving_ ? move : idle)[static_cast<std::size_t>(playerFacing_)];
}

#ifdef MARIO_ENABLE_RUNTIME_LOGGING
void EditorSession::logSceneActivity(const bool starting) const {
    const auto sceneId = level_.activeSceneId();
    const auto* action = starting ? "started" : "stopped";
    for (const auto& object : world().objects()) {
        const auto* sprite = is3D() ? nullptr : object.spriteRenderer();
        if (sprite == nullptr && !(is3D() && object.meshRenderer())) { continue; }
        if (const auto* movement = object.movement()) {
            if (movement->distance > 0.0F && movement->speed > 0.0F) {
                MARIO_RUNTIME_LOG("movement", "Object movement %s: scene=%" PRIu64 " object=%" PRIu64, action, sceneId,
                                  object.id);
            }
        } else if (const auto* scripted = sprite ? object.scriptedMovement() : nullptr) {
            const auto* descriptor = gamescripts::ScriptRegistry::instance().find(scripted->typeName);
            if (descriptor && descriptor->offset) {
                MARIO_RUNTIME_LOG("movement", "Movement script %s: scene=%" PRIu64 " object=%" PRIu64 " script=%s",
                                  action, sceneId, object.id, scripted->typeName.c_str());
            }
        }
        if (sprite && sprite->sprite.animation && animationActive(*sprite->sprite.animation, playElapsed_)) {
            logObjectAnimation(action, sceneId, object, sprite->sprite);
        }
    }
}

void EditorSession::logFinishedAnimations(const double previousElapsed) const {
    if (is3D()) { return; }
    for (const auto& object : world().objects()) {
        const auto* renderer = object.spriteRenderer();
        if (!renderer || !renderer->sprite.animation) { continue; }
        const auto& animation = *renderer->sprite.animation;
        if (!animation.loop && animationActive(animation, previousElapsed) &&
            !animationActive(animation, playElapsed_)) {
            logObjectAnimation("finished", level_.activeSceneId(), object, renderer->sprite);
        }
    }
}

void EditorSession::updatePlayerAnimationLog() {
    const auto playerId = is3D() ? std::nullopt : play_.localPlayerId();
    const auto* sprite = playPlayerSprite_ ? &*playPlayerSprite_ : nullptr;
    const bool maskWarden = sprite && sprite->texture.assetId == MaskWardenAssetId;
    const double seconds = maskWarden ? playElapsed_ - playerAnimationStarted_ : playElapsed_;
    if (!playerId || !sprite || !sprite->animation || !animationActive(*sprite->animation, seconds)) {
        stopPlayerAnimationLog();
        return;
    }
    const auto* clip = maskWarden ? maskWardenAnimationId() : sprite->texture.assetId.c_str();
    if (loggedAnimatedPlayer_ == playerId && loggedPlayerAnimation_ == clip) { return; }
    stopPlayerAnimationLog();
    loggedAnimatedPlayer_ = playerId;
    loggedPlayerAnimation_ = clip;
    MARIO_RUNTIME_LOG("animation", "Local player animation started: player=%" PRIu32 " asset=%s", *playerId, clip);
}

void EditorSession::stopPlayerAnimationLog() {
    if (!loggedAnimatedPlayer_) { return; }
    MARIO_RUNTIME_LOG("animation", "Local player animation stopped: player=%" PRIu32 " asset=%s",
                      *loggedAnimatedPlayer_, loggedPlayerAnimation_.c_str());
    loggedAnimatedPlayer_.reset();
    loggedPlayerAnimation_.clear();
}

void EditorSession::logPlayStopped() {
    logSceneActivity(false);
    stopPlayerAnimationLog();
    if (playerMoving_) { MARIO_RUNTIME_LOG("movement", "Local player movement input stopped (Play ended)"); }
    MARIO_RUNTIME_LOG("play", "Play session ended in scene=%" PRIu64, level_.activeSceneId());
}
#endif

std::vector<RenderSprite> EditorSession::renderSprites(const std::optional<Vec2> hoverWorld) const {
    std::vector<RenderSprite> sprites;
    sprites.reserve(world().objects().size() + 1);
    const bool running = play_.running();
    for (const auto& object : world().objects()) {
        const auto* renderer = object.spriteRenderer();
        if (renderer == nullptr) { continue; }
        RenderSprite sprite;
        sprite.id = object.id;
        sprite.position = object.transform.position.xy();
        sprite.size = object.transform.scale.xy();
        sprite.textureCoordinates = spriteCoordinatesAt(renderer->sprite, running ? playElapsed_ : 0.0);
        sprite.texturePath = renderer->sprite.texture.resolvedPath;
        sprite.tint = renderer->tint;
        sprite.zIndex = object.zIndex;
        sprite.selected = selected_ && *selected_ == object.id;
        if (const auto* movement = object.movement()) {
            sprite.hasMovement = true;
            if (running) {
                const auto offset = core::movementOffset(*movement, playElapsed_);
                sprite.position.x += offset.x;
                sprite.position.y += offset.y;
            }
        } else if (const auto* scripted = object.scriptedMovement()) {
            const auto* descriptor = gamescripts::ScriptRegistry::instance().find(scripted->typeName);
            if (descriptor != nullptr && descriptor->offset) {
                sprite.hasMovement = true;
                if (running) {
                    const auto offset = descriptor->offset(scripted->properties, playElapsed_);
                    sprite.position.x += offset.x;
                    sprite.position.y += offset.y;
                }
            }
        }
        sprites.push_back(sprite);
    }
    std::stable_sort(sprites.begin(), sprites.end(), [](const RenderSprite& left, const RenderSprite& right) {
        if (left.zIndex != right.zIndex) { return left.zIndex < right.zIndex; }
        return left.id < right.id;
    });

    if ((pendingTile_ || pendingSprite_) && hoverWorld) {
        RenderSprite preview;
        preview.position = {snapToGrid(hoverWorld->x, snapStep_), snapToGrid(hoverWorld->y, snapStep_)};
        if (pendingSprite_) {
            const auto placement = spritePlacement(*pendingSprite_);
            const auto& sprite = *placement.sprite;
            preview.size = {placement.size, placement.size};
            preview.textureCoordinates = sprite.textureCoordinates;
            preview.texturePath = sprite.texture.resolvedPath;
        } else {
            preview.textureCoordinates = core::spriteCoordinatesForTile(*pendingTile_);
        }
        preview.tint.a = 0.55F;
        preview.preview = true;
        sprites.push_back(preview);
    }
    return sprites;
}

std::vector<RenderMesh> EditorSession::renderMeshes(const std::optional<Vec3> hoverGround) const {
    std::vector<RenderMesh> meshes;
    meshes.reserve(world().objects().size() + 1);
    const bool running = play_.running();
    for (const auto& object : world().objects()) {
        const auto* renderer = object.meshRenderer();
        if (renderer == nullptr) { continue; }
        RenderMesh mesh;
        mesh.id = object.id;
        mesh.shape = renderer->shape;
        mesh.position = object.transform.position;
        mesh.rotation = object.transform.rotation;
        mesh.scale = object.transform.scale;
        mesh.color = renderer->color;
        mesh.modelPath = renderer->modelPath;
        mesh.selected = selected_ && *selected_ == object.id;
        if (const auto* movement = object.movement()) {
            mesh.hasMovement = true;
            if (running) {
                const auto offset = core::movementOffset(*movement, playElapsed_);
                mesh.position.x += offset.x;
                mesh.position.y += offset.y;
            }
        }
        meshes.push_back(mesh);
    }

    if (pendingMesh_ && hoverGround) {
        RenderMesh preview;
        preview.shape = *pendingMesh_;
        preview.position = meshPlacementPosition(*pendingMesh_, *hoverGround);
        preview.scale = core::defaultMeshScale(*pendingMesh_);
        preview.color = core::defaultMeshColor(*pendingMesh_);
        if (pendingModel_) { preview.modelPath = *pendingModel_; }
        preview.color.a = 0.55F;
        preview.preview = true;
        meshes.push_back(preview);
    }
    return meshes;
}

std::vector<RenderPlayer> EditorSession::renderPlayers() const {
    std::vector<RenderPlayer> players;
    if (!play_.running()) { return players; }
    const auto sceneId = static_cast<std::uint32_t>(level_.activeSceneId());
    for (const auto& proxy : play_.runtimePlayers()) {
        if (!proxy.local && proxy.sceneId != 0 && proxy.sceneId != sceneId) { continue; }
        const bool usePlayAppearance = proxy.local && playPlayerAppearanceInitialized_;
        const auto& sprite = usePlayAppearance ? playPlayerSprite_ : world().playerSprite();
        const auto coordinates =
            sprite ? spriteCoordinatesAt(*sprite, playElapsed_)
                   : core::spriteCoordinatesForTile(usePlayAppearance ? playPlayerTile_ : world().playerTile());
        RenderPlayer player;
        player.id = proxy.id;
        player.position = {proxy.x, proxy.y, proxy.z};
        player.size = proxy.size;
        player.local = proxy.local;
        player.textureCoordinates = coordinates;
        if (sprite) { player.texturePath = sprite->texture.resolvedPath; }
        if (proxy.local && !is3D() && sprite && sprite->texture.assetId == MaskWardenAssetId) {
            const auto filename = std::string{maskWardenAnimationId()} + ".png";
            player.texturePath = sprite->texture.resolvedPath.parent_path() / filename;
            player.textureCoordinates = spriteCoordinatesAt(*sprite, playElapsed_ - playerAnimationStarted_);
        }
        player.color = {static_cast<float>(proxy.red) / 255.0F, static_cast<float>(proxy.green) / 255.0F,
                        static_cast<float>(proxy.blue) / 255.0F, 1.0F};
        if (!proxy.local) { player.tint = player.color; }
        players.push_back(player);
    }
    return players;
}

void EditorSession::render(render::IRenderer& renderer, const float aspect,
                           const std::optional<ViewPointer> hover) const {
    if (is3D()) {
        render3D(renderer, aspect, hover);
    } else {
        render2D(renderer, aspect, hover);
    }
}

void EditorSession::render2D(render::IRenderer& renderer, const float aspect,
                            const std::optional<ViewPointer> hover) const {
    const Vec2 size = viewSize2D(camera2D_.zoom, aspect);
    const float left = camera2D_.center.x - size.x * 0.5F;
    const float bottom = camera2D_.center.y - size.y * 0.5F;
    render::SceneCamera camera;
    camera.viewProjection = core::orthographic(left, left + size.x, bottom, bottom + size.y, -1.0F, 1.0F);
    renderer.beginScene(camera);

    // Grid at the snap step, hidden when a cell would be too small to read.
    const float screenHeightPixels = 720.0F;
    const float cellPixels = snapStep_ / size.y * screenHeightPixels;
    if (cellPixels >= MinGridPixels) {
        const float right = left + size.x;
        const float top = bottom + size.y;
        for (float x = std::floor(left / snapStep_) * snapStep_; x <= right; x += snapStep_) {
            renderer.drawLine({{x, bottom, 0.0F}, {x, top, 0.0F}, GridColor});
        }
        for (float y = std::floor(bottom / snapStep_) * snapStep_; y <= top; y += snapStep_) {
            renderer.drawLine({{left, y, 0.0F}, {right, y, 0.0F}, GridColor});
        }
    }

    const bool running = play_.running();
    const auto hoverWorld = hover ? std::optional<Vec2>{pointerToWorld2D(*hover, camera2D_, aspect)} : std::nullopt;
    for (const auto& sprite : renderSprites(hoverWorld)) {
        renderer.drawSprite(
            {Vec3{sprite.position}, sprite.size, sprite.textureCoordinates, sprite.tint, sprite.texturePath});
        if (sprite.selected) {
            drawRectangle(renderer, sprite.position, sprite.size, SelectionColor);
        } else if (sprite.hasMovement && !running) {
            drawRectangle(renderer, sprite.position, sprite.size, MovementColor);
        }
    }

    for (const auto& player : renderPlayers()) {
        const Vec2 playerSize{player.size, player.size};
        renderer.drawSprite(
            {Vec3{player.position.xy()}, playerSize, player.textureCoordinates, player.tint, player.texturePath});
        if (player.local) { drawRectangle(renderer, player.position.xy(), playerSize, LocalPlayerColor); }
    }
    renderer.endScene();
}

void EditorSession::render3D(render::IRenderer& renderer, const float aspect,
                             const std::optional<ViewPointer> hover) const {
    render::SceneCamera camera;
    camera.viewProjection = core::orbitViewProjection(activeScene().camera, aspect);
    camera.clearColor = {0.10F, 0.12F, 0.15F, 1.0F};
    renderer.beginScene(camera);

    for (float offset = -GroundExtent; offset <= GroundExtent; offset += GridSize) {
        const auto color = offset == 0.0F ? AxisColor : GridColor;
        renderer.drawLine({{offset, 0.0F, -GroundExtent}, {offset, 0.0F, GroundExtent}, color});
        renderer.drawLine({{-GroundExtent, 0.0F, offset}, {GroundExtent, 0.0F, offset}, color});
    }

    std::optional<Vec3> hoverGround;
    if (hover) {
        const auto ray = pickRay(*hover, aspect);
        if (const auto distance = core::intersectGround(ray)) { hoverGround = ray.at(*distance); }
    }

    const bool running = play_.running();
    const auto meshes = renderMeshes(hoverGround);
    for (const auto& mesh : meshes) {
        const core::MeshAsset* custom =
            mesh.shape == core::MeshShape::Custom ? meshCache_.get(mesh.modelPath) : nullptr;
        renderer.drawMesh({mesh.shape, meshModel(mesh), mesh.color, custom});
    }
    for (const auto& mesh : meshes) {
        if (mesh.selected) {
            drawWireBox(renderer, meshModel(mesh, 1.03F), SelectionColor);
        } else if (mesh.hasMovement && !running) {
            drawWireBox(renderer, meshModel(mesh, 1.03F), MovementColor);
        }
    }

    for (const auto& player : renderPlayers()) {
        const auto model = core::composeTransform(player.position + Vec3{0.0F, player.size * 0.5F, 0.0F}, {},
                                                  {player.size, player.size, player.size});
        renderer.drawMesh({core::MeshShape::Cube, model, player.color});
        if (player.local) {
            drawWireBox(renderer,
                        core::composeTransform(player.position + Vec3{0.0F, player.size * 0.5F, 0.0F}, {},
                                               Vec3{player.size, player.size, player.size} * 1.05F),
                        LocalPlayerColor);
        }
    }
    renderer.endScene();
}

} // namespace mario::editor
