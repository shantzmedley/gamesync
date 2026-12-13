#include "mario/core/LevelIO.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>

#include "mario/gamescripts/Script.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <process.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace mario::core {
namespace {

using Json = nlohmann::json;

constexpr std::string_view SpriteRendererType = "gamesync.components.SpriteRenderer";
constexpr std::string_view LegacySpriteRendererType = "tsea.components.SpriteRenderer";
constexpr std::string_view MovementType = "mario.components.Movement";
constexpr std::string_view MeshRendererType = "mario.components.MeshRenderer";
std::atomic<std::uint64_t> TemporaryFileCounter{0};

std::string portableFilename(const std::string& path) {
    const auto separator = path.find_last_of("/\\");
    return separator == std::string::npos ? path : path.substr(separator + 1);
}

[[noreturn]] void fail(const std::string_view source, const std::string& location, const std::string& message) {
    throw LevelFormatError(std::string(source) + ": " + location + ": " + message);
}

const Json& required(const Json& object, const char* key, const std::string_view source, const std::string& location) {
    if (!object.is_object()) { fail(source, location, "expected an object"); }
    const auto found = object.find(key);
    if (found == object.end() || found->is_null()) { fail(source, location + "." + key, "missing required field"); }
    return *found;
}

template <typename T>
T valueAs(const Json& value, const std::string_view source, const std::string& location, const char* expected) {
    try {
        return value.get<T>();
    } catch (const Json::exception&) { fail(source, location, std::string("expected ") + expected); }
}

float finiteFloat(const Json& value, const std::string_view source, const std::string& location) {
    const auto number = valueAs<float>(value, source, location, "a number");
    if (!std::isfinite(number)) { fail(source, location, "number must be finite"); }
    return number;
}

StableId stableId(const Json& value, const std::string_view source, const std::string& location) {
    if (!value.is_number_unsigned() && !value.is_number_integer()) {
        fail(source, location, "expected a non-negative integer ID");
    }
    const auto signedValue = valueAs<std::int64_t>(value, source, location, "a non-negative integer ID");
    if (signedValue < 0) { fail(source, location, "ID must be non-negative"); }
    return static_cast<StableId>(signedValue);
}

Vec2 readVec2(const Json& value, const std::string_view source, const std::string& location) {
    return {finiteFloat(required(value, "x", source, location), source, location + ".x"),
            finiteFloat(required(value, "y", source, location), source, location + ".y")};
}

Color readColor(const Json& value, const std::string_view source, const std::string& location) {
    return {finiteFloat(required(value, "x", source, location), source, location + ".x"),
            finiteFloat(required(value, "y", source, location), source, location + ".y"),
            finiteFloat(required(value, "z", source, location), source, location + ".z"),
            finiteFloat(required(value, "w", source, location), source, location + ".w")};
}

Json vec2Json(const Vec2 value) { return Json{{"x", value.x}, {"y", value.y}}; }

// `z` is optional so 2D documents written before 3D support still load.
Vec3 readVec3(const Json& value, const std::string_view source, const std::string& location, const float defaultZ) {
    Vec3 result;
    result.x = finiteFloat(required(value, "x", source, location), source, location + ".x");
    result.y = finiteFloat(required(value, "y", source, location), source, location + ".y");
    const auto z = value.find("z");
    result.z = z != value.end() && !z->is_null() ? finiteFloat(*z, source, location + ".z") : defaultZ;
    return result;
}

Json vec3Json(const Vec3 value) { return Json{{"x", value.x}, {"y", value.y}, {"z", value.z}}; }

Json colorJson(const Color value) { return Json{{"x", value.r}, {"y", value.g}, {"z", value.b}, {"w", value.a}}; }

Sprite readSprite(const Json& spriteJson, const ProjectPaths& paths, const std::string_view source,
                  const std::string& location) {
    const auto& textureJson = required(spriteJson, "texture", source, location);
    const auto& coordinates = required(spriteJson, "textureCoords", source, location);
    if (!coordinates.is_array() || coordinates.size() != 4) {
        fail(source, location + ".textureCoords", "expected exactly 4 coordinates");
    }

    Sprite sprite;
    sprite.width = finiteFloat(required(spriteJson, "width", source, location), source, location + ".width");
    sprite.height = finiteFloat(required(spriteJson, "height", source, location), source, location + ".height");
    const auto textureLocation = location + ".texture";
    sprite.texture.pixelWidth = valueAs<int>(required(textureJson, "width", source, textureLocation), source,
                                             textureLocation + ".width", "an integer");
    sprite.texture.pixelHeight = valueAs<int>(required(textureJson, "height", source, textureLocation), source,
                                              textureLocation + ".height", "an integer");
    if (sprite.texture.pixelWidth <= 0 || sprite.texture.pixelHeight <= 0) {
        fail(source, textureLocation, "dimensions must be positive");
    }

    const auto assetId = textureJson.value("assetId", std::string{});
    const auto serializedPath =
        valueAs<std::string>(required(textureJson, "filepath", source, textureLocation), source,
                             textureLocation + ".filepath", "a string");
    sprite.texture.assetId =
        assetId.empty() && portableFilename(serializedPath) == "spritesheet.png" ? "spritesheet" : assetId;
    sprite.texture.resolvedPath = paths.resolveTexture(sprite.texture.assetId, serializedPath);

    for (std::size_t index = 0; index < coordinates.size(); ++index) {
        sprite.textureCoordinates[index] =
            readVec2(coordinates[index], source, location + ".textureCoords[" + std::to_string(index) + "]");
    }
    if (const auto animation = spriteJson.find("animation"); animation != spriteJson.end()) {
        const auto animationLocation = location + ".animation";
        const auto& animationJson = *animation;
        SpriteAnimation settings;
        settings.frameWidth = valueAs<int>(required(animationJson, "frameWidth", source, animationLocation), source,
                                           animationLocation + ".frameWidth", "an integer");
        settings.frameHeight = valueAs<int>(required(animationJson, "frameHeight", source, animationLocation), source,
                                            animationLocation + ".frameHeight", "an integer");
        settings.frameCount = valueAs<int>(required(animationJson, "frameCount", source, animationLocation), source,
                                           animationLocation + ".frameCount", "an integer");
        settings.framesPerSecond = finiteFloat(required(animationJson, "framesPerSecond", source, animationLocation),
                                               source, animationLocation + ".framesPerSecond");
        settings.loop = valueAs<bool>(required(animationJson, "loop", source, animationLocation), source,
                                      animationLocation + ".loop", "a boolean");
        if (settings.frameWidth <= 0 || settings.frameHeight <= 0 || settings.frameCount <= 0 ||
            settings.framesPerSecond <= 0.0F) {
            fail(source, animationLocation, "frame dimensions, frame count, and frame rate must be positive");
        }
        if (sprite.texture.pixelWidth % settings.frameWidth != 0 ||
            sprite.texture.pixelHeight % settings.frameHeight != 0) {
            fail(source, animationLocation, "frame dimensions must evenly divide the texture dimensions");
        }
        const auto columns = sprite.texture.pixelWidth / settings.frameWidth;
        const auto rows = sprite.texture.pixelHeight / settings.frameHeight;
        const auto frameCapacity = static_cast<std::int64_t>(columns) * rows;
        if (settings.frameCount > frameCapacity) {
            fail(source, animationLocation, "frame count exceeds the number of frames in the texture");
        }
        sprite.animation = settings;
    }
    return sprite;
}

SpriteRenderer readSpriteRenderer(const Json& component, const ProjectPaths& paths, const std::string_view source,
                                  const std::string& location) {
    const auto& properties = required(component, "properties", source, location);
    const auto propertiesLocation = location + ".properties";
    SpriteRenderer renderer;
    renderer.id = stableId(required(properties, "UniqueId", source, propertiesLocation), source,
                           propertiesLocation + ".UniqueId");
    renderer.sprite = readSprite(required(properties, "sprite", source, propertiesLocation), paths, source,
                                 propertiesLocation + ".sprite");
    renderer.tint = readColor(required(properties, "color", source, propertiesLocation), source,
                              propertiesLocation + ".color");
    renderer.preservedComponent = component;
    return renderer;
}

Movement readMovement(const Json& component, const StableId id, const std::string_view source,
                      const std::string& location) {
    const auto& properties = required(component, "properties", source, location);
    const auto propertiesLocation = location + ".properties";
    Movement movement;
    movement.id = id;
    const auto pattern = valueAs<std::string>(required(properties, "pattern", source, propertiesLocation), source,
                                              propertiesLocation + ".pattern", "a string");
    if (pattern == "horizontal") {
        movement.pattern = MovementPattern::Horizontal;
    } else if (pattern == "vertical") {
        movement.pattern = MovementPattern::Vertical;
    } else {
        fail(source, propertiesLocation + ".pattern", "expected 'horizontal' or 'vertical'");
    }
    movement.distance = finiteFloat(required(properties, "distance", source, propertiesLocation), source,
                                    propertiesLocation + ".distance");
    movement.speed =
        finiteFloat(required(properties, "speed", source, propertiesLocation), source, propertiesLocation + ".speed");
    if (movement.distance < 0.0F || movement.speed < 0.0F) {
        fail(source, propertiesLocation, "distance and speed must be non-negative");
    }
    movement.preservedComponent = component;
    return movement;
}

Json writeMovement(const Movement& movement) {
    Json component = movement.preservedComponent.is_object() ? movement.preservedComponent : Json::object();
    component["type"] = MovementType;
    auto& properties = component["properties"];
    if (!properties.is_object()) { properties = Json::object(); }
    properties["UniqueId"] = movement.id;
    properties["pattern"] = movement.pattern == MovementPattern::Horizontal ? "horizontal" : "vertical";
    properties["distance"] = movement.distance;
    properties["speed"] = movement.speed;
    return component;
}

// Reads any registered gamescript behavior: properties are the descriptor's
// named floats, defaulting when absent. Unregistered types stay unknown
// components (readObject decides).
std::optional<ScriptedMovement> readScriptedMovement(const Json& component, const std::string_view type,
                                                     const StableId id, const std::string_view source,
                                                     const std::string& location) {
    const auto& registry = gamescripts::ScriptRegistry::instance();
    const auto* descriptor = registry.find(std::string{type});
    if (descriptor == nullptr) { return std::nullopt; }
    const auto& properties = required(component, "properties", source, location);
    const auto propertiesLocation = location + ".properties";
    ScriptedMovement movement;
    movement.id = id;
    movement.typeName = descriptor->typeName;
    for (const auto& property : descriptor->properties) {
        const Json* value = nullptr;
        if (properties.is_object()) {
            const auto found = properties.find(property.name);
            if (found != properties.end() && !found->is_null()) { value = &*found; }
        }
        const float parsed = value == nullptr
                                 ? property.default_value
                                 : finiteFloat(*value, source, propertiesLocation + "." + property.name);
        movement.properties[property.name] = parsed;
    }
    movement.preservedComponent = component;
    return movement;
}

Json writeScriptedMovement(const ScriptedMovement& movement) {
    Json component = movement.preservedComponent.is_object() ? movement.preservedComponent : Json::object();
    component["type"] = movement.typeName;
    auto& properties = component["properties"];
    if (!properties.is_object()) { properties = Json::object(); }
    properties["UniqueId"] = movement.id;
    for (const auto& [name, value] : movement.properties) { properties[name] = value; }
    return component;
}

MeshRenderer readMeshRenderer(const Json& component, const StableId id, const ProjectPaths& paths,
                              const std::string_view source, const std::string& location) {
    const auto& properties = required(component, "properties", source, location);
    const auto propertiesLocation = location + ".properties";
    MeshRenderer renderer;
    renderer.id = id;
    const auto shape = valueAs<std::string>(required(properties, "shape", source, propertiesLocation), source,
                                            propertiesLocation + ".shape", "a string");
    if (shape == "cube") {
        renderer.shape = MeshShape::Cube;
    } else if (shape == "plane") {
        renderer.shape = MeshShape::Plane;
    } else if (shape == "custom") {
        renderer.shape = MeshShape::Custom;
        const auto model = valueAs<std::string>(required(properties, "model", source, propertiesLocation), source,
                                                propertiesLocation + ".model", "a string");
        renderer.modelPath = paths.resolveModel(model);
    } else {
        fail(source, propertiesLocation + ".shape", "expected 'cube', 'plane', or 'custom'");
    }
    renderer.color =
        readColor(required(properties, "color", source, propertiesLocation), source, propertiesLocation + ".color");
    renderer.preservedComponent = component;
    return renderer;
}

Json writeMeshRenderer(const MeshRenderer& renderer, const ProjectPaths& paths) {
    Json component = renderer.preservedComponent.is_object() ? renderer.preservedComponent : Json::object();
    component["type"] = MeshRendererType;
    auto& properties = component["properties"];
    if (!properties.is_object()) { properties = Json::object(); }
    properties["UniqueId"] = renderer.id;
    properties["shape"] = renderer.shape == MeshShape::Cube ? "cube"
                        : renderer.shape == MeshShape::Plane ? "plane"
                                                             : "custom";
    if (renderer.shape == MeshShape::Custom) {
        properties["model"] = paths.portableModelPath(renderer.modelPath);
    } else {
        properties.erase("model");
    }
    properties["color"] = colorJson(renderer.color);
    return component;
}

GameObject readObject(const Json& objectJson, const ProjectPaths& paths, const std::string_view source,
                      const std::string& locationPrefix, const std::size_t objectIndex, std::set<StableId>& objectIds,
                      std::set<StableId>& componentIds) {
    const auto location = locationPrefix + "objects[" + std::to_string(objectIndex) + "]";
    if (!objectJson.is_object()) { fail(source, location, "expected an object"); }

    GameObject object;
    object.id = stableId(required(objectJson, "UniqueId", source, location), source, location + ".UniqueId");
    if (!objectIds.emplace(object.id).second) {
        fail(source, location + ".UniqueId", "duplicate object ID " + std::to_string(object.id));
    }
    object.name =
        valueAs<std::string>(required(objectJson, "name", source, location), source, location + ".name", "a string");
    object.zIndex =
        valueAs<int>(required(objectJson, "zIndex", source, location), source, location + ".zIndex", "an integer");

    const auto& transform = required(objectJson, "transform", source, location);
    object.transform.position = readVec3(required(transform, "position", source, location + ".transform"), source,
                                         location + ".transform.position", 0.0F);
    object.transform.scale = readVec3(required(transform, "scale", source, location + ".transform"), source,
                                      location + ".transform.scale", 1.0F);
    if (const auto rotation = transform.find("rotation"); rotation != transform.end() && !rotation->is_null()) {
        object.transform.rotation = readVec3(*rotation, source, location + ".transform.rotation", 0.0F);
    }

    const auto& components = required(objectJson, "components", source, location);
    if (!components.is_array()) { fail(source, location + ".components", "expected an array"); }
    for (std::size_t index = 0; index < components.size(); ++index) {
        const auto componentLocation = location + ".components[" + std::to_string(index) + "]";
        const auto& component = components[index];
        const auto type = valueAs<std::string>(required(component, "type", source, componentLocation), source,
                                               componentLocation + ".type", "a string");
        const auto& properties = required(component, "properties", source, componentLocation);
        const auto id = stableId(required(properties, "UniqueId", source, componentLocation + ".properties"), source,
                                 componentLocation + ".properties.UniqueId");
        if (!componentIds.emplace(id).second) {
            fail(source, componentLocation + ".properties.UniqueId", "duplicate component ID " + std::to_string(id));
        }

        if (type == SpriteRendererType || type == LegacySpriteRendererType) {
            object.components.emplace_back(readSpriteRenderer(component, paths, source, componentLocation));
        } else if (type == MovementType) {
            object.components.emplace_back(readMovement(component, id, source, componentLocation));
        } else if (type == MeshRendererType) {
            object.components.emplace_back(readMeshRenderer(component, id, paths, source, componentLocation));
        } else if (const auto scripted = readScriptedMovement(component, type, id, source, componentLocation)) {
            object.components.emplace_back(std::move(*scripted));
        } else {
            object.components.emplace_back(UnknownComponent{id, type, component});
        }
    }

    object.preservedObject = objectJson;
    return object;
}

void writeSprite(Json& output, const Sprite& sprite, const ProjectPaths& paths) {
    if (!output.is_object()) { output = Json::object(); }
    output["width"] = sprite.width;
    output["height"] = sprite.height;

    auto& texture = output["texture"];
    if (!texture.is_object()) { texture = Json::object(); }
    texture["assetId"] = sprite.texture.assetId;
    texture["filepath"] = paths.portableTexturePath(sprite.texture.resolvedPath);
    texture["width"] = sprite.texture.pixelWidth;
    texture["height"] = sprite.texture.pixelHeight;

    output["textureCoords"] = Json::array();
    for (const auto coordinate : sprite.textureCoordinates) {
        output["textureCoords"].push_back(vec2Json(coordinate));
    }
    if (sprite.animation) {
        output["animation"] = Json{{"frameWidth", sprite.animation->frameWidth},
                                    {"frameHeight", sprite.animation->frameHeight},
                                    {"frameCount", sprite.animation->frameCount},
                                    {"framesPerSecond", sprite.animation->framesPerSecond},
                                    {"loop", sprite.animation->loop}};
    } else {
        output.erase("animation");
    }
}

Json writeSpriteRenderer(const SpriteRenderer& renderer, const ProjectPaths& paths) {
    Json component = renderer.preservedComponent.is_object() ? renderer.preservedComponent : Json::object();
    component["type"] = SpriteRendererType;
    auto& properties = component["properties"];
    if (!properties.is_object()) { properties = Json::object(); }
    properties["UniqueId"] = renderer.id;
    properties["color"] = colorJson(renderer.tint);
    writeSprite(properties["sprite"], renderer.sprite, paths);
    return component;
}

Json writeObject(const GameObject& object, const ProjectPaths& paths) {
    Json output = object.preservedObject.is_object() ? object.preservedObject : Json::object();
    output["UniqueId"] = object.id;
    output["name"] = object.name;
    output["zIndex"] = object.zIndex;
    output["transform"] = Json{{"position", vec3Json(object.transform.position)},
                               {"rotation", vec3Json(object.transform.rotation)},
                               {"scale", vec3Json(object.transform.scale)}};
    output["components"] = Json::array();
    for (const auto& component : object.components) {
        std::visit(
            [&output, &paths](const auto& value) {
                using Value = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<Value, SpriteRenderer>) {
                    output["components"].push_back(writeSpriteRenderer(value, paths));
                } else if constexpr (std::is_same_v<Value, Movement>) {
                    output["components"].push_back(writeMovement(value));
                } else if constexpr (std::is_same_v<Value, ScriptedMovement>) {
                    output["components"].push_back(writeScriptedMovement(value));
                } else if constexpr (std::is_same_v<Value, MeshRenderer>) {
                    output["components"].push_back(writeMeshRenderer(value, paths));
                } else {
                    output["components"].push_back(value.payload);
                }
            },
            component);
    }
    return output;
}

