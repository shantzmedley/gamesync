#include "mario/editor/Viewport.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mario::editor {

FittedViewport fitViewport(const float availableWidth, const float availableHeight) {
    const float width = std::max(availableWidth, 1.0F);
    const float height = std::max(availableHeight, 1.0F);
    FittedViewport fitted{width, width / ViewAspect, 0.0F, 0.0F};
    if (fitted.height > height) {
        fitted.height = height;
        fitted.width = height * ViewAspect;
    }
    fitted.offsetX = (width - fitted.width) * 0.5F;
    fitted.offsetY = (height - fitted.height) * 0.5F;
    return fitted;
}

ScreenRect textureSourceRect(
    const std::array<core::Vec2, 4>& coordinates,
    const int sheetWidth,
    const int sheetHeight) {
    float minU = std::numeric_limits<float>::max();
    float maxU = std::numeric_limits<float>::lowest();
    float minV = std::numeric_limits<float>::max();
    float maxV = std::numeric_limits<float>::lowest();
    for (const auto coordinate : coordinates) {
        minU = std::min(minU, coordinate.x);
        maxU = std::max(maxU, coordinate.x);
        minV = std::min(minV, coordinate.y);
        maxV = std::max(maxV, coordinate.y);
    }
    const auto w = static_cast<float>(sheetWidth);
    const auto h = static_cast<float>(sheetHeight);
    return {minU * w, (1.0F - maxV) * h, (maxU - minU) * w, (maxV - minV) * h};
}

ViewportProjection::ViewportProjection(const float screenWidth, const float screenHeight)
    : screenWidth_(screenWidth),
      screenHeight_(screenHeight),
      scaleX_(screenWidth / WorldWidth),
      scaleY_(screenHeight / WorldHeight) {}

ScreenRect ViewportProjection::worldToScreen(
    const core::Vec2 position,
    const core::Vec2 size) const {
    return {
        (position.x - CameraPosition.x) * scaleX_,
        screenHeight_ - (position.y - CameraPosition.y + size.y) * scaleY_,
        size.x * scaleX_,
        size.y * scaleY_
    };
}

core::Vec2 ViewportProjection::screenToWorld(const float screenX, const float screenY) const {
    const float normalizedX = std::clamp(screenX / screenWidth_, 0.0F, 1.0F);
    const float normalizedY = std::clamp(screenY / screenHeight_, 0.0F, 1.0F);
    return {
        CameraPosition.x + normalizedX * WorldWidth,
        CameraPosition.y + (1.0F - normalizedY) * WorldHeight
    };
}

std::vector<ScreenLine> ViewportProjection::gridLines(const float gridSize) const {
    std::vector<ScreenLine> lines;
    if (gridSize <= 0.0F) {
        return lines;
    }
    const float firstX = std::floor(CameraPosition.x / gridSize) * gridSize;
    for (float worldX = firstX; worldX <= CameraPosition.x + WorldWidth; worldX += gridSize) {
        const float x = (worldX - CameraPosition.x) * scaleX_;
        lines.push_back({x, 0.0F, x, screenHeight_});
    }
    const float firstY = std::floor(CameraPosition.y / gridSize) * gridSize;
    for (float worldY = firstY; worldY <= CameraPosition.y + WorldHeight; worldY += gridSize) {
        const float y = screenHeight_ - (worldY - CameraPosition.y) * scaleY_;
        lines.push_back({0.0F, y, screenWidth_, y});
    }
    return lines;
}

} // namespace mario::editor
