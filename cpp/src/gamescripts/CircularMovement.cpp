// Orbits a sprite around its authored position while Play runs. `speed` is
// degrees per second; negative speeds orbit clockwise.
#include "mario/gamescripts/Script.hpp"

#include <cmath>

namespace mario::gamescripts {

const ScriptDescriptor& circularDescriptor() {
    constexpr double Pi = 3.14159265358979323846;
    static const ScriptDescriptor descriptor = {
        "mario.components.CircularMovement",
        "Circular Movement",
        {{"radius", 64.0F, 0.0F, 2048.0F, 1.0F}, {"speed", 90.0F, -720.0F, 720.0F, 1.0F}},
        [Pi](const std::map<std::string, float>& properties, const double seconds) {
            const float radius = properties.at("radius");
            const float speed = properties.at("speed");
            if (radius <= 0.0F || speed == 0.0F || seconds <= 0.0) { return core::Vec2{}; }
            const double radians = speed * (Pi / 180.0) * seconds;
            return core::Vec2{radius * static_cast<float>(std::cos(radians)),
                              radius * static_cast<float>(std::sin(radians))};
        }};
    return descriptor;
}

MARIO_REGISTER_SCRIPT(circularDescriptor)

} // namespace mario::gamescripts