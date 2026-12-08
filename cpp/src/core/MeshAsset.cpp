#include "mario/core/MeshAsset.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

#include "mario/core/Math3D.hpp"

namespace mario::core {
namespace {

struct FaceVertex {
    int positionIndex = 0;
    int normalIndex = 0;
};

int resolveObjIndex(const int rawIndex, const std::size_t count) {
    if (rawIndex > 0) {
        const auto zeroBased = static_cast<std::size_t>(rawIndex - 1);
        return zeroBased < count ? static_cast<int>(zeroBased) : -1;
    }
    if (rawIndex < 0) {
        const auto offset = static_cast<std::size_t>(-rawIndex);
        return offset <= count ? static_cast<int>(count - offset) : -1;
    }
    return -1;
}

bool parseInt(const std::string_view token, int& out) {
    if (token.empty()) { return false; }
    const char* begin = token.data();
    const char* end = begin + token.size();
    const auto result = std::from_chars(begin, end, out);
    return result.ec == std::errc{} && result.ptr == end;
}

FaceVertex parseFaceVertex(const std::string_view token) {
    FaceVertex fv{};
    const auto firstSlash = token.find('/');
    if (firstSlash == std::string_view::npos) {
        parseInt(token, fv.positionIndex);
        return fv;
    }
    parseInt(token.substr(0, firstSlash), fv.positionIndex);
    const auto secondSlash = token.find('/', firstSlash + 1);
    if (secondSlash != std::string_view::npos) {
        parseInt(token.substr(secondSlash + 1), fv.normalIndex);
    }
    return fv;
}

std::map<std::string, Color> loadMtlColors(const std::filesystem::path& mtlPath) {
    std::map<std::string, Color> materials;
    std::ifstream input(mtlPath, std::ios::binary);
    if (!input) { return materials; }

    std::string currentName;
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') { line.pop_back(); }
        const auto comment = line.find('#');
        if (comment != std::string::npos) { line.erase(comment); }
        std::istringstream stream{line};
        std::string keyword;
        if (!(stream >> keyword)) { continue; }
        if (keyword == "newmtl") {
            std::getline(stream >> std::ws, currentName);
        } else if (keyword == "Kd" && !currentName.empty()) {
            float r = 1.0F;
            float g = 1.0F;
            float b = 1.0F;
            if (stream >> r >> g >> b) { materials[currentName] = Color{r, g, b, 1.0F}; }
        }
    }
    return materials;
}

MeshAsset parseObjInternal(const std::string_view text, const std::string_view sourceName,
                           const std::filesystem::path& baseDirectory) {
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::map<std::string, Color> materials;
    Color currentColor{1.0F, 1.0F, 1.0F, 1.0F};
    struct RawTriangle {
        FaceVertex corners[3];
        Color color{1.0F, 1.0F, 1.0F, 1.0F};
    };
    std::vector<RawTriangle> rawTriangles;

    std::size_t cursor = 0;
    while (cursor < text.size()) {
        const auto lineEnd = text.find('\n', cursor);
        std::string_view line =
            lineEnd == std::string_view::npos ? text.substr(cursor) : text.substr(cursor, lineEnd - cursor);
        cursor = lineEnd == std::string_view::npos ? text.size() : lineEnd + 1;

        if (!line.empty() && line.back() == '\r') { line.remove_suffix(1); }
        const auto comment = line.find('#');
        if (comment != std::string_view::npos) { line = line.substr(0, comment); }

        std::istringstream stream{std::string{line}};
        std::string keyword;
        if (!(stream >> keyword)) { continue; }

        if (keyword == "mtllib" && !baseDirectory.empty()) {
            std::string mtlFile;
            std::getline(stream >> std::ws, mtlFile);
            if (!mtlFile.empty()) {
                auto loaded = loadMtlColors(baseDirectory / mtlFile);
                materials.merge(loaded);
            }
        } else if (keyword == "usemtl") {
            std::string materialName;
            std::getline(stream >> std::ws, materialName);
            const auto found = materials.find(materialName);
            currentColor = found != materials.end() ? found->second : Color{1.0F, 1.0F, 1.0F, 1.0F};
        } else if (keyword == "v") {
            Vec3 v{};
            if (stream >> v.x >> v.y >> v.z && std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) {
                positions.push_back(v);
            }
        } else if (keyword == "vn") {
            Vec3 n{};
            if (stream >> n.x >> n.y >> n.z && std::isfinite(n.x) && std::isfinite(n.y) && std::isfinite(n.z)) {
                normals.push_back(normalize(n));
            }
        } else if (keyword == "f") {
            std::vector<FaceVertex> polygon;
            std::string token;
            while (stream >> token) { polygon.push_back(parseFaceVertex(token)); }
            if (polygon.size() < 3) { continue; }
            for (std::size_t i = 1; i + 1 < polygon.size(); ++i) {
                rawTriangles.push_back({{polygon[0], polygon[i], polygon[i + 1]}, currentColor});
            }
        }
    }

    if (positions.empty() || rawTriangles.empty()) {
        throw std::runtime_error("OBJ '" + std::string(sourceName) + "' contains no renderable triangles");
    }

    // Compute bounds over referenced vertices so we normalize cleanly to a
    // unit box centered at origin (largest dimension = 1.0).
    Vec3 minBound{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                  std::numeric_limits<float>::max()};
    Vec3 maxBound{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                  std::numeric_limits<float>::lowest()};

    MeshAsset asset;
    asset.triangles.reserve(rawTriangles.size());
    for (const auto& raw : rawTriangles) {
        int posIdx[3];
        bool valid = true;
        for (int c = 0; c < 3; ++c) {
            posIdx[c] = resolveObjIndex(raw.corners[c].positionIndex, positions.size());
            if (posIdx[c] < 0) {
                valid = false;
                break;
            }
        }
        if (!valid) { continue; }

        MeshTriangle tri;
        tri.color = raw.color;
        for (int c = 0; c < 3; ++c) {
            const Vec3 p = positions[static_cast<std::size_t>(posIdx[c])];
            tri.vertices[c] = p;
            minBound.x = std::min(minBound.x, p.x);
            minBound.y = std::min(minBound.y, p.y);
            minBound.z = std::min(minBound.z, p.z);
            maxBound.x = std::max(maxBound.x, p.x);
            maxBound.y = std::max(maxBound.y, p.y);
            maxBound.z = std::max(maxBound.z, p.z);
        }

        const Vec3 faceNormal = normalize(cross(tri.vertices[1] - tri.vertices[0], tri.vertices[2] - tri.vertices[0]));
        for (int c = 0; c < 3; ++c) {
            const int normIdx = resolveObjIndex(raw.corners[c].normalIndex, normals.size());
            tri.normals[c] = normIdx >= 0 ? normals[static_cast<std::size_t>(normIdx)] : faceNormal;
        }
        asset.triangles.push_back(tri);
    }

    if (asset.triangles.empty()) {
        throw std::runtime_error("OBJ '" + std::string(sourceName) + "' has no valid face indices");
    }

    const Vec3 center{(minBound.x + maxBound.x) * 0.5F, (minBound.y + maxBound.y) * 0.5F,
                      (minBound.z + maxBound.z) * 0.5F};
    const float extent = std::max({maxBound.x - minBound.x, maxBound.y - minBound.y, maxBound.z - minBound.z, 1e-6F});
    const float invExtent = 1.0F / extent;
    for (auto& tri : asset.triangles) {
        for (auto& v : tri.vertices) { v = (v - center) * invExtent; }
    }
    return asset;
}

} // namespace

MeshAsset parseObjString(const std::string_view text, const std::string_view sourceName) {
    return parseObjInternal(text, sourceName, {});
}

MeshAsset loadObjFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) { throw std::runtime_error("Unable to open OBJ file: " + path.string()); }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return parseObjInternal(buffer.str(), path.filename().string(), path.parent_path());
}

const MeshAsset* MeshAssetCache::get(const std::filesystem::path& path) const {
    if (path.empty()) { return nullptr; }
    const auto found = entries_.find(path);
    if (found != entries_.end()) { return found->second.get(); }
    try {
        auto loaded = std::make_shared<MeshAsset>(loadObjFile(path));
        const auto* ptr = loaded.get();
        entries_.emplace(path, std::move(loaded));
        return ptr;
    } catch (...) {
        entries_.emplace(path, nullptr);
        return nullptr;
    }
}

void MeshAssetCache::clear() const { entries_.clear(); }

} // namespace mario::core
