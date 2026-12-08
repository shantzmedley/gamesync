#include "mario/core/World.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace mario::core {

SpriteRenderer* GameObject::spriteRenderer() {
    for (auto& component : components) {
        if (auto* sprite = std::get_if<SpriteRenderer>(&component)) { return sprite; }
    }
    return nullptr;
}

const SpriteRenderer* GameObject::spriteRenderer() const {
    for (const auto& component : components) {
        if (const auto* sprite = std::get_if<SpriteRenderer>(&component)) { return sprite; }
    }
    return nullptr;
}

Movement* GameObject::movement() {
    for (auto& component : components) {
        if (auto* value = std::get_if<Movement>(&component)) { return value; }
    }
    return nullptr;
}

const Movement* GameObject::movement() const {
    for (const auto& component : components) {
        if (const auto* value = std::get_if<Movement>(&component)) { return value; }
    }
    return nullptr;
}

ScriptedMovement* GameObject::scriptedMovement() {
    for (auto& component : components) {
        if (auto* value = std::get_if<ScriptedMovement>(&component)) { return value; }
    }
    return nullptr;
}

const ScriptedMovement* GameObject::scriptedMovement() const {
    for (const auto& component : components) {
        if (const auto* value = std::get_if<ScriptedMovement>(&component)) { return value; }
    }
    return nullptr;
}

MeshRenderer* GameObject::meshRenderer() {
    for (auto& component : components) {
        if (auto* value = std::get_if<MeshRenderer>(&component)) { return value; }
    }
    return nullptr;
}

const MeshRenderer* GameObject::meshRenderer() const {
    for (const auto& component : components) {
        if (const auto* value = std::get_if<MeshRenderer>(&component)) { return value; }
    }
    return nullptr;
}

const std::vector<GameObject>& World::objects() const noexcept { return objects_; }

std::vector<GameObject>& World::objects() noexcept { return objects_; }

GameObject* World::find(const StableId id) {
    const auto found =
        std::find_if(objects_.begin(), objects_.end(), [id](const GameObject& object) { return object.id == id; });
    return found == objects_.end() ? nullptr : &*found;
}

const GameObject* World::find(const StableId id) const {
    const auto found =
        std::find_if(objects_.begin(), objects_.end(), [id](const GameObject& object) { return object.id == id; });
    return found == objects_.end() ? nullptr : &*found;
}

GameObject& World::createSpriteObject(const std::size_t tileIndex, const Vec2 position,
                                      const std::filesystem::path& spriteSheetPath) {
    if (tileIndex >= PaletteTileCount) { throw std::out_of_range("Sprite tile index must be in [0, 25]"); }
    Sprite sprite;
    sprite.texture.resolvedPath = spriteSheetPath;
    sprite.textureCoordinates = spriteCoordinatesForTile(tileIndex);
    return createSpriteObject(std::move(sprite), position, "Square");
}

GameObject& World::createSpriteObject(Sprite sprite, const Vec2 position, std::string name) {
    GameObject object;
    object.id = nextObjectId_++;
    object.name = std::move(name);
    object.transform.position = position;
    object.transform.scale = {32.0F, 32.0F, 32.0F};

    SpriteRenderer renderer;
    renderer.id = nextComponentId_++;
    renderer.sprite = std::move(sprite);
    object.components.emplace_back(std::move(renderer));

    objects_.emplace_back(std::move(object));
    return objects_.back();
}

GameObject& World::createMeshObject(const MeshShape shape, const Vec3 position) {
    GameObject object;
    object.id = nextObjectId_++;
    object.name = shape == MeshShape::Cube ? "Cube" : shape == MeshShape::Plane ? "Plane" : "Mesh";
    object.transform.position = position;
    object.transform.scale = defaultMeshScale(shape);

    MeshRenderer renderer;
    renderer.id = nextComponentId_++;
    renderer.shape = shape;
    renderer.color = defaultMeshColor(shape);
    object.components.emplace_back(std::move(renderer));

    objects_.emplace_back(std::move(object));
    return objects_.back();
}

GameObject& World::createCustomMeshObject(const std::filesystem::path& modelPath, const Vec3 position) {
    GameObject object;
    object.id = nextObjectId_++;
    const auto stem = modelPath.stem().string();
    object.name = stem.empty() ? "Model" : stem;
    object.transform.position = position;
    object.transform.scale = defaultMeshScale(MeshShape::Custom);

    MeshRenderer renderer;
    renderer.id = nextComponentId_++;
    renderer.shape = MeshShape::Custom;
    renderer.color = defaultMeshColor(MeshShape::Custom);
    renderer.modelPath = modelPath;
    object.components.emplace_back(std::move(renderer));

    objects_.emplace_back(std::move(object));
    return objects_.back();
}

Vec3 defaultMeshScale(const MeshShape shape) {
    return shape == MeshShape::Plane ? Vec3{320.0F, 1.0F, 320.0F} : Vec3{32.0F, 32.0F, 32.0F};
}

Color defaultMeshColor(const MeshShape shape) {
    if (shape == MeshShape::Plane) { return Color{0.35F, 0.55F, 0.35F, 1.0F}; }
    if (shape == MeshShape::Custom) { return Color{1.0F, 1.0F, 1.0F, 1.0F}; }
    return Color{0.85F, 0.45F, 0.25F, 1.0F};
}

