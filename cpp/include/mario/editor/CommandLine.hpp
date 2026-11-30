#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mario::editor {

enum class AutoPlayMode { None, Host, Join };

struct EditorRunOptions {
    int frameLimit = 0;
    bool persistLevelOnExit = true;
    bool persistImGuiLayout = true;
    AutoPlayMode autoPlay = AutoPlayMode::None;
    std::string joinHost = "127.0.0.1";
    std::uint16_t port = 7777;
    std::string windowTitle = "Mario C++ Editor";
};

enum class CommandMode { Editor, NetworkSmoke, TwoPlayerSmoke };

struct CommandLine {
    CommandMode mode = CommandMode::Editor;
    std::filesystem::path projectRoot;
    EditorRunOptions options;
};

[[nodiscard]] std::optional<std::uint16_t> parsePort(const std::string& text);

// Parses arguments (excluding argv[0]). Returns nullopt on invalid usage.
[[nodiscard]] std::optional<CommandLine> parseCommandLine(const std::vector<std::string>& arguments,
                                                          std::filesystem::path defaultProjectRoot);

[[nodiscard]] const char* commandLineUsage() noexcept;

} // namespace mario::editor