std::string operatingSystemError(const std::string& operation, const int error) {
    return operation + ": " + std::system_category().message(error);
}

class DefaultLevelFileOperations final : public LevelFileOperations {
public:
    std::filesystem::path temporaryPathFor(const std::filesystem::path& destination) override {
        const auto counter = TemporaryFileCounter.fetch_add(1, std::memory_order_relaxed);
        const auto timestamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
#ifdef _WIN32
        const auto processId = static_cast<unsigned long long>(_getpid());
#else
        const auto processId = static_cast<unsigned long long>(getpid());
#endif
        auto filename = destination.filename().string();
        filename += ".tmp.";
        filename += std::to_string(processId);
        filename += ".";
        filename += std::to_string(timestamp);
        filename += ".";
        filename += std::to_string(counter);
        return destination.parent_path() / filename;
    }

    void writeDurably(const std::filesystem::path& temporaryFile, const std::string_view contents) override {
#ifdef _WIN32
        HANDLE file = CreateFileW(temporaryFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            throw std::runtime_error(operatingSystemError("Unable to create temporary level " + temporaryFile.string(),
                                                          static_cast<int>(GetLastError())));
        }

        bool closed = false;
        try {
            std::size_t offset = 0;
            while (offset < contents.size()) {
                const auto remaining = contents.size() - offset;
                const auto request =
                    static_cast<DWORD>(std::min<std::size_t>(remaining, std::numeric_limits<DWORD>::max()));
                DWORD written = 0;
                if (!WriteFile(file, contents.data() + offset, request, &written, nullptr) || written == 0) {
                    throw std::runtime_error(operatingSystemError(
                        "Unable to write temporary level " + temporaryFile.string(), static_cast<int>(GetLastError())));
                }
                offset += written;
            }
            if (!FlushFileBuffers(file)) {
                throw std::runtime_error(operatingSystemError(
                    "Unable to flush temporary level " + temporaryFile.string(), static_cast<int>(GetLastError())));
            }
            if (!CloseHandle(file)) {
                file = INVALID_HANDLE_VALUE;
                throw std::runtime_error(operatingSystemError(
                    "Unable to close temporary level " + temporaryFile.string(), static_cast<int>(GetLastError())));
            }
            closed = true;
        } catch (...) {
            if (!closed && file != INVALID_HANDLE_VALUE) { CloseHandle(file); }
            throw;
        }
#else
        const int file = open(temporaryFile.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (file < 0) {
            throw std::runtime_error(
                operatingSystemError("Unable to create temporary level " + temporaryFile.string(), errno));
        }

        bool closed = false;
        try {
            std::size_t offset = 0;
            while (offset < contents.size()) {
                const auto result = write(file, contents.data() + offset, contents.size() - offset);
                if (result < 0) {
                    if (errno == EINTR) { continue; }
                    throw std::runtime_error(
                        operatingSystemError("Unable to write temporary level " + temporaryFile.string(), errno));
                }
                if (result == 0) {
                    throw std::runtime_error("Unable to write temporary level " + temporaryFile.string() +
                                             ": zero-byte write");
                }
                offset += static_cast<std::size_t>(result);
            }
            if (fsync(file) != 0) {
                throw std::runtime_error(
                    operatingSystemError("Unable to flush temporary level " + temporaryFile.string(), errno));
            }
            if (close(file) != 0) {
                closed = true;
                throw std::runtime_error(
                    operatingSystemError("Unable to close temporary level " + temporaryFile.string(), errno));
            }
            closed = true;
        } catch (...) {
            if (!closed) { close(file); }
            throw;
        }
#endif
    }

    void replace(const std::filesystem::path& temporaryFile, const std::filesystem::path& destination) override {
#ifdef _WIN32
        if (!MoveFileExW(temporaryFile.c_str(), destination.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::runtime_error(operatingSystemError("Unable to atomically replace level " + destination.string(),
                                                          static_cast<int>(GetLastError())));
        }
#else
        if (rename(temporaryFile.c_str(), destination.c_str()) != 0) {
            throw std::runtime_error(
                operatingSystemError("Unable to atomically replace level " + destination.string(), errno));
        }

        const auto parent = destination.parent_path().empty() ? std::filesystem::path{"."} : destination.parent_path();
#ifdef O_DIRECTORY
        const int directory = open(parent.c_str(), O_RDONLY | O_DIRECTORY);
#else
        const int directory = open(parent.c_str(), O_RDONLY);
#endif
        if (directory < 0) {
            throw std::runtime_error(
                operatingSystemError("Unable to open level directory for flush " + parent.string(), errno));
        }
        const int flushResult = fsync(directory);
        const int flushError = errno;
        const int closeResult = close(directory);
        if (flushResult != 0) {
            throw std::runtime_error(
                operatingSystemError("Unable to flush level directory " + parent.string(), flushError));
        }
        if (closeResult != 0) {
            throw std::runtime_error(operatingSystemError("Unable to close level directory " + parent.string(), errno));
        }
#endif
    }

    void removeTemporary(const std::filesystem::path& temporaryFile) noexcept override {
        std::error_code error;
        std::filesystem::remove(temporaryFile, error);
    }
};

std::string readFileText(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) { throw LevelFormatError("Unable to open level file: " + file.string()); }
    std::ostringstream contents;
    contents << input.rdbuf();
    if (!input.good() && !input.eof()) { throw LevelFormatError("Unable to read level file: " + file.string()); }
    return contents.str();
}

Json parseDocument(const std::string_view text, const std::string_view sourceName) {
    try {
        return Json::parse(text);
    } catch (const Json::parse_error& error) { fail(sourceName, "JSON", error.what()); }
}

World readWorld(const Json& objects, const ProjectPaths& paths, const std::string_view sourceName,
                const std::string& locationPrefix) {
    if (!objects.is_array()) { fail(sourceName, locationPrefix + "objects", "expected an array"); }
    std::set<StableId> objectIds;
    std::set<StableId> componentIds;
    std::vector<GameObject> loaded;
    loaded.reserve(objects.size());
    for (std::size_t index = 0; index < objects.size(); ++index) {
        loaded.emplace_back(
            readObject(objects[index], paths, sourceName, locationPrefix, index, objectIds, componentIds));
    }
    World world;
    world.replaceObjects(std::move(loaded));
    return world;
}

int schemaVersion(const Json& document, const std::string_view sourceName) {
    const auto schema = document.find("schemaVersion");
    if (schema == document.end() || !schema->is_number_integer()) {
        fail(sourceName, "schemaVersion", "missing required integer field");
    }
    return schema->get<int>();
}

void readPlayerSprite(World& world, const Json& document, const ProjectPaths& paths, const std::string_view sourceName,
                      const std::string& location) {
    if (const auto player = document.find("playerSprite"); player != document.end()) {
        world.setPlayerSprite(readSprite(*player, paths, sourceName, location));
    }
}

void writePlayerSprite(Json& document, const World& world, const ProjectPaths& paths) {
    if (const auto& player = world.playerSprite()) {
        writeSprite(document["playerSprite"], *player, paths);
    } else {
        document.erase("playerSprite");
    }
}

// Legacy root array or a schemaVersion 1 object.
World worldFromDocument(const Json& document, const ProjectPaths& paths, const std::string_view sourceName) {
    if (document.is_array()) { return readWorld(document, paths, sourceName, ""); }
    if (!document.is_object()) { fail(sourceName, "document", "expected a legacy root array or versioned object"); }
    const auto version = schemaVersion(document, sourceName);
    if (version < 1 || version > LevelIO::CurrentSchemaVersion) {
        fail(sourceName, "schemaVersion", "unsupported version " + std::to_string(version));
    }
    auto world = readWorld(required(document, "objects", sourceName, "document"), paths, sourceName, "");
    world.documentMetadata = document;
    world.documentMetadata.erase("schemaVersion");
    world.documentMetadata.erase("objects");
    readPlayerSprite(world, document, paths, sourceName, "playerSprite");
    return world;
}

OrbitCamera readCamera(const Json& camera, const std::string_view sourceName, const std::string& location) {
    OrbitCamera result;
    result.target = readVec3(required(camera, "target", sourceName, location), sourceName, location + ".target", 0.0F);
    result.yawDegrees = finiteFloat(required(camera, "yaw", sourceName, location), sourceName, location + ".yaw");
    result.pitchDegrees = finiteFloat(required(camera, "pitch", sourceName, location), sourceName, location + ".pitch");
    result.distance =
        finiteFloat(required(camera, "distance", sourceName, location), sourceName, location + ".distance");
    if (result.distance <= 0.0F) { fail(sourceName, location + ".distance", "must be positive"); }
    return result;
}

Level levelFromScenes(const Json& document, const ProjectPaths& paths, const std::string_view sourceName) {
    const auto& scenesJson = required(document, "scenes", sourceName, "document");
    if (!scenesJson.is_array() || scenesJson.empty()) { fail(sourceName, "scenes", "expected a non-empty array"); }

    std::set<StableId> sceneIds;
    std::vector<Scene> scenes;
    scenes.reserve(scenesJson.size());
    for (std::size_t index = 0; index < scenesJson.size(); ++index) {
        const auto location = "scenes[" + std::to_string(index) + "]";
        const auto& sceneJson = scenesJson[index];
        if (!sceneJson.is_object()) { fail(sourceName, location, "expected an object"); }
        Scene scene;
        scene.id = stableId(required(sceneJson, "id", sourceName, location), sourceName, location + ".id");
        if (scene.id == 0) { fail(sourceName, location + ".id", "scene ID must be positive"); }
        if (!sceneIds.insert(scene.id).second) {
            fail(sourceName, location + ".id", "duplicate scene ID " + std::to_string(scene.id));
        }
        scene.name = valueAs<std::string>(required(sceneJson, "name", sourceName, location), sourceName,
                                          location + ".name", "a string");
        const auto kind = valueAs<std::string>(required(sceneJson, "kind", sourceName, location), sourceName,
                                               location + ".kind", "a string");
        if (kind == "2d") {
            scene.kind = SceneKind::TwoD;
        } else if (kind == "3d") {
            scene.kind = SceneKind::ThreeD;
        } else {
            fail(sourceName, location + ".kind", "expected '2d' or '3d'");
        }
        if (const auto camera = sceneJson.find("camera"); camera != sceneJson.end() && !camera->is_null()) {
            scene.camera = readCamera(*camera, sourceName, location + ".camera");
        }
        scene.world =
            readWorld(required(sceneJson, "objects", sourceName, location), paths, sourceName, location + ".");
        scene.world.documentMetadata = sceneJson;
        for (const char* key : {"id", "name", "kind", "camera", "objects"}) { scene.world.documentMetadata.erase(key); }
        readPlayerSprite(scene.world, sceneJson, paths, sourceName, location + ".playerSprite");
        scenes.push_back(std::move(scene));
    }

    const auto active = stableId(required(document, "activeScene", sourceName, "document"), sourceName, "activeScene");
    if (!sceneIds.contains(active)) { fail(sourceName, "activeScene", "no scene has ID " + std::to_string(active)); }

    Level level{std::move(scenes), active};
    level.documentMetadata = document;
    for (const char* key : {"schemaVersion", "scenes", "activeScene"}) { level.documentMetadata.erase(key); }
    return level;
}

void writeFileAtomically(const std::filesystem::path& file, const std::string& contents,
                         LevelFileOperations& operations) {
    const auto parent = file.parent_path();
    if (!parent.empty()) {
        std::error_code error;
        std::filesystem::create_directories(parent, error);
        if (error) {
            throw std::runtime_error("Unable to create level directory " + parent.string() + ": " + error.message());
        }
    }

    const auto temporaryFile = operations.temporaryPathFor(file);
    if (temporaryFile == file || temporaryFile.parent_path() != file.parent_path()) {
        throw std::runtime_error("Atomic level save requires a distinct sibling temporary file");
    }
    try {
        operations.writeDurably(temporaryFile, contents);
        operations.replace(temporaryFile, file);
    } catch (...) {
        operations.removeTemporary(temporaryFile);
        throw;
    }
}

Json objectsJson(const World& world, const ProjectPaths& paths) {
    auto objects = Json::array();
    for (const auto& object : world.objects()) { objects.push_back(writeObject(object, paths)); }
    return objects;
}

} // namespace

