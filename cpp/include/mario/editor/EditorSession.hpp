#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "mario/core/Level.hpp"
#include "mario/core/LevelStore.hpp"
#include "mario/core/Math3D.hpp"
#include "mario/core/MeshAsset.hpp"
#include "mario/core/World.hpp"
#include "mario/editor/EditorPlayIntegration.hpp"
#include "mario/editor/INetworkPlaySession.hpp"
#include "mario/render/IRenderer.hpp"

namespace mario::editor {

inline constexpr float GridSize = 32.0F;
inline constexpr std::array<float, 3> SnapSteps{{16.0F, GridSize, 64.0F}};

[[nodiscard]] float snapToGrid(float value);
[[nodiscard]] float snapToGrid(float value, float snapStep);

// Where a new mesh goes when the pointer hits the ground at `ground`: a cube
// fills one grid cell and rests on the ground; a plane is centered on a grid
// corner at ground level.
[[nodiscard]] core::Vec3 meshPlacementPosition(core::MeshShape shape, core::Vec3 ground);

// A position inside the scene view in normalized device coordinates: x runs
// left to right and y bottom to top, both from -1 to 1.
struct ViewPointer {
    float x = 0.0F;
    float y = 0.0F;
};

// Editor view of a 2D scene: `center` is the world point at the middle of the
// view and `zoom` scales the visible area. Transient editor state, never saved
// into the level.
struct Camera2D {
    core::Vec2 center{};
    float zoom = 1.0F;
};

// The visible world rectangle for a camera over a view with `aspect`
// (width / height): width is WorldWidth / zoom, keeping the level height
// constant like a fixed 16:9 window.
[[nodiscard]] core::Vec2 viewSize2D(float zoom, float aspect);
// World position under the pointer for a 2D camera.
[[nodiscard]] core::Vec2 pointerToWorld2D(ViewPointer pointer, const Camera2D& camera, float aspect);

// A sprite ready to draw, in world coordinates.
struct RenderSprite {
    core::StableId id = 0;
    core::Vec2 position{};
    core::Vec2 size{32.0F, 32.0F};
    std::array<core::Vec2, 4> textureCoordinates{};
    std::filesystem::path texturePath;
    core::Color tint{};
    int zIndex = 0;
    bool selected = false;
    bool hasMovement = false;
    bool preview = false;
};

// A mesh ready to draw. `position` is the mesh center.
struct RenderMesh {
    core::StableId id = 0;
    core::MeshShape shape = core::MeshShape::Cube;
    core::Vec3 position{};
    core::Vec3 rotation{};
    core::Vec3 scale{32.0F, 32.0F, 32.0F};
    core::Color color{};
    std::filesystem::path modelPath;
    bool selected = false;
    bool hasMovement = false;
    bool preview = false;
};

// A player in the active scene. In a 2D scene `position` is the bottom-left
// corner of the sprite; in a 3D scene it is the point the player stands on.
struct RenderPlayer {
    std::uint32_t id = 0;
    core::Vec3 position{};
    float size = 32.0F;
    bool local = false;
    std::array<core::Vec2, 4> textureCoordinates{};
    std::filesystem::path texturePath;
    // Sprite tint for 2D scenes: white for the local player.
    core::Color tint{};
    // Identifying color, used for the player's cube in 3D scenes.
    core::Color color{};
};

enum class PlayerControlMode { Human, Script };

// All editor state and behavior, independent of SDL, ImGui, the GPU and the
// file system. Dependencies (level storage, network session) are injected.
class EditorSession {
public:
    EditorSession(std::unique_ptr<core::ILevelStore> store, std::unique_ptr<INetworkPlaySession> playSession);

    // Level
    bool loadLevel();
    bool save(const std::string& successMessage = "Saved level");
    [[nodiscard]] bool levelLoaded() const noexcept;
    [[nodiscard]] const core::Level& level() const noexcept;
    [[nodiscard]] const core::ProjectPaths& paths() const noexcept;

    // Scenes. Selection, placement and rendering apply to the active scene.
    [[nodiscard]] const core::Scene& activeScene() const noexcept;
    [[nodiscard]] bool is3D() const noexcept;
    // The active scene's objects.
    [[nodiscard]] core::World& world() noexcept;
    [[nodiscard]] const core::World& world() const noexcept;
    // Adds a scene and makes it active. An empty name gets a default.
    core::Scene* addScene(const std::string& name, core::SceneKind kind);
    bool removeScene(core::StableId id);
    // Allowed during play: the local player moves to the new scene.
    bool switchScene(core::StableId id);

