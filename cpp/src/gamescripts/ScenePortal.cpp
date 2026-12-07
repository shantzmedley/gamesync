// Switches the local player to `targetSceneId` when they touch this sprite
// during 2D Play, preserving their position on the new map.
#include "mario/gamescripts/Script.hpp"

#include <cmath>

namespace mario::gamescripts {

const ScriptDescriptor& scenePortalDescriptor() {
    static const ScriptDescriptor descriptor = {
        "mario.components.ScenePortal",
        "Scene Portal",
        {{"targetSceneId", 1.0F, 1.0F, 10000.0F, 1.0F}},
        {},
        [](const std::map<std::string, float>& properties, const ScriptContext& context) {
            const auto found = properties.find("targetSceneId");
            if (found == properties.end() || !std::isfinite(found->second) || found->second < 1.0F) { return; }
            const auto targetSceneId = static_cast<core::StableId>(std::llround(found->second));
            if (targetSceneId == 0 || targetSceneId == context.currentSceneId) { return; }
            if (context.switchScene) { context.switchScene(targetSceneId); }
        }};
    return descriptor;
}

MARIO_REGISTER_SCRIPT(scenePortalDescriptor)

} // namespace mario::gamescripts
