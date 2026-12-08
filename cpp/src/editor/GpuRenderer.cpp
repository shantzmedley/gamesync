#include "GpuRenderer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

namespace mario::editor {
namespace {

[[noreturn]] void gpuFailure(const std::string& operation) {
    throw std::runtime_error(operation + ": " + SDL_GetError());
}

std::vector<Uint8> readBinaryFile(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) { throw std::runtime_error("Unable to open shader " + file.string()); }
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

SDL_GPUSampler* createSampler(SDL_GPUDevice* device, const SDL_GPUFilter filter) {
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = filter;
    info.mag_filter = filter;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    SDL_GPUSampler* sampler = SDL_CreateGPUSampler(device, &info);
    if (sampler == nullptr) { gpuFailure("SDL_CreateGPUSampler failed"); }
    return sampler;
}

template <typename Vertex>
void uploadVertices(SDL_GPUDevice* device, SDL_GPUCopyPass* pass, SDL_GPUTransferBuffer* transfer,
                    SDL_GPUBuffer* buffer, const std::vector<Vertex>& vertices) {
    if (vertices.empty()) { return; }
    const auto bytes = static_cast<Uint32>(vertices.size() * sizeof(Vertex));
    void* mapped = SDL_MapGPUTransferBuffer(device, transfer, true);
    if (mapped == nullptr) { gpuFailure("SDL_MapGPUTransferBuffer failed"); }
    std::memcpy(mapped, vertices.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device, transfer);

    SDL_GPUTransferBufferLocation source{};
    source.transfer_buffer = transfer;
    SDL_GPUBufferRegion destination{};
    destination.buffer = buffer;
    destination.size = bytes;
    SDL_UploadToGPUBuffer(pass, &source, &destination, true);
}

} // namespace

GpuRenderer::GpuRenderer(SDL_GPUDevice* device, const std::filesystem::path& shaderDirectory,
                         const std::filesystem::path& spriteSheet)
    : device_(device) {
    SDL_GPUShader* spriteVertex = nullptr;
    SDL_GPUShader* spriteFragment = nullptr;
    SDL_GPUShader* colorVertex = nullptr;
    SDL_GPUShader* colorFragment = nullptr;
    const auto releaseShaders = [&] {
        for (SDL_GPUShader* shader : {spriteVertex, spriteFragment, colorVertex, colorFragment}) {
            if (shader != nullptr) { SDL_ReleaseGPUShader(device_, shader); }
        }
    };
    try {
        const SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(device_);
        if ((formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0) {
            shaderFormat_ = SDL_GPU_SHADERFORMAT_SPIRV;
        } else if ((formats & SDL_GPU_SHADERFORMAT_DXIL) != 0) {
            shaderFormat_ = SDL_GPU_SHADERFORMAT_DXIL;
        } else {
            throw std::runtime_error("The GPU device accepts neither SPIR-V nor DXIL shaders");
        }
        if (!SDL_GPUTextureSupportsFormat(device_, depthFormat_, SDL_GPU_TEXTURETYPE_2D,
                                          SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
            depthFormat_ = SDL_GPU_TEXTUREFORMAT_D24_UNORM;
        }

        spriteVertex = loadShader(shaderDirectory, "sprite.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
        spriteFragment = loadShader(shaderDirectory, "sprite.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
        colorVertex = loadShader(shaderDirectory, "color.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
        colorFragment = loadShader(shaderDirectory, "color.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);

        spritePipeline_ = createPipeline(spriteVertex, spriteFragment, true, SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, false);
        meshPipeline_ = createPipeline(colorVertex, colorFragment, false, SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, true);
        linePipeline_ = createPipeline(colorVertex, colorFragment, false, SDL_GPU_PRIMITIVETYPE_LINELIST, false);
        releaseShaders();
        spriteVertex = spriteFragment = colorVertex = colorFragment = nullptr;

        nearestSampler_ = createSampler(device_, SDL_GPU_FILTER_NEAREST);
        linearSampler_ = createSampler(device_, SDL_GPU_FILTER_LINEAR);
        loadSpriteSheet(spriteSheet);
        spriteSheetBinding_.texture = spriteSheet_;
        spriteSheetBinding_.sampler = nearestSampler_;
        targetBinding_.sampler = linearSampler_;
        ensureTarget();
    } catch (...) {
        releaseShaders();
        release();
        throw;
    }
}

GpuRenderer::~GpuRenderer() { release(); }

void GpuRenderer::release() noexcept {
    for (SDL_GPUGraphicsPipeline** pipeline : {&spritePipeline_, &meshPipeline_, &linePipeline_}) {
        if (*pipeline != nullptr) {
            SDL_ReleaseGPUGraphicsPipeline(device_, *pipeline);
            *pipeline = nullptr;
        }
    }
    for (SDL_GPUSampler** sampler : {&nearestSampler_, &linearSampler_}) {
        if (*sampler != nullptr) {
            SDL_ReleaseGPUSampler(device_, *sampler);
            *sampler = nullptr;
        }
    }
    for (SDL_GPUTexture** texture : {&spriteSheet_, &colorTarget_, &depthTarget_}) {
        if (*texture != nullptr) {
            SDL_ReleaseGPUTexture(device_, *texture);
            *texture = nullptr;
        }
    }
    for (auto& [path, spriteTexture] : additionalSpriteSheets_) {
        static_cast<void>(path);
        if (spriteTexture.texture != nullptr) { SDL_ReleaseGPUTexture(device_, spriteTexture.texture); }
    }
    additionalSpriteSheets_.clear();
    for (SDL_GPUBuffer** buffer : {&spriteBuffer_, &colorBuffer_}) {
        if (*buffer != nullptr) {
            SDL_ReleaseGPUBuffer(device_, *buffer);
            *buffer = nullptr;
        }
    }
    for (SDL_GPUTransferBuffer** transfer : {&spriteTransfer_, &colorTransfer_}) {
        if (*transfer != nullptr) {
            SDL_ReleaseGPUTransferBuffer(device_, *transfer);
            *transfer = nullptr;
        }
    }
}

SDL_GPUShader* GpuRenderer::loadShader(const std::filesystem::path& directory, const char* name,
                                       const SDL_GPUShaderStage stage, const std::uint32_t samplerCount,
                                       const std::uint32_t uniformBufferCount) const {
    const auto file =
        directory / (std::string(name) + (shaderFormat_ == SDL_GPU_SHADERFORMAT_SPIRV ? ".spv" : ".dxil"));
    const auto code = readBinaryFile(file);
    SDL_GPUShaderCreateInfo info{};
    info.code_size = code.size();
    info.code = code.data();
    info.entrypoint = "main";
    info.format = shaderFormat_;
    info.stage = stage;
    info.num_samplers = samplerCount;
    info.num_uniform_buffers = uniformBufferCount;
    SDL_GPUShader* shader = SDL_CreateGPUShader(device_, &info);
    if (shader == nullptr) { gpuFailure("SDL_CreateGPUShader failed for " + file.string()); }
    return shader;
}

SDL_GPUGraphicsPipeline* GpuRenderer::createPipeline(SDL_GPUShader* vertex, SDL_GPUShader* fragment,
                                                     const bool spriteLayout, const SDL_GPUPrimitiveType primitive,
                                                     const bool depthWrite) const {
    SDL_GPUVertexBufferDescription bufferDescription{};
    bufferDescription.slot = 0;
    bufferDescription.pitch =
        static_cast<Uint32>(spriteLayout ? sizeof(render::SpriteVertex) : sizeof(render::ColorVertex));
    bufferDescription.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

    SDL_GPUVertexAttribute attributes[3]{};
    Uint32 attributeCount = 0;
    const auto addAttribute = [&](const SDL_GPUVertexElementFormat format, const std::size_t offset) {
        attributes[attributeCount].location = attributeCount;
        attributes[attributeCount].buffer_slot = 0;
        attributes[attributeCount].format = format;
        attributes[attributeCount].offset = static_cast<Uint32>(offset);
        ++attributeCount;
    };
    if (spriteLayout) {
        addAttribute(SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(render::SpriteVertex, position));
        addAttribute(SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(render::SpriteVertex, texCoord));
        addAttribute(SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(render::SpriteVertex, color));
    } else {
        addAttribute(SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(render::ColorVertex, position));
        addAttribute(SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(render::ColorVertex, color));
    }

    SDL_GPUColorTargetDescription colorTarget{};
    colorTarget.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    colorTarget.blend_state.enable_blend = true;
    colorTarget.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    colorTarget.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colorTarget.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    colorTarget.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    colorTarget.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colorTarget.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vertex;
    info.fragment_shader = fragment;
    info.vertex_input_state.vertex_buffer_descriptions = &bufferDescription;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = attributeCount;
    info.primitive_type = primitive;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.rasterizer_state.enable_depth_clip = true;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = depthWrite;
    info.target_info.color_target_descriptions = &colorTarget;
    info.target_info.num_color_targets = 1;
    info.target_info.depth_stencil_format = depthFormat_;
    info.target_info.has_depth_stencil_target = true;

    SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (pipeline == nullptr) { gpuFailure("SDL_CreateGPUGraphicsPipeline failed"); }
    return pipeline;
}

void GpuRenderer::loadSpriteSheet(const std::filesystem::path& file) {
    spriteSheetPath_ = file.lexically_normal();
    spriteSheet_ = loadTexture(file, spriteSheetWidth_, spriteSheetHeight_);
    spriteSheetBinding_.texture = spriteSheet_;
    spriteSheetBinding_.sampler = nearestSampler_;
}

SDL_GPUTexture* GpuRenderer::loadTexture(const std::filesystem::path& file, int& width, int& height) {
    int channels = 0;
    stbi_uc* pixels = stbi_load(file.string().c_str(), &width, &height, &channels, 4);
    if (pixels == nullptr) {
        throw std::runtime_error("Unable to load image " + file.string() + ": " + stbi_failure_reason());
    }
    const auto freePixels = [](stbi_uc* data) { stbi_image_free(data); };
    const std::unique_ptr<stbi_uc, decltype(freePixels)> ownedPixels(pixels, freePixels);
    const auto bytes = static_cast<Uint32>(width) * static_cast<Uint32>(height) * 4U;

    SDL_GPUTextureCreateInfo textureInfo{};
    textureInfo.type = SDL_GPU_TEXTURETYPE_2D;
    textureInfo.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    textureInfo.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    textureInfo.width = static_cast<Uint32>(width);
    textureInfo.height = static_cast<Uint32>(height);
    textureInfo.layer_count_or_depth = 1;
    textureInfo.num_levels = 1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(device_, &textureInfo);
    if (texture == nullptr) { gpuFailure("SDL_CreateGPUTexture for " + file.string() + " failed"); }

    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = bytes;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device_, &transferInfo);
    if (transfer == nullptr) {
        SDL_ReleaseGPUTexture(device_, texture);
        gpuFailure("SDL_CreateGPUTransferBuffer for " + file.string() + " failed");
    }
    void* mapped = SDL_MapGPUTransferBuffer(device_, transfer, false);
    if (mapped == nullptr) {
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        SDL_ReleaseGPUTexture(device_, texture);
        gpuFailure("SDL_MapGPUTransferBuffer for " + file.string() + " failed");
    }
    std::memcpy(mapped, pixels, bytes);
    SDL_UnmapGPUTransferBuffer(device_, transfer);

    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device_);
    if (commands == nullptr) {
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        SDL_ReleaseGPUTexture(device_, texture);
        gpuFailure("SDL_AcquireGPUCommandBuffer failed while loading " + file.string());
    }
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = transfer;
    SDL_GPUTextureRegion destination{};
    destination.texture = texture;
    destination.w = static_cast<Uint32>(width);
    destination.h = static_cast<Uint32>(height);
    destination.d = 1;
    SDL_UploadToGPUTexture(pass, &source, &destination, false);
    SDL_EndGPUCopyPass(pass);
    const bool submitted = SDL_SubmitGPUCommandBuffer(commands);
    SDL_ReleaseGPUTransferBuffer(device_, transfer);
    if (!submitted) {
        SDL_ReleaseGPUTexture(device_, texture);
        gpuFailure("Uploading sprite texture " + file.string() + " failed");
    }
    return texture;
}

void GpuRenderer::ensureSpriteTexture(const std::filesystem::path& file) {
    if (file.empty()) { return; }
    const auto normalized = file.lexically_normal();
    if (normalized == spriteSheetPath_ || additionalSpriteSheets_.contains(normalized)) { return; }
    SpriteTexture texture;
    texture.texture = loadTexture(normalized, texture.width, texture.height);
    texture.binding.texture = texture.texture;
    texture.binding.sampler = nearestSampler_;
    additionalSpriteSheets_.emplace(normalized, texture);
}

void GpuRenderer::setTargetSize(const int width, const int height) {
    requestedWidth_ = std::max(width, 1);
    requestedHeight_ = std::max(height, 1);
}

void GpuRenderer::ensureTarget() {
    if (colorTarget_ != nullptr && targetWidth_ == requestedWidth_ && targetHeight_ == requestedHeight_) { return; }
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.width = static_cast<Uint32>(requestedWidth_);
    info.height = static_cast<Uint32>(requestedHeight_);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;

    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTexture* color = SDL_CreateGPUTexture(device_, &info);
    if (color == nullptr) { gpuFailure("SDL_CreateGPUTexture for the scene view failed"); }
    info.format = depthFormat_;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    SDL_GPUTexture* depth = SDL_CreateGPUTexture(device_, &info);
    if (depth == nullptr) {
        SDL_ReleaseGPUTexture(device_, color);
        gpuFailure("SDL_CreateGPUTexture for the scene depth buffer failed");
    }

    if (colorTarget_ != nullptr) { SDL_ReleaseGPUTexture(device_, colorTarget_); }
    if (depthTarget_ != nullptr) { SDL_ReleaseGPUTexture(device_, depthTarget_); }
    colorTarget_ = color;
    depthTarget_ = depth;
    targetBinding_.texture = colorTarget_;
    targetWidth_ = requestedWidth_;
    targetHeight_ = requestedHeight_;
}

void GpuRenderer::ensureVertexCapacity(SDL_GPUBuffer*& buffer, SDL_GPUTransferBuffer*& transfer,
                                       std::uint32_t& capacity, const std::uint32_t required) {
    if (required <= capacity) { return; }
    const std::uint32_t size = std::max(required, std::max(capacity * 2U, 64U * 1024U));
    SDL_GPUBufferCreateInfo bufferInfo{};
    bufferInfo.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bufferInfo.size = size;
    SDL_GPUBuffer* newBuffer = SDL_CreateGPUBuffer(device_, &bufferInfo);
    if (newBuffer == nullptr) { gpuFailure("SDL_CreateGPUBuffer failed"); }
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = size;
    SDL_GPUTransferBuffer* newTransfer = SDL_CreateGPUTransferBuffer(device_, &transferInfo);
    if (newTransfer == nullptr) {
        SDL_ReleaseGPUBuffer(device_, newBuffer);
        gpuFailure("SDL_CreateGPUTransferBuffer failed");
    }
    if (buffer != nullptr) { SDL_ReleaseGPUBuffer(device_, buffer); }
    if (transfer != nullptr) { SDL_ReleaseGPUTransferBuffer(device_, transfer); }
    buffer = newBuffer;
    transfer = newTransfer;
    capacity = size;
}

void GpuRenderer::extendBatch(const BatchKind kind, const std::uint32_t first, const std::uint32_t count,
                              const std::filesystem::path& texturePath) {
    if (!batches_.empty() && batches_.back().kind == kind && batches_.back().texturePath == texturePath) {
        batches_.back().count += count;
    } else {
        batches_.push_back({kind, first, count, texturePath});
    }
}

void GpuRenderer::beginScene(const render::SceneCamera& camera) {
    camera_ = camera;
    spriteVertices_.clear();
    colorVertices_.clear();
    batches_.clear();
    scenePending_ = false;
}

void GpuRenderer::drawSprite(const render::SpriteDraw& sprite) {
    const auto texturePath =
        sprite.texturePath.empty() ? std::filesystem::path{} : sprite.texturePath.lexically_normal();
    ensureSpriteTexture(texturePath);
    const auto first = static_cast<std::uint32_t>(spriteVertices_.size());
    render::appendSprite(sprite, spriteVertices_);
    extendBatch(BatchKind::Sprites, first, static_cast<std::uint32_t>(spriteVertices_.size()) - first, texturePath);
}

void GpuRenderer::drawMesh(const render::MeshDraw& mesh) {
    const auto first = static_cast<std::uint32_t>(colorVertices_.size());
    render::appendMesh(mesh, colorVertices_);
    extendBatch(BatchKind::Meshes, first, static_cast<std::uint32_t>(colorVertices_.size()) - first);
}

void GpuRenderer::drawLine(const render::LineDraw& line) {
    const auto first = static_cast<std::uint32_t>(colorVertices_.size());
    render::appendLine(line, colorVertices_);
    extendBatch(BatchKind::Lines, first, static_cast<std::uint32_t>(colorVertices_.size()) - first);
}

void GpuRenderer::endScene() { scenePending_ = true; }

void GpuRenderer::flush(SDL_GPUCommandBuffer* commands) {
    if (!scenePending_) { return; }
    scenePending_ = false;
    ensureTarget();
    ensureVertexCapacity(spriteBuffer_, spriteTransfer_, spriteCapacity_,
                         static_cast<std::uint32_t>(spriteVertices_.size() * sizeof(render::SpriteVertex)));
    ensureVertexCapacity(colorBuffer_, colorTransfer_, colorCapacity_,
                         static_cast<std::uint32_t>(colorVertices_.size() * sizeof(render::ColorVertex)));

    if (!spriteVertices_.empty() || !colorVertices_.empty()) {
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
        uploadVertices(device_, copy, spriteTransfer_, spriteBuffer_, spriteVertices_);
        uploadVertices(device_, copy, colorTransfer_, colorBuffer_, colorVertices_);
        SDL_EndGPUCopyPass(copy);
    }

    SDL_GPUColorTargetInfo color{};
    color.texture = colorTarget_;
    color.clear_color = {camera_.clearColor.r, camera_.clearColor.g, camera_.clearColor.b, camera_.clearColor.a};
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    color.cycle = true;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depthTarget_;
    depth.clear_depth = 1.0F;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.cycle = true;

    SDL_PushGPUVertexUniformData(commands, 0, camera_.viewProjection.m.data(), sizeof(camera_.viewProjection.m));
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth);
    for (const auto& batch : batches_) {
        SDL_GPUBufferBinding vertexBinding{};
        if (batch.kind == BatchKind::Sprites) {
            SDL_BindGPUGraphicsPipeline(pass, spritePipeline_);
            vertexBinding.buffer = spriteBuffer_;
            const auto binding = batch.texturePath.empty() || batch.texturePath == spriteSheetPath_
                                     ? &spriteSheetBinding_
                                     : &additionalSpriteSheets_.at(batch.texturePath).binding;
            SDL_BindGPUFragmentSamplers(pass, 0, binding, 1);
        } else {
            SDL_BindGPUGraphicsPipeline(pass, batch.kind == BatchKind::Meshes ? meshPipeline_ : linePipeline_);
            vertexBinding.buffer = colorBuffer_;
        }
        SDL_BindGPUVertexBuffers(pass, 0, &vertexBinding, 1);
        SDL_DrawGPUPrimitives(pass, batch.count, 1, batch.first, 0);
    }
    SDL_EndGPURenderPass(pass);
}

const SDL_GPUTextureSamplerBinding* GpuRenderer::targetBinding() const noexcept { return &targetBinding_; }

const SDL_GPUTextureSamplerBinding* GpuRenderer::spriteSheetBinding() const noexcept { return &spriteSheetBinding_; }

const SDL_GPUTextureSamplerBinding* GpuRenderer::spriteTextureBinding(const std::filesystem::path& file) {
    const auto normalized = file.lexically_normal();
    if (normalized.empty() || normalized == spriteSheetPath_) { return &spriteSheetBinding_; }
    ensureSpriteTexture(normalized);
    return &additionalSpriteSheets_.at(normalized).binding;
}

int GpuRenderer::spriteSheetWidth() const noexcept { return spriteSheetWidth_; }

int GpuRenderer::spriteSheetHeight() const noexcept { return spriteSheetHeight_; }

} // namespace mario::editor
