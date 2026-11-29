#include "mario/core/LevelStore.hpp"

#include <utility>

namespace mario::core {

FileLevelStore::FileLevelStore(
    ProjectPaths paths,
    std::unique_ptr<LevelFileOperations> operations)
    : paths_(std::move(paths)),
      operations_(std::move(operations)) {}

World FileLevelStore::load() {
    return LevelIO::loadFile(paths_.levelFile(), paths_);
}

void FileLevelStore::save(const World& world) {
    if (operations_) {
        LevelIO::saveFileWithOperations(paths_.levelFile(), world, paths_, *operations_);
    } else {
        LevelIO::saveFile(paths_.levelFile(), world, paths_);
    }
}

const ProjectPaths& FileLevelStore::paths() const noexcept {
    return paths_;
}

MemoryLevelStore::MemoryLevelStore(ProjectPaths paths, std::string contents)
    : paths_(std::move(paths)),
      contents_(std::move(contents)) {}

World MemoryLevelStore::load() {
    return LevelIO::loadString(contents_, paths_, "<memory-level-store>");
}

void MemoryLevelStore::save(const World& world) {
    contents_ = LevelIO::saveString(world, paths_);
    ++saveCount_;
}

const ProjectPaths& MemoryLevelStore::paths() const noexcept {
    return paths_;
}

const std::string& MemoryLevelStore::contents() const noexcept {
    return contents_;
}

int MemoryLevelStore::saveCount() const noexcept {
    return saveCount_;
}

} // namespace mario::core
