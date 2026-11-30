#pragma once

#include <imgui.h>

#include <cstddef>
#include <functional>
#include <optional>

#include "mario/editor/ui/Icons.hpp"

namespace mario::editor::ui {

// Panel title row with a full-width accent strip underneath.
void panelHeader(const char* title);

// Icon + label in the section font with a short accent rule underneath.
void sectionHeader(const char* icon, const char* label);

// Label in a fixed left gutter with the control filling the remainder.
// Keeps rows aligned through the panel.
void propertyRow(const char* label, const std::function<void()>& control);

// Flat toolbar button with icon + label; returns true when clicked.
bool toolbarButton(const char* icon, const char* label, bool enabled, const char* tooltip = nullptr);

// Square icon-only button; returns true when clicked.
bool iconButton(const char* icon, const char* id, bool enabled, const char* tooltip = nullptr);

// Rounded status pill with icon + text in the small font; SameLine-friendly.
void statusPill(const char* icon, const char* text, const ImVec4& tint);
void statusPillError(const char* icon, const char* text);

// The spritesheet tile grid (palette + player tile), extracted from
// EditorApp so other tools can reuse it. Returns the clicked tile, if any.
[[nodiscard]] std::optional<std::size_t> tileGrid(const char* gridId, ImTextureID sheetTexture, int sheetWidth,
                                                  int sheetHeight, std::size_t tileCount, int tilesPerRow,
                                                  std::optional<std::size_t> highlighted, float buttonSize);

// Small helper-text line (repeated TextDisabled calls become this).
void hint(const char* text);

} // namespace mario::editor::ui