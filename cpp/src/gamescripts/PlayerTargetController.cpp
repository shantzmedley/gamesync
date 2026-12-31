// Steers the local player toward this sprite while script control is enabled.
#include "mario/gamescripts/Script.hpp"

#include <cmath>

namespace mario::gamescripts {

const ScriptDescriptor& playerTargetControllerDescriptor() {
    static const ScriptDescriptor descriptor = {
        "mario.components.PlayerTargetController",
        "Player Target Controller",
        {{"arrivalRadius", 16.0F, 0.0F, 512.0F, 1.0F}},
        {},
        {},
        [](const std::map<std::string, float>& properties, const ScriptContext& context) {
            const auto distanceX = context.controllerPosition.x - context.playerPosition.x;
            const auto distanceY = context.controllerPosition.y - context.playerPosition.y;
            const auto distance = std::hypot(distanceX, distanceY);
            const float arrivalRadius = properties.at("arrivalRadius");
            if (!std::isfinite(distance) || distance <= arrivalRadius || distance <= 0.0F) { return core::Vec2{}; }
            return core::Vec2{distanceX / distance, distanceY / distance};
        }};
    return descriptor;
}

MARIO_REGISTER_SCRIPT(playerTargetControllerDescriptor)

} // namespace mario::gamescripts