    // Status line
    [[nodiscard]] const std::string& status() const noexcept;
    void setStatus(std::string message);

    // Selection
    [[nodiscard]] std::optional<core::StableId> selectedId() const noexcept;
    [[nodiscard]] core::GameObject* selectedObject();
    bool selectAt(core::Vec2 worldPosition);
    bool selectWithRay(const core::Ray& ray);
    bool deleteSelected();
    [[nodiscard]] bool editingLocked() const noexcept;

    // Sprite placement (2D scenes)
    void beginPlacement(std::size_t tileIndex);
    void beginLanternSeedPlacement();
    void beginMaskWardenPlacement();
    struct ForestSprite {
        const char* label;
        core::Sprite sprite;
        float size;
        int layer;
    };
    void beginForestSpritePlacement(std::size_t index);
    [[nodiscard]] const std::vector<ForestSprite>& forestSprites() const noexcept { return forestSprites_; }
    [[nodiscard]] bool pendingForestSprite(std::size_t index) const noexcept;
    [[nodiscard]] bool hasPendingSpritePlacement() const noexcept { return pendingTile_ || pendingSprite_; }
    [[nodiscard]] const core::Sprite& lanternSeedSprite() const noexcept;
    [[nodiscard]] const core::Sprite& maskWardenSprite() const noexcept;
    [[nodiscard]] bool pendingLanternSeed() const noexcept;
    [[nodiscard]] bool pendingMaskWarden() const noexcept;
    [[nodiscard]] std::optional<std::size_t> pendingTile() const noexcept;
    core::GameObject* placeAt(core::Vec2 worldPosition);
    // Left click in a 2D scene: place, select, or report that editing is locked.
    void clickAt(core::Vec2 worldPosition);

    // Mesh placement (3D scenes)
    void beginMeshPlacement(core::MeshShape shape);
    void beginCustomMeshPlacement(const std::filesystem::path& modelPath);
    [[nodiscard]] std::optional<core::MeshShape> pendingMesh() const noexcept;
    [[nodiscard]] const std::optional<std::filesystem::path>& pendingModel() const noexcept;
    [[nodiscard]] std::vector<std::filesystem::path> availableModels() const;
    void reloadModels();
    core::GameObject* placeMeshAt(core::Vec3 groundPosition);
    // Left click in a 3D scene.
    void clickRay(const core::Ray& ray);

    // Cancels sprite or mesh placement.
    void cancelPlacement();

    // Pointer input for either scene kind. `aspect` is the view's width
    // divided by its height.
    [[nodiscard]] core::Ray pickRay(ViewPointer pointer, float aspect) const;
    void click(ViewPointer pointer, float aspect);

    // 3D scene camera
    void orbitCamera(float yawDeltaDegrees, float pitchDeltaDegrees);
    // Multiplies the camera distance; factors below 1 zoom in.
    void zoomCamera(float factor);

    // 2D scene camera. `wheelDelta` is the mouse-wheel notches; zooming is
    // anchored at `anchor` so the world point under it stays under it.
    void zoomCamera2D(float wheelDelta, std::optional<ViewPointer> anchor);
    // Pans by view-space pixels: x right, y up.
    void panCamera2D(float deltaX, float deltaY);
    void resetCamera2D();
    [[nodiscard]] const Camera2D& camera2D() const noexcept;

    // 2D placement snapping. `step` is the snap step in world units.
    void setSnapStep(float step);
    [[nodiscard]] float snapStep() const noexcept;
    // Cycles through SnapSteps; positive selects a finer step.
    void cycleSnapStep(int direction);

    // Movement & sprite configuration
    core::Movement* addMovementToSelected();
    bool removeMovementFromSelected();
    // Attaches any registered gamescript behavior (see
    // cpp/src/gamescripts and gamescripts::ScriptRegistry).
    core::ScriptedMovement* addScriptedToSelected(const std::string& typeName);
    core::ScriptedMovement* scriptedOnSelected();
    bool removeScriptedFromSelected();
    void setPlayerTile(std::size_t tileIndex);
    bool useSelectedSpriteForPlayer();
    void useMaskWardenForPlayer();

