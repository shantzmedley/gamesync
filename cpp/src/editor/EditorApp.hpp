#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "mario/editor/INetworkPlaySession.hpp"

namespace mario::editor {

enum class AutoPlayMode {
    None,
    Host,
    Join
};

struct EditorRunOptions {
    int frameLimit = 0;
    bool persistLevelOnExit = true;
    bool persistImGuiLayout = true;
    AutoPlayMode autoPlay = AutoPlayMode::None;
    std::string joinHost = "127.0.0.1";
    std::uint16_t port = 7777;
    std::string windowTitle = "Mario C++ Editor";
};

class EditorApp {
public:
    EditorApp(
        std::filesystem::path projectRoot,
        std::unique_ptr<INetworkPlaySession> playSession,
        EditorRunOptions options = {});
    ~EditorApp();

    EditorApp(const EditorApp&) = delete;
    EditorApp& operator=(const EditorApp&) = delete;

    int run();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace mario::editor