Movement& World::addMovement(GameObject& object) {
    if (auto* existing = object.movement()) { return *existing; }
    Movement movement;
    movement.id = nextComponentId_++;
    object.components.emplace_back(std::move(movement));
    return std::get<Movement>(object.components.back());
}

ScriptedMovement& World::addScriptedMovement(GameObject& object, const std::string& typeName) {
    if (auto* existing = object.scriptedMovement()) {
        existing->typeName = typeName;
        existing->properties = {};
        return *existing;
    }
    ScriptedMovement movement;
    movement.id = nextComponentId_++;
    movement.typeName = typeName;
    object.components.emplace_back(std::move(movement));
    return std::get<ScriptedMovement>(object.components.back());
}

bool World::removeScriptedMovement(GameObject& object) {
    const auto found = std::find_if(object.components.begin(), object.components.end(), [](const Component& component) {
        return std::holds_alternative<ScriptedMovement>(component);
    });
    if (found == object.components.end()) { return false; }
    object.components.erase(found);
    return true;
}

bool World::removeMovement(GameObject& object) {
    const auto found = std::find_if(object.components.begin(), object.components.end(), [](const Component& component) {
        return std::holds_alternative<Movement>(component);
    });
    if (found == object.components.end()) { return false; }
    object.components.erase(found);
    return true;
}

bool World::removeObject(const StableId id) {
    const auto found =
        std::find_if(objects_.begin(), objects_.end(), [id](const GameObject& object) { return object.id == id; });
    if (found == objects_.end()) { return false; }
    objects_.erase(found);
    return true;
}

std::size_t World::playerTile() const {
    if (documentMetadata.is_object()) {
        const auto found = documentMetadata.find("playerTile");
        if (found != documentMetadata.end() && found->is_number_unsigned()) {
            const auto value = found->get<std::size_t>();
            if (value < PaletteTileCount) { return value; }
        }
    }
    return 0;
}

void World::setPlayerTile(const std::size_t tileIndex) {
    if (tileIndex >= PaletteTileCount) { throw std::out_of_range("Player tile index must be in [0, 25]"); }
    if (!documentMetadata.is_object()) { documentMetadata = nlohmann::json::object(); }
    documentMetadata["playerTile"] = tileIndex;
    playerSprite_.reset();
}

const std::optional<Sprite>& World::playerSprite() const noexcept { return playerSprite_; }

void World::setPlayerSprite(Sprite sprite) { playerSprite_ = std::move(sprite); }

void World::replaceObjects(std::vector<GameObject> objects) {
    objects_ = std::move(objects);
    recalculateNextIds();
}

void World::recalculateNextIds() {
    StableId maxObject = 0;
    StableId maxComponent = 0;
    for (const auto& object : objects_) {
        maxObject = std::max(maxObject, object.id);
        for (const auto& component : object.components) {
            std::visit([&maxComponent](const auto& value) { maxComponent = std::max(maxComponent, value.id); },
                       component);
        }
    }
    nextObjectId_ = maxObject + 1;
    nextComponentId_ = maxComponent + 1;
}

StableId World::nextObjectId() const noexcept { return nextObjectId_; }

StableId World::nextComponentId() const noexcept { return nextComponentId_; }

std::array<Vec2, 4> spriteCoordinatesForTile(const std::size_t tileIndex, const int sheetWidth, const int sheetHeight,
                                             const int tileWidth, const int tileHeight) {
    if (sheetWidth <= 0 || sheetHeight <= 0 || tileWidth <= 0 || tileHeight <= 0) {
        throw std::invalid_argument("Sprite sheet and tile dimensions must be positive");
    }
    const auto columns = static_cast<std::size_t>(sheetWidth / tileWidth);
    const auto rows = static_cast<std::size_t>(sheetHeight / tileHeight);
    if (columns == 0 || rows == 0 || tileIndex >= columns * rows) {
        throw std::out_of_range("Sprite tile index exceeds sprite sheet dimensions");
    }

    const auto column = tileIndex % columns;
    const auto rowFromTop = tileIndex / columns;
    const float left = static_cast<float>(column * tileWidth) / static_cast<float>(sheetWidth);
    const float right = static_cast<float>((column + 1) * tileWidth) / static_cast<float>(sheetWidth);
    const float top = 1.0F - static_cast<float>(rowFromTop * tileHeight) / static_cast<float>(sheetHeight);
    const float bottom = 1.0F - static_cast<float>((rowFromTop + 1) * tileHeight) / static_cast<float>(sheetHeight);
    return {{{right, top}, {right, bottom}, {left, bottom}, {left, top}}};
}

Vec2 movementOffset(const Movement& movement, const double seconds) {
    if (movement.distance <= 0.0F || movement.speed <= 0.0F || seconds <= 0.0) { return {}; }
    const double distance = movement.distance;
    const double period = 2.0 * distance;
    const double travelled = std::fmod(seconds * movement.speed, period);
    const auto offset = static_cast<float>(travelled <= distance ? travelled : period - travelled);
    return movement.pattern == MovementPattern::Horizontal ? Vec2{offset, 0.0F} : Vec2{0.0F, offset};
}

} // namespace mario::core