World LevelIO::loadFile(const std::filesystem::path& file, const ProjectPaths& paths) {
    return loadString(readFileText(file), paths, file.string());
}

World LevelIO::loadString(const std::string_view text, const ProjectPaths& paths, const std::string_view sourceName) {
    return worldFromDocument(parseDocument(text, sourceName), paths, sourceName);
}

void LevelIO::saveFile(const std::filesystem::path& file, const World& world, const ProjectPaths& paths) {
    DefaultLevelFileOperations operations;
    saveFileWithOperations(file, world, paths, operations);
}

void LevelIO::saveFileWithOperations(const std::filesystem::path& file, const World& world, const ProjectPaths& paths,
                                     LevelFileOperations& operations) {
    writeFileAtomically(file, saveString(world, paths), operations);
}

std::string LevelIO::saveString(const World& world, const ProjectPaths& paths) {
    Json document = world.documentMetadata.is_object() ? world.documentMetadata : Json::object();
    document["schemaVersion"] = CurrentSchemaVersion;
    document["objects"] = objectsJson(world, paths);
    writePlayerSprite(document, world, paths);
    return document.dump(2) + "\n";
}

Level LevelIO::loadLevelFile(const std::filesystem::path& file, const ProjectPaths& paths) {
    return loadLevelString(readFileText(file), paths, file.string());
}

