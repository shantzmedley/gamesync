#include "mario/editor/ui/FontAssets.hpp"

#include <imgui.h>

#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>

#include "mario/editor/ui/Theme.hpp"

#include <SDL3/SDL_filesystem.h>

namespace mario::editor::ui {
namespace {

constexpr const char* kRegularFont = "Roboto-Regular.ttf";
constexpr const char* kMediumFont = "Roboto-Medium.ttf";
constexpr const char* kIconFont = "fa-solid-900.ttf";

} // namespace

std::filesystem::path fontDirectory() {
    if (const char* base = SDL_GetBasePath()) {
        const auto beside = std::filesystem::path{base} / "fonts";
        if (std::filesystem::exists(beside / kRegularFont)) { return beside; }
    }
    return std::filesystem::path{MARIO_ASSET_DIR};
}

bool loadFonts(LoadedFonts& fonts) {
    ImGuiIO& io = ImGui::GetIO();
    const std::filesystem::path directory = fontDirectory();
    const std::filesystem::path regularPath = directory / kRegularFont;
    const std::filesystem::path mediumPath = directory / kMediumFont;
    const std::filesystem::path iconPath = directory / kIconFont;
    const bool haveText = std::filesystem::exists(regularPath) && std::filesystem::exists(mediumPath);
    const bool haveIcons = std::filesystem::exists(iconPath);
    if (!haveText || !haveIcons) {
        std::cerr << "Mario editor: fonts not found in " << directory.string() << " (regular:" << haveText
                  << " icons:" << haveIcons << "); using default font\n";
    }

    ImFontConfig iconConfig;
    iconConfig.MergeMode = true;
    iconConfig.GlyphMinAdvanceX = 14.0F; // keep icons from stretching lines
    iconConfig.PixelSnapH = true;

    if (haveText) {
        fonts.regular = io.Fonts->AddFontFromFileTTF(regularPath.string().c_str(), 16.0F);
        if (haveIcons) {
            io.Fonts->AddFontFromFileTTF(iconPath.string().c_str(), 14.0F, &iconConfig, iconGlyphRange());
        }
        fonts.small = io.Fonts->AddFontFromFileTTF(regularPath.string().c_str(), 13.0F);
        if (haveIcons) {
            io.Fonts->AddFontFromFileTTF(iconPath.string().c_str(), 13.0F, &iconConfig, iconGlyphRange());
        }
        fonts.section = io.Fonts->AddFontFromFileTTF(mediumPath.string().c_str(), 18.0F);
    } else {
        fonts.regular = io.Fonts->AddFontDefault();
        if (haveIcons) {
            io.Fonts->AddFontFromFileTTF(iconPath.string().c_str(), 14.0F, &iconConfig, iconGlyphRange());
        }
        fonts.small = io.Fonts->AddFontDefault();
        fonts.section = fonts.regular;
    }

    return haveText && haveIcons;
}

} // namespace mario::editor::ui