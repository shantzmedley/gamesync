#pragma once

#include <memory>

#include "mario/editor/CommandLine.hpp"
#include "mario/editor/EditorSession.hpp"

namespace mario::editor {

// SDL3 + Dear ImGui front end. Owns no editor logic: everything is delegated
// to the injected EditorSession, which is unit-tested on its own.
class EditorApp {
public:
    EditorApp(std::unique_ptr<EditorSession> session, EditorRunOptions options = {});
    ~EditorApp();

    EditorApp(const EditorApp&) = delete;
    EditorApp& operator=(const EditorApp&) = delete;

    int run();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace mario::editor
