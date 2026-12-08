#include "mario/render/Geometry.hpp"

#include <algorithm>
#include <array>

namespace mario::render {
namespace {

using core::Vec3;

constexpr float AmbientLight = 0.4F;

ColorVertex colorVertex(const Vec3 position, const core::Color color, const float light) {
    return {{position.x, position.y, position.z}, {color.r * light, color.g * light, color.b * light, color.a}};
}

Vec3 axis(const int index) {
    return index == 0 ? Vec3{1.0F, 0.0F, 0.0F} : index == 1 ? Vec3{0.0F, 1.0F, 0.0F} : Vec3{0.0F, 0.0F, 1.0F};
}

// One flat-shaded quad centered at `center`, spanned by `u` and `v`.
void appendFace(const MeshDraw& mesh, const Vec3 center, const Vec3 u, const Vec3 v, const Vec3 normal,
                std::vector<ColorVertex>& vertices) {
    const float light = faceLight(core::transformDirection(mesh.model, normal));
    const std::array<Vec3, 4> corners{
        core::transformPoint(mesh.model, center - u - v), core::transformPoint(mesh.model, center + u - v),
        core::transformPoint(mesh.model, center + u + v), core::transformPoint(mesh.model, center - u + v)};
    for (const int index : {0, 1, 2, 0, 2, 3}) {
        vertices.push_back(colorVertex(corners[static_cast<std::size_t>(index)], mesh.color, light));
    }
}

} // namespace

float faceLight(const Vec3 worldNormal) {
    static const Vec3 towardLight = core::normalize(Vec3{0.35F, 0.85F, 0.4F});
    const float facing = std::max(core::dot(core::normalize(worldNormal), towardLight), 0.0F);
    return AmbientLight + (1.0F - AmbientLight) * facing;
}

void appendSprite(const SpriteDraw& sprite, std::vector<SpriteVertex>& vertices) {
    const float left = sprite.position.x;
    const float bottom = sprite.position.y;
    const float right = left + sprite.size.x;
    const float top = bottom + sprite.size.y;
    // Same corner order as the texture coordinates.
    const std::array<core::Vec2, 4> corners{{{right, top}, {right, bottom}, {left, bottom}, {left, top}}};
    for (const int index : {0, 1, 2, 0, 2, 3}) {
        const auto corner = corners[static_cast<std::size_t>(index)];
        const auto coordinate = sprite.textureCoordinates[static_cast<std::size_t>(index)];
        vertices.push_back({{corner.x, corner.y, sprite.position.z},
                            {coordinate.x, 1.0F - coordinate.y},
                            {sprite.tint.r, sprite.tint.g, sprite.tint.b, sprite.tint.a}});
    }
}

void appendMesh(const MeshDraw& mesh, std::vector<ColorVertex>& vertices) {
    if (mesh.shape == core::MeshShape::Custom && mesh.customMesh != nullptr && !mesh.customMesh->triangles.empty()) {
        for (const auto& triangle : mesh.customMesh->triangles) {
            const core::Color tinted{mesh.color.r * triangle.color.r, mesh.color.g * triangle.color.g,
                                     mesh.color.b * triangle.color.b, mesh.color.a * triangle.color.a};
            for (int c = 0; c < 3; ++c) {
                const Vec3 worldPosition = core::transformPoint(mesh.model, triangle.vertices[c]);
                const float light = faceLight(core::transformDirection(mesh.model, triangle.normals[c]));
                vertices.push_back(colorVertex(worldPosition, tinted, light));
            }
        }
        return;
    }
    if (mesh.shape == core::MeshShape::Plane) {
        appendFace(mesh, {}, axis(0) * 0.5F, axis(2) * 0.5F, axis(1), vertices);
        return;
    }
    for (int index = 0; index < 3; ++index) {
        const Vec3 u = axis((index + 1) % 3) * 0.5F;
        const Vec3 v = axis((index + 2) % 3) * 0.5F;
        for (const float sign : {1.0F, -1.0F}) {
            const Vec3 normal = axis(index) * sign;
            appendFace(mesh, normal * 0.5F, u, v, normal, vertices);
        }
    }
}

void appendLine(const LineDraw& line, std::vector<ColorVertex>& vertices) {
    vertices.push_back(colorVertex(line.from, line.color, 1.0F));
    vertices.push_back(colorVertex(line.to, line.color, 1.0F));
}

} // namespace mario::render
