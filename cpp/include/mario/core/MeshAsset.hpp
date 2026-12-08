#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

#include "mario/core/World.hpp"

namespace mario::core {

struct MeshTriangle {
    Vec3 vertices[3]{};
    Vec3 normals[3]{};
    Color color{1.0F, 1.0F, 1.0F, 1.0F};
};

// Unit-normalized triangle mesh (centered at origin, largest extent scaled to
// 1.0) so it behaves like built-in Cube/Plane primitives under Transform.scale.
struct MeshAsset {
    std::vector<MeshTriangle> triangles;
};

// Parses Wavefront .obj text (exported from Blender or other 3D tools).
// Supports v, vn, f (triangles, quads, n-gons, negative indices, optional
// texcoord/normal indices). Throws std::runtime_error on invalid or empty OBJ.
[[nodiscard]] MeshAsset parseObjString(std::string_view text, std::string_view sourceName = "obj");
[[nodiscard]] MeshAsset loadObjFile(const std::filesystem::path& path);

// Loads and caches .obj meshes by resolved path so rendering does not re-parse
// files every frame. Failed loads are cached as nullptr until cleared.
class MeshAssetCache {
public:
    [[nodiscard]] const MeshAsset* get(const std::filesystem::path& path) const;
    void clear() const;

private:
    mutable std::map<std::filesystem::path, std::shared_ptr<MeshAsset>> entries_;
};

} // namespace mario::core
