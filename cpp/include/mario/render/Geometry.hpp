#pragma once

#include <vector>

#include "mario/render/IRenderer.hpp"

namespace mario::render {

// Vertex layouts shared by every renderer backend. Positions are in world
// space; the backend only applies the camera's view-projection matrix.
struct SpriteVertex {
    float position[3];
    // Texture space: (0, 0) is the top-left of the image.
    float texCoord[2];
    float color[4];
};

struct ColorVertex {
    float position[3];
    float color[4];
};

// Brightness in (0, 1] of a surface facing `worldNormal` under the fixed
// scene light.
[[nodiscard]] float faceLight(core::Vec3 worldNormal);

// Appends two triangles (6 vertices).
void appendSprite(const SpriteDraw& sprite, std::vector<SpriteVertex>& vertices);
// Appends flat-shaded triangles: 36 vertices for a cube, 6 for a plane.
// Lighting is baked into the vertex colors.
void appendMesh(const MeshDraw& mesh, std::vector<ColorVertex>& vertices);
// Appends one line segment (2 vertices).
void appendLine(const LineDraw& line, std::vector<ColorVertex>& vertices);

} // namespace mario::render
