#include "mario/core/LevelStore.hpp"

#include <utility>

namespace mario::core {

FileLevelStore::FileLevelStore(
    ProjectPaths paths,
    std::unique_ptr<LevelFileOperations> operations)
    : paths_(std::move(paths)),
      operations_(std::move(operations)) {}

Level FileLevelStore::load() {
    return LevelIO::loadLevelFile(paths_.levelFile(), paths_);
}

void FileLevelStore::save(const Level& level) {
    if (operations_) {
        LevelIO::saveLevelFileWithOperations(paths_.levelFile(), level, paths_, *operations_);
    } else {
        LevelIO::saveLevelFile(paths_.levelFile(), level, paths_);
    }
}

const ProjectPaths& FileLevelStore::paths() const noexcept {
    return paths_;
}

MemoryLevelStore::MemoryLevelStore(ProjectPaths paths, std::string contents)
    : paths_(std::move(paths)),
      contents_(std::move(contents)) {}

Level MemoryLevelStore::load() {
    return LevelIO::loadLevelString(contents_, paths_, "<memory-level-store>");
}

void MemoryLevelStore::save(const Level& level) {
    contents_ = LevelIO::saveLevelString(level, paths_);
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
