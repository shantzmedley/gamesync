#pragma once

#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "mario/core/World.hpp"

namespace mario::gamescripts {

// One float property of a scripted behavior: name, default, min, max and a
// drag step for the editor's property row.
struct ScriptProperty {
    std::string name;
    float default_value = 0.0F;
    float minimum = 0.0F;
    float maximum = 1024.0F;
    float step = 1.0F;
};

// Services the engine exposes to scripted behaviors when gameplay events fire.
struct ScriptContext {
    core::StableId currentSceneId = 0;
    core::Vec2 playerPosition{};
    core::Vec2 controllerPosition{};
    std::function<void(core::StableId sceneId)> switchScene;
};

// Everything the engine needs to know about a scripted behavior: how it is
// stored in the level file, how it appears in the editor, and how it behaves
// while Play runs.
struct ScriptDescriptor {
    // Level-file type name, e.g. "mario.components.SineWaveMovement".
    std::string typeName;
    // Editor menu label, e.g. "Sine Wave Movement".
    std::string label;
    std::vector<ScriptProperty> properties;
    // World-space offset from the authored position after `seconds` of play.
    // May be empty for scripts that do not move their sprite.
    std::function<core::Vec2(const std::map<std::string, float>& properties, double seconds)> offset;
    // Called once when the local player begins touching the sprite during 2D
    // Play. May be empty for movement-only scripts.
    std::function<void(const std::map<std::string, float>& properties, const ScriptContext& context)> onPlayerTouch;
    // Called to produce movement axes for the local player when script control
    // is enabled. May be empty for scripts that do not control the player.
    std::function<core::Vec2(const std::map<std::string, float>& properties, const ScriptContext& context)> playerInput;
};

// Collects every scripted behavior available to the editor. Behaviors
// register themselves at static initialization via MARIO_REGISTER_SCRIPT, so
// dropping a new .cpp file in cpp/src/gamescripts (and rebuilding) is all it
// takes to appear in the editor's component menu. The gamescripts are linked
// as a CMake OBJECT library, which keeps their registrar objects in the
// final link.
class ScriptRegistry {
public:
    static ScriptRegistry& instance();

    // Adds a behavior. The first registration of a type name wins; later
    // duplicates are ignored.
    void add(const ScriptDescriptor& descriptor);
    // Null when `typeName` is not registered.
    [[nodiscard]] const ScriptDescriptor* find(const std::string& typeName) const;
    // All registered behaviors, in registration order.
    [[nodiscard]] const std::vector<ScriptDescriptor>& all() const noexcept;

private:
    ScriptRegistry() = default;
    std::vector<ScriptDescriptor> descriptors_;
};

} // namespace mario::gamescripts

// Registers a scripted behavior from its descriptor function, defined in a
// .cpp under cpp/src/gamescripts. One use per file: the variable is const
// (internal linkage), so the same name in every script file cannot collide.
#define MARIO_REGISTER_SCRIPT(descriptorFn)                                                                          \
    const bool mario_script_registered = [] {                                                                        \
        ::mario::gamescripts::ScriptRegistry::instance().add(mario::gamescripts::descriptorFn());                    \
        return true;                                                                                                 \
    }();