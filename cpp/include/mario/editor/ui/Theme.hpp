#pragma once

#include <imgui.h>

namespace mario::editor::ui {

// Theme tokens shared by the style and the widgets (pills, header strips).
struct ThemeColors {
    static constexpr ImVec4 Background{0.118F, 0.121F, 0.133F, 1.0F};   // #1E1F22
    static constexpr ImVec4 Panel{0.168F, 0.176F, 0.189F, 1.0F};        // #2B2D30
    static constexpr ImVec4 Frame{0.200F, 0.212F, 0.231F, 1.0F};        // #33363B
    static constexpr ImVec4 FrameHover{0.239F, 0.254F, 0.278F, 1.0F};   // #3D4147
    static constexpr ImVec4 FrameActive{0.278F, 0.298F, 0.325F, 1.0F};  // #474C53
    static constexpr ImVec4 Button{0.168F, 0.176F, 0.189F, 1.0F};       // #2B2D30
    static constexpr ImVec4 ButtonHover{0.227F, 0.243F, 0.267F, 1.0F};  // #3A3E44
    static constexpr ImVec4 Header{0.200F, 0.212F, 0.231F, 1.0F};       // #33363B
    static constexpr ImVec4 HeaderHover{0.227F, 0.243F, 0.267F, 1.0F};  // #3A3E44
    static constexpr ImVec4 Separator{0.227F, 0.239F, 0.259F, 1.0F};    // #3A3D42
    static constexpr ImVec4 Border{0.227F, 0.239F, 0.259F, 1.0F};       // #3A3D42
    static constexpr ImVec4 Text{0.843F, 0.855F, 0.871F, 1.0F};         // #D7DADE
    static constexpr ImVec4 TextDisabled{0.478F, 0.494F, 0.522F, 1.0F}; // #7A7E85
    // The single vivid accent. Swap this one value to retheme the editor.
    static constexpr ImVec4 Accent{0.247F, 0.725F, 0.314F, 1.0F};       // #3FB950
    static constexpr ImVec4 AccentDanger{0.898F, 0.282F, 0.302F, 1.0F}; // #E5484D
};

inline constexpr float StatusBarHeight = 28.0F;

// Applies the flat dark theme to `style`. Call once after ImGui::CreateContext.
void applyTheme(ImGuiStyle& style);

// The icon glyph range built from the Icons.hpp codepoints. Owned by Theme.cpp.
const ImWchar* iconGlyphRange();

} // namespace mario::editor::ui