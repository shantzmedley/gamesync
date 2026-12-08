#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace mario::core {

using StableId = std::uint64_t;

struct Vec2 {
    float x = 0.0F;
    float y = 0.0F;
};

struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;

    constexpr Vec3() = default;
    constexpr Vec3(const float xValue, const float yValue, const float zValue) : x(xValue), y(yValue), z(zValue) {}
    constexpr Vec3(const Vec2 value, const float zValue = 0.0F) : x(value.x), y(value.y), z(zValue) {}

    [[nodiscard]] constexpr Vec2 xy() const { return {x, y}; }
};

[[nodiscard]] constexpr Vec3 operator+(const Vec3 a, const Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
[[nodiscard]] constexpr Vec3 operator-(const Vec3 a, const Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
[[nodiscard]] constexpr Vec3 operator*(const Vec3 a, const float scale) {
    return {a.x * scale, a.y * scale, a.z * scale};
}

struct Color {
    float r = 1.0F;
    float g = 1.0F;
    float b = 1.0F;
    float a = 1.0F;
};

// 2D scenes use x/y only: position is the sprite's bottom-left corner.
// 3D scenes use all three axes: position is the mesh center, rotation is
// Euler angles in degrees.
struct Transform {
    Vec3 position{};
    Vec3 rotation{};
    Vec3 scale{32.0F, 32.0F, 32.0F};
};

struct TextureReference {
    std::string assetId = "spritesheet";
    std::filesystem::path resolvedPath;
    int pixelWidth = 224;
    int pixelHeight = 32;
};

struct SpriteAnimation {
    int frameWidth = 0;
    int frameHeight = 0;
    int frameCount = 1;
    float framesPerSecond = 0.0F;
    bool loop = true;
};

struct Sprite {
    float width = 16.0F;
    float height = 16.0F;
    TextureReference texture{};
    std::array<Vec2, 4> textureCoordinates{{{1.0F, 1.0F}, {1.0F, 0.0F}, {0.0F, 0.0F}, {0.0F, 1.0F}}};
    std::optional<SpriteAnimation> animation;
};

struct SpriteRenderer {
    StableId id = 0;
    Sprite sprite{};
    Color tint{};
    nlohmann::json preservedComponent = nlohmann::json::object();
};

struct UnknownComponent {
    StableId id = 0;
    std::string type;
    nlohmann::json payload = nlohmann::json::object();
};

enum class MovementPattern { Horizontal, Vertical };

struct Movement {
    StableId id = 0;
    MovementPattern pattern = MovementPattern::Horizontal;
    float distance = 96.0F;
    float speed = 64.0F;
    nlohmann::json preservedComponent = nlohmann::json::object();
};

// A scripted movement behavior from cpp/src/gamescripts, attached to a
// sprite: `typeName` selects the behavior (see gamescripts::ScriptRegistry)
// and `properties` holds its named float values. Offsets the sprite from its
// authored position while Play runs.
struct ScriptedMovement {
    StableId id = 0;
    std::string typeName;
    std::map<std::string, float> properties;
    nlohmann::json preservedComponent = nlohmann::json::object();
};

enum class MeshShape { Cube, Plane, Custom };

struct MeshRenderer {
    StableId id = 0;
    MeshShape shape = MeshShape::Cube;
    Color color{};
    std::filesystem::path modelPath;
    nlohmann::json preservedComponent = nlohmann::json::object();
};

using Component = std::variant<SpriteRenderer, Movement, ScriptedMovement, MeshRenderer, UnknownComponent>;

struct GameObject {
    StableId id = 0;
    std::string name;
    Transform transform{};
    int zIndex = 0;
    std::vector<Component> components;
    nlohmann::json preservedObject = nlohmann::json::object();

    [[nodiscard]] SpriteRenderer* spriteRenderer();
    [[nodiscard]] const SpriteRenderer* spriteRenderer() const;
    [[nodiscard]] Movement* movement();
    [[nodiscard]] const Movement* movement() const;
    [[nodiscard]] ScriptedMovement* scriptedMovement();
    [[nodiscard]] const ScriptedMovement* scriptedMovement() const;
    [[nodiscard]] MeshRenderer* meshRenderer();
    [[nodiscard]] const MeshRenderer* meshRenderer() const;
};

class World {
public:
    [[nodiscard]] const std::vector<GameObject>& objects() const noexcept;
    [[nodiscard]] std::vector<GameObject>& objects() noexcept;
    [[nodiscard]] GameObject* find(StableId id);
    [[nodiscard]] const GameObject* find(StableId id) const;

    GameObject& createSpriteObject(std::size_t tileIndex, Vec2 position, const std::filesystem::path& spriteSheetPath);
    GameObject& createSpriteObject(Sprite sprite, Vec2 position, std::string name);
    GameObject& createMeshObject(MeshShape shape, Vec3 position);
    GameObject& createCustomMeshObject(const std::filesystem::path& modelPath, Vec3 position);

    Movement& addMovement(GameObject& object);
    bool removeMovement(GameObject& object);
    // Attaches `typeName` (a registered gamescript) with its default
    // properties, replacing any scripted movement already on the object.
    ScriptedMovement& addScriptedMovement(GameObject& object, const std::string& typeName);
    bool removeScriptedMovement(GameObject& object);
    bool removeObject(StableId id);

    [[nodiscard]] std::size_t playerTile() const;
    void setPlayerTile(std::size_t tileIndex);
    [[nodiscard]] const std::optional<Sprite>& playerSprite() const noexcept;
    void setPlayerSprite(Sprite sprite);

    void replaceObjects(std::vector<GameObject> objects);
    void recalculateNextIds();

    [[nodiscard]] StableId nextObjectId() const noexcept;
    [[nodiscard]] StableId nextComponentId() const noexcept;

    nlohmann::json documentMetadata = nlohmann::json::object();

private:
    std::vector<GameObject> objects_;
    std::optional<Sprite> playerSprite_;
    StableId nextObjectId_ = 1;
    StableId nextComponentId_ = 1;
};

inline constexpr std::size_t PaletteTileCount = 26;

[[nodiscard]] Vec3 defaultMeshScale(MeshShape shape);
[[nodiscard]] Color defaultMeshColor(MeshShape shape);

// Ping-pong offset from an object's authored position after `seconds` of play.
[[nodiscard]] Vec2 movementOffset(const Movement& movement, double seconds);

[[nodiscard]] std::array<Vec2, 4> spriteCoordinatesForTile(std::size_t tileIndex, int sheetWidth = 224,
                                                           int sheetHeight = 32, int tileWidth = 16,
                                                           int tileHeight = 16);

} // namespace mario::core
