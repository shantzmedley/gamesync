#pragma once

#include <memory>
#include <string>

#include "mario/core/LevelIO.hpp"
#include "mario/core/ProjectPaths.hpp"
#include "mario/core/World.hpp"

namespace mario::core {

// Where a level is loaded from and saved to. The editor depends only on this
// interface, so tests can substitute an in-memory or failing store.
class ILevelStore {
public:
    virtual ~ILevelStore() = default;

    [[nodiscard]] virtual Level load() = 0;
    virtual void save(const Level& level) = 0;
    [[nodiscard]] virtual const ProjectPaths& paths() const noexcept = 0;
};

// Reads and atomically writes `paths.levelFile()`. File-system access can be
// replaced through LevelFileOperations.
class FileLevelStore final : public ILevelStore {
public:
    explicit FileLevelStore(
        ProjectPaths paths,
        std::unique_ptr<LevelFileOperations> operations = nullptr);

    [[nodiscard]] Level load() override;
    void save(const Level& level) override;
    [[nodiscard]] const ProjectPaths& paths() const noexcept override;

private:
    ProjectPaths paths_;
    std::unique_ptr<LevelFileOperations> operations_;
};

// Keeps the serialized level in memory; useful for tests and tools.
class MemoryLevelStore final : public ILevelStore {
public:
    explicit MemoryLevelStore(
        ProjectPaths paths,
        std::string contents = R"({"schemaVersion":1,"objects":[]})");

    [[nodiscard]] Level load() override;
    void save(const Level& level) override;
    [[nodiscard]] const ProjectPaths& paths() const noexcept override;

    [[nodiscard]] const std::string& contents() const noexcept;
    [[nodiscard]] int saveCount() const noexcept;

private:
    ProjectPaths paths_;
    std::string contents_;
    int saveCount_ = 0;
};

} // namespace mario::core
