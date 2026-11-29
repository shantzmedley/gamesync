#include "mario/editor/EditorSession.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace mario::editor {

using core::GameObject;
using core::StableId;
using core::Vec2;

float snapToGrid(const float value) {
    return std::floor(value / GridSize) * GridSize;
}

EditorSession::EditorSession(
    std::unique_ptr<core::ILevelStore> store,
    std::unique_ptr<INetworkPlaySession> playSession)
    : store_(std::move(store)),
      play_(world_, std::move(playSession)) {}

bool EditorSession::loadLevel() {
    try {
        world_ = store_->load();
        levelLoaded_ = true;
        selected_.reset();
        if (!world_.objects().empty()) {
            selected_ = world_.objects().front().id;
        }
        status_ = "Loaded " + std::to_string(world_.objects().size()) + " objects";
        return true;
    } catch (const std::exception& error) {
        levelLoaded_ = false;
        status_ = std::string("Level load failed: ") + error.what();
        return false;
    }
}

bool EditorSession::save(const std::string& successMessage) {
    if (!levelLoaded_) {
        status_ = "Save disabled because the level did not load successfully";
        return false;
    }
    try {
        store_->save(world_);
        status_ = successMessage;
        return true;
    } catch (const std::exception& error) {
        status_ = std::string("Save failed: ") + error.what();
        return false;
    }
}

bool EditorSession::levelLoaded() const noexcept {
    return levelLoaded_;
}

core::World& EditorSession::world() noexcept {
    return world_;
}

const core::World& EditorSession::world() const noexcept {
    return world_;
}

const core::ProjectPaths& EditorSession::paths() const noexcept {
    return store_->paths();
}

const std::string& EditorSession::status() const noexcept {
    return status_;
}

void EditorSession::setStatus(std::string message) {
    status_ = std::move(message);
}

std::optional<StableId> EditorSession::selectedId() const noexcept {
    return selected_;
}

GameObject* EditorSession::selectedObject() {
    return selected_ ? world_.find(*selected_) : nullptr;
}

