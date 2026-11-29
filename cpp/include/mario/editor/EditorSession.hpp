#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mario/core/LevelStore.hpp"
#include "mario/core/World.hpp"
#include "mario/editor/EditorPlayIntegration.hpp"
#include "mario/editor/INetworkPlaySession.hpp"

namespace mario::editor {

inline constexpr float GridSize = 32.0F;

[[nodiscard]] float snapToGrid(float value);

// A sprite ready to draw, in world coordinates. Produced by EditorSession so
// rendering is a dumb projection and the layout logic is unit-testable.
struct RenderSprite {
    core::StableId id = 0;
    core::Vec2 position{};
    core::Vec2 size{32.0F, 32.0F};
    std::array<core::Vec2, 4> textureCoordinates{};
    core::Color tint{};
    int zIndex = 0;
    bool selected = false;
    bool hasMovement = false;
    bool preview = false;
};

struct RenderPlayer {
    std::uint32_t id = 0;
    core::Vec2 position{};
    float size = 32.0F;
    bool local = false;
    std::array<core::Vec2, 4> textureCoordinates{};
    core::Color tint{};
};

// All editor state and behavior, independent of SDL, ImGui, and the file
// system. Dependencies (level storage, network session) are injected.
class EditorSession {
public:
    EditorSession(
        std::unique_ptr<core::ILevelStore> store,
        std::unique_ptr<INetworkPlaySession> playSession);

    // Level
    bool loadLevel();
    bool save(const std::string& successMessage = "Saved level");
    [[nodiscard]] bool levelLoaded() const noexcept;
    [[nodiscard]] core::World& world() noexcept;
    [[nodiscard]] const core::World& world() const noexcept;
    [[nodiscard]] const core::ProjectPaths& paths() const noexcept;

    // Status line
    [[nodiscard]] const std::string& status() const noexcept;
    void setStatus(std::string message);

    // Selection & placement
    [[nodiscard]] std::optional<core::StableId> selectedId() const noexcept;
    [[nodiscard]] core::GameObject* selectedObject();
    bool selectAt(core::Vec2 worldPosition);
    void beginPlacement(std::size_t tileIndex);
    void cancelPlacement();
    [[nodiscard]] std::optional<std::size_t> pendingTile() const noexcept;
    core::GameObject* placeAt(core::Vec2 worldPosition);
    // Left click in the viewport: place, select, or report that editing is locked.
    void clickAt(core::Vec2 worldPosition);
    [[nodiscard]] bool editingLocked() const noexcept;

    // Movement & sprite configuration
    core::Movement* addMovementToSelected();
    bool removeMovementFromSelected();
    bool deleteSelected();
    void setPlayerTile(std::size_t tileIndex);

    // Play
    [[nodiscard]] bool playAvailable() const noexcept;
    [[nodiscard]] bool playing() const noexcept;
    [[nodiscard]] bool canStartPlay() const noexcept;
    bool startLocalPlay();
    bool startHost(std::uint16_t port);
    bool startJoin(const std::string& host, std::uint16_t port);
    void stopPlay();
    void update(float deltaSeconds);
    void submitInput(const ViewportInputState& input);
    [[nodiscard]] double playElapsedSeconds() const noexcept;
    [[nodiscard]] PlaySessionState playState() const;
    [[nodiscard]] std::string playStatus() const;
    [[nodiscard]] EditorPlayIntegration& playIntegration() noexcept;

    // Returns true when the editor should quit (Escape while not playing).
    bool handleEscape();

    // Rendering data
    [[nodiscard]] std::vector<RenderSprite> renderSprites(
        std::optional<core::Vec2> hoverWorld = std::nullopt) const;
    [[nodiscard]] std::vector<RenderPlayer> renderPlayers() const;

private:
    void onPlayStarted(std::string message);
    void reportStartFailure(const std::string& error, const char* fallback);

    std::unique_ptr<core::ILevelStore> store_;
    core::World world_;
    EditorPlayIntegration play_;
    std::optional<core::StableId> selected_;
    std::optional<std::size_t> pendingTile_;
    double playElapsed_ = 0.0;
    std::string status_ = "Initializing";
    bool levelLoaded_ = false;
};

} // namespace mario::editor
