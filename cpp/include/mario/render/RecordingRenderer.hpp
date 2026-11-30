#pragma once

#include <vector>

#include "mario/render/IRenderer.hpp"

namespace mario::render {

// Test double that records every call instead of drawing.
class RecordingRenderer final : public IRenderer {
public:
    enum class Command {
        Begin,
        Sprite,
        Mesh,
        Line,
        End
    };

    void beginScene(const SceneCamera& camera) override {
        cameras.push_back(camera);
        commands.push_back(Command::Begin);
    }

    void drawSprite(const SpriteDraw& sprite) override {
        sprites.push_back(sprite);
        commands.push_back(Command::Sprite);
    }

    void drawMesh(const MeshDraw& mesh) override {
        meshes.push_back(mesh);
        commands.push_back(Command::Mesh);
    }

    void drawLine(const LineDraw& line) override {
        lines.push_back(line);
        commands.push_back(Command::Line);
    }

    void endScene() override {
        commands.push_back(Command::End);
    }

    void clear() {
        cameras.clear();
        sprites.clear();
        meshes.clear();
        lines.clear();
        commands.clear();
    }

    std::vector<SceneCamera> cameras;
    std::vector<SpriteDraw> sprites;
    std::vector<MeshDraw> meshes;
    std::vector<LineDraw> lines;
    // Every call in order, for draw-order assertions.
    std::vector<Command> commands;
};

} // namespace mario::render
