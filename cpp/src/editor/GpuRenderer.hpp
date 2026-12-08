#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <vector>

#include <SDL3/SDL.h>

#include "mario/render/Geometry.hpp"
#include "mario/render/IRenderer.hpp"

namespace mario::editor {

// SDL3 GPU implementation of IRenderer. Draw calls are collected between
// beginScene and endScene, then drawn into an offscreen color target by
// flush(). The target is shown in the UI through targetBinding().
class GpuRenderer final : public render::IRenderer {
public:
    GpuRenderer(SDL_GPUDevice* device, const std::filesystem::path& shaderDirectory,
                const std::filesystem::path& spriteSheet);
    ~GpuRenderer() override;

    GpuRenderer(const GpuRenderer&) = delete;
    GpuRenderer& operator=(const GpuRenderer&) = delete;

    // Size in pixels of the offscreen target used by the next flush.
    void setTargetSize(int width, int height);

    void beginScene(const render::SceneCamera& camera) override;
    void drawSprite(const render::SpriteDraw& sprite) override;
    void drawMesh(const render::MeshDraw& mesh) override;
    void drawLine(const render::LineDraw& line) override;
    void endScene() override;

    // Uploads and draws the collected scene. Does nothing when no scene was
    // submitted since the last flush.
    void flush(SDL_GPUCommandBuffer* commands);

    // Stable pointers, usable as ImGui texture IDs with the SDL GPU backend.
    [[nodiscard]] const SDL_GPUTextureSamplerBinding* targetBinding() const noexcept;
    [[nodiscard]] const SDL_GPUTextureSamplerBinding* spriteSheetBinding() const noexcept;
    [[nodiscard]] const SDL_GPUTextureSamplerBinding* spriteTextureBinding(const std::filesystem::path& file);
    [[nodiscard]] int spriteSheetWidth() const noexcept;
    [[nodiscard]] int spriteSheetHeight() const noexcept;

private:
    enum class BatchKind { Sprites, Meshes, Lines };

    struct Batch {
        BatchKind kind = BatchKind::Sprites;
        std::uint32_t first = 0;
        std::uint32_t count = 0;
        std::filesystem::path texturePath;
    };

    struct SpriteTexture {
        SDL_GPUTexture* texture = nullptr;
        SDL_GPUTextureSamplerBinding binding{};
        int width = 0;
        int height = 0;
    };

    void release() noexcept;
    SDL_GPUShader* loadShader(const std::filesystem::path& directory, const char* name, SDL_GPUShaderStage stage,
                              std::uint32_t samplerCount, std::uint32_t uniformBufferCount) const;
    SDL_GPUGraphicsPipeline* createPipeline(SDL_GPUShader* vertex, SDL_GPUShader* fragment, bool spriteLayout,
                                            SDL_GPUPrimitiveType primitive, bool depthWrite) const;
    void loadSpriteSheet(const std::filesystem::path& file);
    SDL_GPUTexture* loadTexture(const std::filesystem::path& file, int& width, int& height);
    void ensureSpriteTexture(const std::filesystem::path& file);
    void ensureTarget();
    void ensureVertexCapacity(SDL_GPUBuffer*& buffer, SDL_GPUTransferBuffer*& transfer, std::uint32_t& capacity,
                              std::uint32_t required);
    void extendBatch(BatchKind kind, std::uint32_t first, std::uint32_t count,
                     const std::filesystem::path& texturePath = {});

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUShaderFormat shaderFormat_ = SDL_GPU_SHADERFORMAT_INVALID;
    SDL_GPUTextureFormat depthFormat_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;

    SDL_GPUGraphicsPipeline* spritePipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* meshPipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* linePipeline_ = nullptr;
    SDL_GPUSampler* nearestSampler_ = nullptr;
    SDL_GPUSampler* linearSampler_ = nullptr;
    SDL_GPUTexture* spriteSheet_ = nullptr;
    std::filesystem::path spriteSheetPath_;
    std::map<std::filesystem::path, SpriteTexture> additionalSpriteSheets_;
    SDL_GPUTexture* colorTarget_ = nullptr;
    SDL_GPUTexture* depthTarget_ = nullptr;
    SDL_GPUBuffer* spriteBuffer_ = nullptr;
    SDL_GPUTransferBuffer* spriteTransfer_ = nullptr;
    SDL_GPUBuffer* colorBuffer_ = nullptr;
    SDL_GPUTransferBuffer* colorTransfer_ = nullptr;
    std::uint32_t spriteCapacity_ = 0;
    std::uint32_t colorCapacity_ = 0;

    SDL_GPUTextureSamplerBinding targetBinding_{};
    SDL_GPUTextureSamplerBinding spriteSheetBinding_{};
    int spriteSheetWidth_ = 0;
    int spriteSheetHeight_ = 0;
    int requestedWidth_ = 1;
    int requestedHeight_ = 1;
    int targetWidth_ = 0;
    int targetHeight_ = 0;

    render::SceneCamera camera_{};
    std::vector<render::SpriteVertex> spriteVertices_;
    std::vector<render::ColorVertex> colorVertices_;
    std::vector<Batch> batches_;
    bool scenePending_ = false;
};

} // namespace mario::editor
