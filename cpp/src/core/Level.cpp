#include "mario/core/Level.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace mario::core {

Level::Level() {
    Scene scene;
    scene.id = nextSceneId_++;
    scene.name = "Main";
    scenes_.push_back(std::move(scene));
}

Level::Level(std::vector<Scene> scenes, const StableId activeId)
    : scenes_(std::move(scenes)) {
    if (scenes_.empty()) {
        throw std::invalid_argument("A level needs at least one scene");
    }
    std::set<StableId> ids;
    bool activeFound = false;
    for (std::size_t index = 0; index < scenes_.size(); ++index) {
        const auto id = scenes_[index].id;
        if (!ids.insert(id).second) {
            throw std::invalid_argument("Duplicate scene ID " + std::to_string(id));
        }
        if (id == activeId) {
            active_ = index;
            activeFound = true;
        }
        nextSceneId_ = std::max(nextSceneId_, id + 1);
    }
    if (!activeFound) {
        throw std::invalid_argument("Active scene ID " + std::to_string(activeId) + " not found");
    }
}

Level Level::fromWorld(World world) {
    Level level;
    level.scenes_.front().world = std::move(world);
    return level;
}

const std::vector<Scene>& Level::scenes() const noexcept {
    return scenes_;
}

Scene* Level::find(const StableId id) {
    const auto found = std::find_if(
        scenes_.begin(), scenes_.end(),
        [id](const Scene& scene) { return scene.id == id; });
    return found == scenes_.end() ? nullptr : &*found;
}

const Scene* Level::find(const StableId id) const {
    const auto found = std::find_if(
        scenes_.begin(), scenes_.end(),
        [id](const Scene& scene) { return scene.id == id; });
    return found == scenes_.end() ? nullptr : &*found;
}

Scene& Level::activeScene() noexcept {
    return scenes_[active_];
}

const Scene& Level::activeScene() const noexcept {
    return scenes_[active_];
}

StableId Level::activeSceneId() const noexcept {
    return scenes_[active_].id;
}

bool Level::setActiveScene(const StableId id) {
    for (std::size_t index = 0; index < scenes_.size(); ++index) {
        if (scenes_[index].id == id) {
            active_ = index;
            return true;
        }
    }
    return false;
}

Scene& Level::addScene(std::string name, const SceneKind kind) {
    Scene scene;
    scene.id = nextSceneId_++;
    scene.name = std::move(name);
    scene.kind = kind;
    scenes_.push_back(std::move(scene));
    return scenes_.back();
}

bool Level::removeScene(const StableId id) {
    if (scenes_.size() <= 1) {
        return false;
    }
    const auto activeId = activeSceneId();
    const auto found = std::find_if(
        scenes_.begin(), scenes_.end(),
        [id](const Scene& scene) { return scene.id == id; });
    if (found == scenes_.end()) {
        return false;
    }
    const auto removedIndex = static_cast<std::size_t>(found - scenes_.begin());
    scenes_.erase(found);
    if (id == activeId) {
        active_ = std::min(removedIndex, scenes_.size() - 1);
    } else {
        static_cast<void>(setActiveScene(activeId));
    }
    return true;
}

} // namespace mario::core
