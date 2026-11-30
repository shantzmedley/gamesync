#include "mario/gamescripts/Script.hpp"

#include <algorithm>

namespace mario::gamescripts {

ScriptRegistry& ScriptRegistry::instance() {
    static ScriptRegistry registry;
    return registry;
}

void ScriptRegistry::add(const ScriptDescriptor& descriptor) {
    if (find(descriptor.typeName) != nullptr) { return; }
    descriptors_.push_back(descriptor);
}

const ScriptDescriptor* ScriptRegistry::find(const std::string& typeName) const {
    const auto found =
        std::find_if(descriptors_.begin(), descriptors_.end(), [&typeName](const ScriptDescriptor& descriptor) {
            return descriptor.typeName == typeName;
        });
    return found == descriptors_.end() ? nullptr : &*found;
}

const std::vector<ScriptDescriptor>& ScriptRegistry::all() const noexcept { return descriptors_; }

} // namespace mario::gamescripts