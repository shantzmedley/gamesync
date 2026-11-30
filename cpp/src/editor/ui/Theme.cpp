#include "mario/editor/ui/Theme.hpp"

#include <imgui.h>
#include <imgui_internal.h> // ImFontGlyphRangesBuilder, ImVector

#include <vector>

namespace mario::editor::ui {
namespace {

// clang-format off
// The full set of icon codepoints used by Icons.hpp. Kept in one place so
// the atlas only bakes the glyphs we actually draw.
constexpr ImWchar kIconCodepoints[] = {
    0xF0C7, // save (floppy-disk)
    0xF04B, // play
    0xF233, // host (server)
    0xF0C1, // join (link)
    0xF04D, // stop
    0xF0E8, // scene (sitemap)
    0xF5FD, // section (layer-group)
    0xF1B2, // cube
    0xF1B3, // plane (cube+)
    0xF03E, // sprite (image)
    0xF0C0, // player (users)
    0xF466, // object (box)
    0xF1DE, // movement (sliders)
    0xF06A, // error (circle-exclamation)
    0xF625, // gauge (gauge-high)
    0xF0AC, // globe
    0xF6FF, // network (network-wired)
    0xF11B, // gamepad
    0xF2ED, // trash-can
    0xF030, // camera
    0,       // terminator
};
// clang-format on

ImVector<ImWchar> buildIconRanges() {
    ImFontGlyphRangesBuilder builder;
    for (std::size_t index = 0; kIconCodepoints[index] != 0; ++index) {
        builder.AddChar(kIconCodepoints[index]);
        // FA solid glyphs come as a contiguous set of ligature keys; the
        // AddChar pairs below pull in the space around each base point so
        // kerned pairs land inside the range too.
        builder.AddChar(static_cast<ImWchar>(kIconCodepoints[index] + 1));
    }
    ImVector<ImWchar> ranges;
    builder.BuildRanges(&ranges);
    return ranges;
}

} // namespace

void applyTheme(ImGuiStyle& style) {
    const ThemeColors c;

    style.WindowRounding = 6.0F;
    style.ChildRounding = 4.0F;
    style.FrameRounding = 4.0F;
    style.PopupRounding = 6.0F;
    style.ScrollbarRounding = 6.0F;
    style.GrabRounding = 3.0F;
    style.TabRounding = 4.0F;
    style.WindowBorderSize = 1.0F;
    style.FrameBorderSize = 0.0F;
    style.PopupBorderSize = 1.0F;
    style.TabBarBorderSize = 1.0F;
    style.WindowPadding = ImVec2{10.0F, 10.0F};
    style.FramePadding = ImVec2{8.0F, 4.0F};
    style.ItemSpacing = ImVec2{8.0F, 6.0F};
    style.ItemInnerSpacing = ImVec2{4.0F, 4.0F};
    style.IndentSpacing = 22.0F;
    style.ScrollbarSize = 12.0F;
    style.GrabMinSize = 10.0F;
    style.WindowTitleAlign = ImVec2{0.5F, 0.5F};

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = c.Text;
    colors[ImGuiCol_TextDisabled] = c.TextDisabled;
    colors[ImGuiCol_WindowBg] = c.Background;
    colors[ImGuiCol_ChildBg] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};
    colors[ImGuiCol_PopupBg] = ImVec4{c.Background.x, c.Background.y, c.Background.z, 0.96F};
    colors[ImGuiCol_Border] = c.Border;
    colors[ImGuiCol_BorderShadow] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};
    colors[ImGuiCol_FrameBg] = c.Frame;
    colors[ImGuiCol_FrameBgHovered] = c.FrameHover;
    colors[ImGuiCol_FrameBgActive] = c.FrameActive;
    colors[ImGuiCol_TitleBg] = ImVec4{0.149F, 0.157F, 0.173F, 1.0F};       // #26282C
    colors[ImGuiCol_TitleBgActive] = ImVec4{0.149F, 0.157F, 0.173F, 1.0F}; // #26282C
    colors[ImGuiCol_TitleBgCollapsed] = ImVec4{0.149F, 0.157F, 0.173F, 1.0F};
    colors[ImGuiCol_MenuBarBg] = c.Background;
    colors[ImGuiCol_ScrollbarBg] = c.Background;
    colors[ImGuiCol_ScrollbarGrab] = c.Separator;
    colors[ImGuiCol_ScrollbarGrabHovered] = c.FrameHover;
    colors[ImGuiCol_ScrollbarGrabActive] = c.FrameActive;
    colors[ImGuiCol_CheckMark] = c.Accent;
    colors[ImGuiCol_SliderGrab] = c.Accent;
    colors[ImGuiCol_SliderGrabActive] = c.Accent;
    colors[ImGuiCol_Button] = c.Button;
    colors[ImGuiCol_ButtonHovered] = c.ButtonHover;
    colors[ImGuiCol_ButtonActive] = ImVec4{c.Accent.x, c.Accent.y, c.Accent.z, 0.25F};
    colors[ImGuiCol_Header] = c.Header;
    colors[ImGuiCol_HeaderHovered] = c.HeaderHover;
    colors[ImGuiCol_HeaderActive] = ImVec4{c.Accent.x, c.Accent.y, c.Accent.z, 0.20F};
    colors[ImGuiCol_Separator] = c.Separator;
    colors[ImGuiCol_SeparatorHovered] = c.FrameHover;
    colors[ImGuiCol_SeparatorActive] = c.FrameActive;
    colors[ImGuiCol_ResizeGrip] = ImVec4{c.Separator.x, c.Separator.y, c.Separator.z, 0.25F};
    colors[ImGuiCol_ResizeGripHovered] = c.FrameHover;
    colors[ImGuiCol_ResizeGripActive] = c.Accent;
    colors[ImGuiCol_Tab] = c.Panel;
    colors[ImGuiCol_TabHovered] = c.HeaderHover;
    colors[ImGuiCol_TabSelected] = ImVec4{c.Background.x, c.Background.y, c.Background.z, 1.0F};
    colors[ImGuiCol_TabDimmed] = c.Panel;
    colors[ImGuiCol_TabDimmedSelected] = c.Background;
    colors[ImGuiCol_PlotLines] = c.Accent;
    colors[ImGuiCol_PlotLinesHovered] = c.Accent;
    colors[ImGuiCol_PlotHistogram] = c.Accent;
    colors[ImGuiCol_PlotHistogramHovered] = c.Accent;
    colors[ImGuiCol_TableHeaderBg] = ImVec4{0.161F, 0.169F, 0.184F, 1.0F}; // #292B2F
    colors[ImGuiCol_TableBorderStrong] = c.Border;
    colors[ImGuiCol_TableBorderLight] = ImVec4{0.184F, 0.193F, 0.212F, 1.0F}; // #2F3136
    colors[ImGuiCol_TableRowBg] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};
    colors[ImGuiCol_TableRowBgAlt] = ImVec4{1.0F, 1.0F, 1.0F, 0.02F};
    colors[ImGuiCol_TextSelectedBg] = ImVec4{c.Accent.x, c.Accent.y, c.Accent.z, 0.35F};
    colors[ImGuiCol_DragDropTarget] = c.Accent;
    colors[ImGuiCol_NavCursor] = c.Accent;
    colors[ImGuiCol_NavWindowingHighlight] = ImVec4{1.0F, 1.0F, 1.0F, 0.70F};
    colors[ImGuiCol_NavWindowingDimBg] = ImVec4{0.8F, 0.8F, 0.8F, 0.20F};
    colors[ImGuiCol_ModalWindowDimBg] = ImVec4{0.8F, 0.8F, 0.8F, 0.35F};
}

const ImWchar* iconGlyphRange() {
    static const ImVector<ImWchar> ranges = buildIconRanges();
    return ranges.Data;
}

} // namespace mario::editor::ui