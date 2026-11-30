#pragma once

#include <imgui.h>

#include <filesystem>

namespace mario::editor::ui {

struct LoadedFonts {
    ImFont* regular = nullptr; // 16px Roboto Regular + merged icons (default)
    ImFont* small = nullptr;   // 13px Roboto Regular + merged icons (status pills)
    ImFont* section = nullptr; // 18px Roboto Medium (panel/section headers)
};

// Where the downloaded fonts live: beside the executable if a package
// installed them, else the configure-time MARIO_ASSET_DIR.
[[nodiscard]] std::filesystem::path fontDirectory();

// Builds the font atlas. Falls back to AddFontDefault() (with a stderr
// warning) when the TTFs are missing, so the editor never fails to start.
// Call after ImGui::CreateContext + applyTheme, before the renderer backend
// init. Returns false when a fallback was used.
[[nodiscard]] bool loadFonts(LoadedFonts& fonts);

} // namespace mario::editor::ui