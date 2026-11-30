#include "mario/editor/ui/Widgets.hpp"

#include <imgui.h>

#include <cstdio>
#include <string>

#include "mario/editor/ui/Theme.hpp"

namespace mario::editor::ui {
namespace {

void accentRule(float width) {
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const float height = ImGui::GetTextLineHeightWithSpacing() * 0.12F + 2.0F;
    ImGui::GetWindowDrawList()->AddRectFilled(min, ImVec2{min.x + width, min.y + height},
                                              ImGui::ColorConvertFloat4ToU32(ThemeColors::Accent));
    ImGui::Dummy(ImVec2{width, height});
}

} // namespace

void panelHeader(const char* title) {
    ImGui::TextUnformatted(title);
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 min = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(min, ImVec2{min.x + width, min.y + 2.0F},
                                              ImGui::ColorConvertFloat4ToU32(ThemeColors::Accent));
    ImGui::Dummy(ImVec2{width, 2.0F});
    ImGui::Spacing();
}

void sectionHeader(const char* icon, const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Text, ThemeColors::Text);
    ImGui::Text("%s %s", icon, label);
    ImGui::PopStyleColor();
    accentRule(ImGui::CalcTextSize(label).x);
}

void propertyRow(const char* label, const std::function<void()>& control) {
    // Fixed label gutter keeps every control column aligned down the panel.
    constexpr float GutterWidth = 96.0F;
    ImGui::TextUnformatted(label);
    ImGui::SameLine(GutterWidth);
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x);
    control();
    ImGui::PopItemWidth();
}

bool toolbarButton(const char* icon, const char* label, bool enabled, const char* tooltip) {
    if (!enabled) { ImGui::BeginDisabled(); }
    const std::string text = std::string{icon} + " " + label;
    const bool clicked = ImGui::Button(text.c_str());
    if (tooltip != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", tooltip);
    }
    if (!enabled) { ImGui::EndDisabled(); }
    return clicked;
}

bool iconButton(const char* icon, const char* id, bool enabled, const char* tooltip) {
    ImGui::PushID(id);
    if (!enabled) { ImGui::BeginDisabled(); }
    const bool clicked = ImGui::Button(icon);
    if (tooltip != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", tooltip);
    }
    if (!enabled) { ImGui::EndDisabled(); }
    ImGui::PopID();
    return clicked;
}

void statusPill(const char* icon, const char* text, const ImVec4& tint) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float padding = style.FramePadding.y;
    const float iconToTextGap = style.ItemInnerSpacing.x;
    const ImVec2 iconSize = ImGui::CalcTextSize(icon);
    const ImVec2 textSize = ImGui::CalcTextSize(text);
    const float innerWidth = iconSize.x + iconToTextGap + textSize.x;
    const float width = innerWidth + padding * 2.0F;
    const float height = textSize.y + padding * 2.0F;

    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max{min.x + width, min.y + height};
    const ImU32 background = ImGui::ColorConvertFloat4ToU32(ImVec4{tint.x, tint.y, tint.z, 0.16F});
    const float rounding = height * 0.5F;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(min, max, background, rounding);
    const float textBaselineY = min.y + (height - textSize.y) * 0.5F;
    const ImVec2 iconPos{min.x + padding, min.y + (height - iconSize.y) * 0.5F};
    const ImVec2 textPos{min.x + padding + iconSize.x + iconToTextGap, textBaselineY};
    drawList->AddText(iconPos, ImGui::ColorConvertFloat4ToU32(tint), icon);
    drawList->AddText(textPos, ImGui::ColorConvertFloat4ToU32(ThemeColors::Text), text);

    // Reserve exactly the pill rect as the item; SameLine-chains by caller.
    ImGui::Dummy(ImVec2{width, height});
}

void statusPillError(const char* icon, const char* text) { statusPill(icon, text, ThemeColors::AccentDanger); }

std::optional<std::size_t> tileGrid(const char* gridId, ImTextureID sheetTexture, int sheetWidth, int sheetHeight,
                                    std::size_t tileCount, int tilesPerRow, std::optional<std::size_t> highlighted,
                                    float buttonSize) {
    std::optional<std::size_t> clickedTile;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float panelRight = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    ImGui::PushID(gridId);
    for (std::size_t index = 0; index < tileCount; ++index) {
        const int column = static_cast<int>(index % static_cast<std::size_t>(tilesPerRow));
        const int row = static_cast<int>(index / static_cast<std::size_t>(tilesPerRow));
        const ImVec2 uv0{static_cast<float>(column * 16) / static_cast<float>(sheetWidth),
                         static_cast<float>(row * 16) / static_cast<float>(sheetHeight)};
        const ImVec2 uv1{static_cast<float>((column + 1) * 16) / static_cast<float>(sheetWidth),
                         static_cast<float>((row + 1) * 16) / static_cast<float>(sheetHeight)};

        ImGui::PushID(static_cast<int>(index));
        const bool isSelected = highlighted == index;
        if (isSelected) { ImGui::PushStyleColor(ImGuiCol_Button, ThemeColors::Accent); }
        if (ImGui::ImageButton("tile", sheetTexture, ImVec2{buttonSize, buttonSize}, uv0, uv1)) { clickedTile = index; }
        if (isSelected) { ImGui::PopStyleColor(); }
        ImGui::PopID();

        const float nextRight = ImGui::GetItemRectMax().x + spacing + buttonSize;
        if (index + 1 < tileCount && nextRight < panelRight) { ImGui::SameLine(); }
    }
    ImGui::PopID();
    return clickedTile;
}

void hint(const char* text) { ImGui::TextDisabled("%s", text); }

} // namespace mario::editor::ui