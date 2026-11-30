#pragma once

#include <array>
#include <vector>

#include "mario/core/World.hpp"

namespace mario::editor {

inline constexpr float WorldWidth = 1280.0F;
inline constexpr float WorldHeight = 672.0F;
inline constexpr float ViewAspect = 16.0F / 9.0F;
inline constexpr core::Vec2 CameraPosition{-250.0F, 0.0F};

struct ScreenRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct ScreenLine {
    float x1 = 0.0F;
    float y1 = 0.0F;
    float x2 = 0.0F;
    float y2 = 0.0F;
};

struct FittedViewport {
    float width = 1.0F;
    float height = 1.0F;
    float offsetX = 0.0F;
    float offsetY = 0.0F;
};

// Largest 16:9 area that fits in the available space, centered.
[[nodiscard]] FittedViewport fitViewport(float availableWidth, float availableHeight);

// Pixel rectangle in a sprite sheet covered by UV coordinates (V points up).
[[nodiscard]] ScreenRect textureSourceRect(const std::array<core::Vec2, 4>& coordinates, int sheetWidth,
                                           int sheetHeight);

// Maps the Y-up world (camera at CameraPosition, WorldWidth x WorldHeight
// visible) onto a Y-down screen of the given pixel size.
class ViewportProjection {
public:
    ViewportProjection(float screenWidth, float screenHeight);

    [[nodiscard]] ScreenRect worldToScreen(core::Vec2 position, core::Vec2 size) const;
    [[nodiscard]] core::Vec2 screenToWorld(float screenX, float screenY) const;
    [[nodiscard]] std::vector<ScreenLine> gridLines(float gridSize) const;

private:
    float screenWidth_;
    float screenHeight_;
    float scaleX_;
    float scaleY_;
};

} // namespace mario::editor
