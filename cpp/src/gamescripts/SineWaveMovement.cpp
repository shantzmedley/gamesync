// Bobs a sprite up and down on a sine wave while Play runs. To add a new
// scripted behavior, write a descriptor like this in cpp/src/gamescripts and
// register it with MARIO_REGISTER_SCRIPT — no edits anywhere else.
#include "mario/gamescripts/Script.hpp"

#include <cmath>

namespace mario::gamescripts {

const ScriptDescriptor& sineWaveDescriptor() {
    constexpr double Tau = 6.28318530717958647692;
    static const ScriptDescriptor descriptor = {
        "mario.components.SineWaveMovement",
        "Sine Wave Movement",
        {{"amplitude", 64.0F, 0.0F, 1024.0F, 1.0F}, {"frequency", 1.0F, 0.0F, 16.0F, 0.05F}},
        [Tau](const std::map<std::string, float>& properties, const double seconds) {
            const float amplitude = properties.at("amplitude");
            const float frequency = properties.at("frequency");
            if (amplitude <= 0.0F || frequency <= 0.0F || seconds <= 0.0) { return core::Vec2{}; }
            const auto offset = static_cast<float>(amplitude * std::sin(Tau * frequency * seconds));
            return core::Vec2{0.0F, offset};
        }};
    return descriptor;
}

MARIO_REGISTER_SCRIPT(sineWaveDescriptor)

} // namespace mario::gamescripts