Level LevelIO::loadLevelString(const std::string_view text, const ProjectPaths& paths,
                               const std::string_view sourceName) {
    const auto document = parseDocument(text, sourceName);
    if (document.is_object()) {
        const auto version = schemaVersion(document, sourceName);
        if (version > CurrentLevelSchemaVersion) {
            fail(sourceName, "schemaVersion", "unsupported version " + std::to_string(version));
        }
        if (version == CurrentLevelSchemaVersion) { return levelFromScenes(document, paths, sourceName); }
    }
    return Level::fromWorld(worldFromDocument(document, paths, sourceName));
}

void LevelIO::saveLevelFile(const std::filesystem::path& file, const Level& level, const ProjectPaths& paths) {
    DefaultLevelFileOperations operations;
    saveLevelFileWithOperations(file, level, paths, operations);
}

void LevelIO::saveLevelFileWithOperations(const std::filesystem::path& file, const Level& level,
                                          const ProjectPaths& paths, LevelFileOperations& operations) {
    writeFileAtomically(file, saveLevelString(level, paths), operations);
}

std::string LevelIO::saveLevelString(const Level& level, const ProjectPaths& paths) {
    Json document = level.documentMetadata.is_object() ? level.documentMetadata : Json::object();
    document["schemaVersion"] = CurrentLevelSchemaVersion;
    document["activeScene"] = level.activeSceneId();
    document["scenes"] = Json::array();
    for (const auto& scene : level.scenes()) {
        Json sceneJson = scene.world.documentMetadata.is_object() ? scene.world.documentMetadata : Json::object();
        sceneJson["id"] = scene.id;
        sceneJson["name"] = scene.name;
        sceneJson["kind"] = scene.kind == SceneKind::TwoD ? "2d" : "3d";
        sceneJson["camera"] = Json{{"target", vec3Json(scene.camera.target)},
                                   {"yaw", scene.camera.yawDegrees},
                                   {"pitch", scene.camera.pitchDegrees},
                                   {"distance", scene.camera.distance}};
        sceneJson["objects"] = objectsJson(scene.world, paths);
        writePlayerSprite(sceneJson, scene.world, paths);
        document["scenes"].push_back(std::move(sceneJson));
    }
    return document.dump(2) + "\n";
}

} // namespace mario::core
