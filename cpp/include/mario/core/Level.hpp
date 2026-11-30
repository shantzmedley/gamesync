#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "mario/core/Math3D.hpp"
#include "mario/core/World.hpp"

namespace mario::core {

enum class SceneKind {
    TwoD,
    ThreeD
};

struct Scene {
    StableId id = 0;
    std::string name;
    SceneKind kind = SceneKind::TwoD;
    World world;
    OrbitCamera camera{};
};

// A level is an ordered set of scenes with exactly one active scene. It always
// holds at least one scene.
class Level {
public:
    // One empty 2D scene named "Main".
    Level();
    // Throws std::invalid_argument when `scenes` is empty, IDs repeat, or
    // `activeId` is not one of them.
    Level(std::vector<Scene> scenes, StableId activeId);

    // Wraps a single world as a one-scene 2D level (legacy level files).
    [[nodiscard]] static Level fromWorld(World world);

    [[nodiscard]] const std::vector<Scene>& scenes() const noexcept;
    [[nodiscard]] Scene* find(StableId id);
    [[nodiscard]] const Scene* find(StableId id) const;

    [[nodiscard]] Scene& activeScene() noexcept;
    [[nodiscard]] const Scene& activeScene() const noexcept;
    [[nodiscard]] StableId activeSceneId() const noexcept;
    bool setActiveScene(StableId id);

    // References to scenes are invalidated by addScene and removeScene.
    Scene& addScene(std::string name, SceneKind kind);
    // Refuses to remove the last remaining scene.
    bool removeScene(StableId id);

    nlohmann::json documentMetadata = nlohmann::json::object();

private:
    std::vector<Scene> scenes_;
    std::size_t active_ = 0;
    StableId nextSceneId_ = 1;
};

} // namespace mario::core