bool EditorSession::selectAt(const Vec2 worldPosition) {
    const GameObject* best = nullptr;
    for (const auto& object : world_.objects()) {
        if (object.spriteRenderer() == nullptr) {
            continue;
        }
        const auto& position = object.transform.position;
        const auto& scale = object.transform.scale;
        const bool inside =
            worldPosition.x >= position.x && worldPosition.x <= position.x + scale.x &&
            worldPosition.y >= position.y && worldPosition.y <= position.y + scale.y;
        if (!inside) {
            continue;
        }
        if (best == nullptr ||
            object.zIndex > best->zIndex ||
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

void EditorSession::beginPlacement(const std::size_t tileIndex) {
    if (tileIndex >= core::PaletteTileCount || editingLocked()) {
        return;
    }
    pendingTile_ = tileIndex;
    status_ = "Tile " + std::to_string(tileIndex) + " selected; click the viewport to place";
}

void EditorSession::cancelPlacement() {
    if (pendingTile_) {
        pendingTile_.reset();
        status_ = "Placement cancelled";
    }
}

std::optional<std::size_t> EditorSession::pendingTile() const noexcept {
    return pendingTile_;
}

GameObject* EditorSession::placeAt(const Vec2 worldPosition) {
    if (!pendingTile_ || !levelLoaded_ || editingLocked()) {
        return nullptr;
    }
    auto& placed = world_.createSpriteObject(
        *pendingTile_,
        {snapToGrid(worldPosition.x), snapToGrid(worldPosition.y)},
        store_->paths().spriteSheet());
    selected_ = placed.id;
    pendingTile_.reset();
    status_ = "Placed object " + std::to_string(placed.id) + " on the 32-unit grid";
    return &placed;
}

void EditorSession::clickAt(const Vec2 worldPosition) {
    if (editingLocked()) {
        status_ = "Editing is locked while Play is running";
    } else if (pendingTile_ && levelLoaded_) {
        placeAt(worldPosition);
    } else {
        selectAt(worldPosition);
    }
}

bool EditorSession::editingLocked() const noexcept {
    return play_.running();
}

core::Movement* EditorSession::addMovementToSelected() {
    auto* object = selectedObject();
    if (object == nullptr || editingLocked()) {
        return nullptr;
    }
    auto& movement = world_.addMovement(*object);
    status_ = "Added movement to object " + std::to_string(object->id);
    return &movement;
}

bool EditorSession::removeMovementFromSelected() {
    auto* object = selectedObject();
    if (object == nullptr || editingLocked() || !world_.removeMovement(*object)) {
        return false;
    }
    status_ = "Removed movement";
    return true;
}

bool EditorSession::deleteSelected() {
    if (!selected_ || editingLocked() || !world_.removeObject(*selected_)) {
        return false;
    }
    status_ = "Deleted object " + std::to_string(*selected_);
    selected_.reset();
    return true;
}

void EditorSession::setPlayerTile(const std::size_t tileIndex) {
    if (editingLocked() || tileIndex >= core::PaletteTileCount) {
        return;
    }
    world_.setPlayerTile(tileIndex);
    status_ = "Player sprite set to tile " + std::to_string(tileIndex);
}

bool EditorSession::playAvailable() const noexcept {
    return play_.available();
}

bool EditorSession::playing() const noexcept {
    return play_.running();
}

bool EditorSession::canStartPlay() const noexcept {
    return levelLoaded_ && play_.available() && !play_.running();
}

void EditorSession::onPlayStarted(std::string message) {
    pendingTile_.reset();
    playElapsed_ = 0.0;
    status_ = std::move(message);
}

void EditorSession::reportStartFailure(const std::string& error, const char* fallback) {
    status_ = error.empty() ? fallback : error;
}

bool EditorSession::startLocalPlay() {
    if (!canStartPlay()) {
        return false;
    }
    std::string error;
    if (!play_.startLocalHost(error)) {
        reportStartFailure(error, "Unable to start play session");
        return false;
    }
    onPlayStarted(play_.status());
    return true;
}

bool EditorSession::startHost(const std::uint16_t port) {
    if (!canStartPlay()) {
        return false;
    }
    std::string error;
    if (!play_.startLocalHost(error, port)) {
        reportStartFailure(error, "Unable to host");
        return false;
    }
    onPlayStarted(
        "Hosting on port " + std::to_string(play_.boundPort().value_or(port)) +
        "; waiting for another player to join");
    return true;
}

bool EditorSession::startJoin(const std::string& host, const std::uint16_t port) {
    if (!canStartPlay()) {
        return false;
    }
    std::string error;
    if (!play_.startClient(host, port, error)) {
        reportStartFailure(error, "Unable to join");
        return false;
    }
    onPlayStarted(play_.status());
    return true;
}

void EditorSession::stopPlay() {
    play_.stop();
    status_ = play_.status();
}

void EditorSession::update(const float deltaSeconds) {
    play_.pump(deltaSeconds);
    if (play_.running()) {
        playElapsed_ += deltaSeconds;
    }
    for (const auto& event : play_.drainEvents()) {
        if (!event.message.empty()) {
            status_ = event.message;
        }
    }
}

void EditorSession::submitInput(const ViewportInputState& input) {
    if (play_.running()) {
        play_.submitViewportInput(input);
    }
}

double EditorSession::playElapsedSeconds() const noexcept {
    return playElapsed_;
}

PlaySessionState EditorSession::playState() const {
    return play_.state();
}

std::string EditorSession::playStatus() const {
    return play_.status();
}

EditorPlayIntegration& EditorSession::playIntegration() noexcept {
    return play_;
}

bool EditorSession::handleEscape() {
    if (play_.running()) {
        play_.stop();
        status_ = "Play stopped";
        return false;
    }
    return true;
}

std::vector<RenderSprite> EditorSession::renderSprites(
    const std::optional<Vec2> hoverWorld) const {
    std::vector<RenderSprite> sprites;
    sprites.reserve(world_.objects().size() + 1);
    const bool running = play_.running();
    for (const auto& object : world_.objects()) {
        const auto* renderer = object.spriteRenderer();
        if (renderer == nullptr) {
            continue;
        }
        RenderSprite sprite;
        sprite.id = object.id;
        sprite.position = object.transform.position;
        sprite.size = object.transform.scale;
        sprite.textureCoordinates = renderer->sprite.textureCoordinates;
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
        }
        sprites.push_back(sprite);
    }
    std::stable_sort(
        sprites.begin(),
        sprites.end(),
        [](const RenderSprite& left, const RenderSprite& right) {
            if (left.zIndex != right.zIndex) {
                return left.zIndex < right.zIndex;
            }
            return left.id < right.id;
        });

    if (pendingTile_ && hoverWorld) {
        RenderSprite preview;
        preview.position = {snapToGrid(hoverWorld->x), snapToGrid(hoverWorld->y)};
        preview.textureCoordinates = core::spriteCoordinatesForTile(*pendingTile_);
        preview.tint.a = 0.55F;
        preview.preview = true;
        sprites.push_back(preview);
    }
    return sprites;
}

std::vector<RenderPlayer> EditorSession::renderPlayers() const {
    std::vector<RenderPlayer> players;
    if (!play_.running()) {
        return players;
    }
    const auto coordinates = core::spriteCoordinatesForTile(world_.playerTile());
    for (const auto& proxy : play_.runtimePlayers()) {
        RenderPlayer player;
        player.id = proxy.id;
        player.position = {proxy.x, proxy.y};
        player.size = proxy.size;
        player.local = proxy.local;
        player.textureCoordinates = coordinates;
        if (!proxy.local) {
            player.tint = {
                static_cast<float>(proxy.red) / 255.0F,
                static_cast<float>(proxy.green) / 255.0F,
                static_cast<float>(proxy.blue) / 255.0F,
                1.0F
            };
        }
        players.push_back(player);
    }
    return players;
}

} // namespace mario::editor