    // Play
    [[nodiscard]] bool playAvailable() const noexcept;
    [[nodiscard]] bool playing() const noexcept;
    [[nodiscard]] bool canStartPlay() const noexcept;
    // True when the network session keeps players in different scenes apart.
    [[nodiscard]] bool playReplicatesScenes() const noexcept;
    bool startLocalPlay();
    bool startHost(std::uint16_t port);
    bool startJoin(const std::string& host, std::uint16_t port);
    void stopPlay();
    void update(float deltaSeconds);
    void submitInput(const ViewportInputState& input);
    [[nodiscard]] PlayerControlMode playerControlMode() const noexcept;
    [[nodiscard]] bool hasPlayerControlScript() const;
    bool setPlayerControlMode(PlayerControlMode mode);
    [[nodiscard]] double playElapsedSeconds() const noexcept;
    [[nodiscard]] PlaySessionState playState() const;
    [[nodiscard]] std::string playStatus() const;

    // Returns true when the editor should quit (Escape while not playing).
    bool handleEscape();

    // Render data for the active scene
    [[nodiscard]] std::vector<RenderSprite> renderSprites(std::optional<core::Vec2> hoverWorld = std::nullopt) const;
    [[nodiscard]] std::vector<RenderMesh> renderMeshes(std::optional<core::Vec3> hoverGround = std::nullopt) const;
    // Players in the active scene.
    [[nodiscard]] std::vector<RenderPlayer> renderPlayers() const;

    // Draws the active scene: grid, objects, selection, placement preview and
    // players.
    void render(render::IRenderer& renderer, float aspect, std::optional<ViewPointer> hover = std::nullopt) const;

private:
    enum class PlayerFacing { Down, Up, Left, Right };
    enum SpriteSlot : std::size_t { LanternSeedSlot, MaskWardenSlot, FirstForestSlot };
    struct SpritePlacement {
        const core::Sprite* sprite;
        const char* label;
        float size = GridSize;
        int layer = 0;
    };
    [[nodiscard]] SpritePlacement spritePlacement(std::size_t slot) const;
    void beginSpritePlacement(std::size_t slot);

    void render2D(render::IRenderer& renderer, float aspect, std::optional<ViewPointer> hover) const;
    void render3D(render::IRenderer& renderer, float aspect, std::optional<ViewPointer> hover) const;
    void clearSceneState();
    void bindPlayScene();
    void onPlayStarted(std::string message);
    void capturePlayerAppearance();
    void reportStartFailure(const std::string& error, const char* fallback);
    [[nodiscard]] core::Vec2 scriptedPlayerInput() const;
    void processScriptTriggers();
    void seedOverlappingScripts();
    [[nodiscard]] const char* maskWardenAnimationId() const noexcept;
#ifdef MARIO_ENABLE_RUNTIME_LOGGING
    void logSceneActivity(bool starting) const;
    void logFinishedAnimations(double previousElapsed) const;
    void updatePlayerAnimationLog();
    void stopPlayerAnimationLog();
    void logPlayStopped();

    std::optional<std::uint32_t> loggedAnimatedPlayer_;
    std::string loggedPlayerAnimation_;
#endif

    std::unique_ptr<core::ILevelStore> store_;
    core::Level level_;
    EditorPlayIntegration play_;
    core::Sprite lanternSeedSprite_;
    core::Sprite maskWardenSprite_;
    std::vector<ForestSprite> forestSprites_;
    std::optional<core::Sprite> playPlayerSprite_;
    std::size_t playPlayerTile_ = 0;
    bool playPlayerAppearanceInitialized_ = false;
    std::optional<core::StableId> selected_;
    std::optional<std::size_t> pendingTile_;
    std::optional<std::size_t> pendingSprite_;
    std::optional<core::MeshShape> pendingMesh_;
    std::optional<std::filesystem::path> pendingModel_;
    core::MeshAssetCache meshCache_;
    std::set<core::StableId> overlappingScripts_;
    Camera2D camera2D_{};
    float snapStep_ = GridSize;
    double playElapsed_ = 0.0;
    double playerAnimationStarted_ = 0.0;
    PlayerFacing playerFacing_ = PlayerFacing::Down;
    bool playerMoving_ = false;
    PlayerControlMode playerControlMode_ = PlayerControlMode::Human;
    std::string status_ = "Initializing";
    bool levelLoaded_ = false;
};

} // namespace mario::editor
