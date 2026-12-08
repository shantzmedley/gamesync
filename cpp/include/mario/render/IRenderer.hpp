#pragma once

#include <array>
#include <filesystem>

#include "mario/core/Math3D.hpp"
#include "mario/core/MeshAsset.hpp"
#include "mario/core/World.hpp"

namespace mario::render {

struct SceneCamera {
    core::Mat4 viewProjection{};
    core::Color clearColor{0.12F, 0.14F, 0.165F, 1.0F};
};

// A textured quad from the sprite sheet. `position` is the bottom-left corner.
// Texture coordinates are ordered (right, top), (right, bottom),
// (left, bottom), (left, top) with V pointing up. Sprites are drawn in
// submission order and do not write depth.
struct SpriteDraw {
    core::Vec3 position{};
    core::Vec2 size{32.0F, 32.0F};
    std::array<core::Vec2, 4> textureCoordinates{};
    core::Color tint{};
    std::filesystem::path texturePath;
};

// A unit primitive (cube: centered, side 1; plane: centered on XZ, side 1;
// or a custom unit-normalized .obj MeshAsset) placed by `model`. Meshes are
// depth-tested against each other.
struct MeshDraw {
    core::MeshShape shape = core::MeshShape::Cube;
    core::Mat4 model{};
    core::Color color{};
    const core::MeshAsset* customMesh = nullptr;
};

// Depth-tested against meshes; drawn in submission order otherwise.
struct LineDraw {
    core::Vec3 from{};
    core::Vec3 to{};
    core::Color color{};
};

// Everything the editor draws into the scene view goes through this
// interface, so scene rendering can be tested with a recording fake and the
// GPU backend can be replaced.
class IRenderer {
public:
    virtual ~IRenderer() = default;

    virtual void beginScene(const SceneCamera& camera) = 0;
    virtual void drawSprite(const SpriteDraw& sprite) = 0;
    virtual void drawMesh(const MeshDraw& mesh) = 0;
    virtual void drawLine(const LineDraw& line) = 0;
    virtual void endScene() = 0;
};

} // namespace mario::render
