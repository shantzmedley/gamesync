#include "EditorApp.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>

#include "GpuRenderer.hpp"
#include "mario/core/World.hpp"
#include "mario/editor/EditorSession.hpp"
#include "mario/editor/Viewport.hpp"

namespace mario::editor {
namespace {

[[noreturn]] void sdlFailure(const std::string& operation) {
    throw std::runtime_error(operation + ": " + SDL_GetError());
}

ImTextureID textureId(const SDL_GPUTextureSamplerBinding* binding) {
    return static_cast<ImTextureID>(reinterpret_cast<std::intptr_t>(binding));
}

std::filesystem::path shaderDirectory() {
    if (const char* base = SDL_GetBasePath()) {
        const auto beside = std::filesystem::path{base} / "shaders";
        if (std::filesystem::exists(beside)) {
            return beside;
        }
    }
    return std::filesystem::path{MARIO_SHADER_DIR};
}

} // namespace

// SDL + ImGui shell. All editor behavior lives in EditorSession; this type only
// translates input to session calls and shows what the session draws.
struct EditorApp::Impl {
    Impl(std::unique_ptr<EditorSession> editorSession, EditorRunOptions options)
        : session(std::move(editorSession)),
          runOptions(std::move(options)) {}

    ~Impl() {
        shutdown();
    }

    int run() {
        try {
            initialize();
            loop();
            int exitCode = 0;
            if (session->levelLoaded() && runOptions.persistLevelOnExit &&
                !session->save("Saved level on exit")) {
                std::cerr << session->status() << '\n';
                exitCode = 1;
            }
            shutdown();
            return exitCode;
        } catch (const std::exception& error) {
            std::cerr << "Mario editor error: " << error.what() << '\n';
            shutdown();
            return 1;
        }
    }

    void createDevice() {
        const SDL_GPUShaderFormat formats =
            SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL;
        const char* debugSetting = SDL_getenv("MARIO_GPU_DEBUG");
        const bool debug = debugSetting != nullptr && debugSetting[0] == '1';
        // Vulkan is preferred; SDL_GPU_DRIVER overrides the choice.
        if (SDL_GetHint(SDL_HINT_GPU_DRIVER) == nullptr) {
            device = SDL_CreateGPUDevice(formats, debug, "vulkan");
        }
        if (device == nullptr) {
            device = SDL_CreateGPUDevice(formats, debug, nullptr);
        }
        if (device == nullptr) {
            sdlFailure("SDL_CreateGPUDevice failed");
        }
    }

    void initialize() {
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            sdlFailure("SDL_Init failed");
        }
        sdlInitialized = true;

        window = SDL_CreateWindow(
            runOptions.windowTitle.c_str(),
            1600,
            900,
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (window == nullptr) {
            sdlFailure("SDL_CreateWindow failed");
        }
        createDevice();
        if (!SDL_ClaimWindowForGPUDevice(device, window)) {
            sdlFailure("SDL_ClaimWindowForGPUDevice failed");
        }
        windowClaimed = true;
        SDL_SetGPUSwapchainParameters(
            device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        imguiContextCreated = true;
        auto& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        if (runOptions.persistImGuiLayout) {
            char* preferencePath = SDL_GetPrefPath("Mario", "Editor");
            if (preferencePath == nullptr) {
                sdlFailure("SDL_GetPrefPath failed");
            }
            imguiIniPath =
                (std::filesystem::path{preferencePath} / "imgui.ini").string();
            SDL_free(preferencePath);
            io.IniFilename = imguiIniPath.c_str();
        } else {
            io.IniFilename = nullptr;
        }
        ImGui::StyleColorsDark();

        if (!ImGui_ImplSDL3_InitForSDLGPU(window)) {
            throw std::runtime_error("ImGui SDL3 backend initialization failed");
        }
        imguiPlatformInitialized = true;
        ImGui_ImplSDLGPU3_InitInfo gpuInfo;
        gpuInfo.Device = device;
        gpuInfo.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(device, window);
        gpuInfo.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
        if (!ImGui_ImplSDLGPU3_Init(&gpuInfo)) {
            throw std::runtime_error("ImGui SDL GPU backend initialization failed");
        }
        imguiRendererInitialized = true;

        renderer = std::make_unique<GpuRenderer>(
            device, shaderDirectory(), session->paths().spriteSheet());
        session->loadLevel();

        portInput = runOptions.port;
        std::snprintf(hostInput, sizeof(hostInput), "%s", runOptions.joinHost.c_str());
        if (runOptions.autoPlay == AutoPlayMode::Host) {
            session->startHost(runOptions.port);
        } else if (runOptions.autoPlay == AutoPlayMode::Join) {
            session->startJoin(runOptions.joinHost, runOptions.port);
        }
    }

    void loop() {
        bool done = false;
        int renderedFrames = 0;
        auto previousFrame = std::chrono::steady_clock::now();
        while (!done) {
            const auto currentFrame = std::chrono::steady_clock::now();
            const float deltaSeconds = std::clamp(
                std::chrono::duration<float>(currentFrame - previousFrame).count(),
                0.0F,
                0.1F);
            previousFrame = currentFrame;

            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                ImGui_ImplSDL3_ProcessEvent(&event);
                if (event.type == SDL_EVENT_QUIT ||
                    event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                    done = true;
                }
            }

            session->update(deltaSeconds);

            ImGui_ImplSDLGPU3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();

            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && session->handleEscape()) {
                done = true;
            }
            if (!ImGui::GetIO().WantTextInput &&
                (ImGui::IsKeyPressed(ImGuiKey_Delete, false) ||
                 ImGui::IsKeyPressed(ImGuiKey_Backspace, false))) {
                session->deleteSelected();
            }
            renderDockspace();
            renderInspector();
            renderPalette();
            renderGameViewport();

            ImGui::Render();
            present(ImGui::GetDrawData());

            ++renderedFrames;
            if (runOptions.frameLimit > 0 && renderedFrames >= runOptions.frameLimit) {
                done = true;
            }
        }
    }

    void present(ImDrawData* drawData) {
        SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device);
        if (commands == nullptr) {
            sdlFailure("SDL_AcquireGPUCommandBuffer failed");
        }
        SDL_GPUTexture* swapchain = nullptr;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(
                commands, window, &swapchain, nullptr, nullptr)) {
            SDL_CancelGPUCommandBuffer(commands);
            sdlFailure("SDL_WaitAndAcquireGPUSwapchainTexture failed");
        }

        renderer->flush(commands);
        // The swapchain texture is null while the window is minimized.
        if (swapchain != nullptr) {
            Imgui_ImplSDLGPU3_PrepareDrawData(drawData, commands);
            SDL_GPUColorTargetInfo target{};
            target.texture = swapchain;
            target.clear_color = {0.078F, 0.086F, 0.102F, 1.0F};
            target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &target, 1, nullptr);
            ImGui_ImplSDLGPU3_RenderDrawData(drawData, commands, pass);
            SDL_EndGPURenderPass(pass);
        }
        if (!SDL_SubmitGPUCommandBuffer(commands)) {
            sdlFailure("SDL_SubmitGPUCommandBuffer failed");
        }
    }

    std::uint16_t clampedPort() const {
        return static_cast<std::uint16_t>(std::clamp(portInput, 1, 65535));
    }

    void renderDockspace() {
        const ImGuiWindowFlags flags =
            ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking |
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
        ImGui::Begin("Mario Editor Dockspace", nullptr, flags);
        ImGui::PopStyleVar(3);

        if (ImGui::BeginMenuBar()) {
            if (ImGui::Button("Save")) {
                session->save();
            }
            ImGui::SameLine();

            ImGui::BeginDisabled(!session->canStartPlay());
            if (ImGui::Button("Play")) {
                session->startLocalPlay();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip(
                    "%s",
                    session->playAvailable()
                        ? "Run a private local session on a random port"
                        : session->playStatus().c_str());
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(70.0F);
            ImGui::InputInt("Port", &portInput, 0, 0);
            ImGui::SameLine();
            if (ImGui::Button("Host")) {
                session->startHost(clampedPort());
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("Act as the server on this port; other editors can Join");
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(120.0F);
            ImGui::InputText("Address", hostInput, sizeof(hostInput));
            ImGui::SameLine();
            if (ImGui::Button("Join")) {
                session->startJoin(hostInput, clampedPort());
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("Connect as a client to Address:Port");
            }
            ImGui::EndDisabled();

            ImGui::SameLine();
            ImGui::BeginDisabled(!session->playing());
            if (ImGui::Button("Stop")) {
                session->stopPlay();
            }
            ImGui::EndDisabled();

            ImGui::SameLine();
            ImGui::Separator();
            ImGui::SameLine();
            ImGui::TextUnformatted(session->status().c_str());
            const auto playState = session->playState();
            ImGui::SameLine();
            ImGui::TextDisabled(
                "| %s (%s) | %zu objects | %s | players:%zu",
                session->activeScene().name.c_str(),
                session->is3D() ? "3D" : "2D",
                session->world().objects().size(),
                playState.role == PlaySessionRole::Host ? "Host" : "Client",
                session->renderPlayers().size());
            if (playState.port != 0) {
                ImGui::SameLine();
                ImGui::TextDisabled(
                    "| %s:%u",
                    playState.endpoint.c_str(),
                    static_cast<unsigned int>(playState.port));
            }
            ImGui::SameLine();
            ImGui::TextDisabled(
                "| %s | connected:%s assigned:%s | tick:%llu",
                playState.status.c_str(),
                playState.connected ? "yes" : "no",
                playState.assigned ? "yes" : "no",
                static_cast<unsigned long long>(playState.tick));
            if (!playState.latestError.empty()) {
                ImGui::SameLine();
                ImGui::TextColored(
                    ImVec4(1.0F, 0.35F, 0.30F, 1.0F), "| %s", playState.latestError.c_str());
            }
            ImGui::EndMenuBar();
        }

        ImGui::DockSpace(
            initializeDockLayout(), ImVec2(0.0F, 0.0F), ImGuiDockNodeFlags_PassthruCentralNode);
        ImGui::End();
    }

    ImGuiID initializeDockLayout() {
        const ImGuiID dockspaceId = ImGui::GetID("MarioEditorDockNode");
        if (ImGui::DockBuilderGetNode(dockspaceId) == nullptr) {
            ImGui::DockBuilderRemoveNode(dockspaceId);
            ImGui::DockBuilderAddNode(
                dockspaceId,
                static_cast<ImGuiDockNodeFlags>(
                    static_cast<int>(ImGuiDockNodeFlags_DockSpace) |
                    static_cast<int>(ImGuiDockNodeFlags_PassthruCentralNode)));
            ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);
            ImGuiID center = dockspaceId;
            const ImGuiID palette = ImGui::DockBuilderSplitNode(
                center, ImGuiDir_Left, 0.22F, nullptr, &center);
            const ImGuiID inspector = ImGui::DockBuilderSplitNode(
                center, ImGuiDir_Right, 0.24F, nullptr, &center);
            ImGui::DockBuilderDockWindow("tsea", palette);
            ImGui::DockBuilderDockWindow("Inspector", inspector);
            ImGui::DockBuilderDockWindow("Game Viewport", center);
            ImGui::DockBuilderFinish(dockspaceId);
        }
        return dockspaceId;
    }

    void renderInspector() {
        ImGui::Begin("Inspector");
        core::GameObject* selected = session->selectedObject();
        if (selected == nullptr) {
            ImGui::TextDisabled("No object selected");
            ImGui::End();
            return;
        }

        ImGui::Text("Object %llu", static_cast<unsigned long long>(selected->id));
        ImGui::Text("Name: %s", selected->name.c_str());
        ImGui::BeginDisabled(session->editingLocked());
        if (session->is3D()) {
            ImGui::DragFloat3("Position", &selected->transform.position.x, 1.0F);
            ImGui::DragFloat3("Rotation", &selected->transform.rotation.x, 1.0F);
            ImGui::DragFloat3("Scale", &selected->transform.scale.x, 1.0F, 1.0F, 4096.0F);
        } else {
            ImGui::Text(
                "Position: %.0f, %.0f",
                selected->transform.position.x,
                selected->transform.position.y);
            ImGui::Text("Z index: %d", selected->zIndex);
        }

        if (auto* sprite = selected->spriteRenderer()) {
            float tint[4] = {sprite->tint.r, sprite->tint.g, sprite->tint.b, sprite->tint.a};
            if (ImGui::ColorEdit4("Sprite Tint", tint)) {
                sprite->tint = {tint[0], tint[1], tint[2], tint[3]};
                session->setStatus("Edited sprite tint");
            }
        } else if (auto* mesh = selected->meshRenderer()) {
            float color[4] = {mesh->color.r, mesh->color.g, mesh->color.b, mesh->color.a};
            if (ImGui::ColorEdit4("Mesh Color", color)) {
                mesh->color = {color[0], color[1], color[2], color[3]};
                session->setStatus("Edited mesh color");
            }
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Movement");
        if (auto* movement = selected->movement()) {
            int pattern = movement->pattern == core::MovementPattern::Horizontal ? 0 : 1;
            const char* patterns[] = {"Horizontal", "Vertical"};
            if (ImGui::Combo("Pattern", &pattern, patterns, 2)) {
                movement->pattern = pattern == 0
                    ? core::MovementPattern::Horizontal
                    : core::MovementPattern::Vertical;
                session->setStatus("Edited movement pattern");
            }
            if (ImGui::DragFloat("Distance", &movement->distance, 1.0F, 0.0F, 1024.0F, "%.0f")) {
                movement->distance = std::max(0.0F, movement->distance);
                session->setStatus("Edited movement distance");
            }
            if (ImGui::DragFloat("Speed", &movement->speed, 1.0F, 0.0F, 1024.0F, "%.0f")) {
                movement->speed = std::max(0.0F, movement->speed);
                session->setStatus("Edited movement speed");
            }
            ImGui::TextDisabled("Moves back and forth while Play runs");
            if (ImGui::Button("Remove Movement")) {
                session->removeMovementFromSelected();
            }
        } else if (ImGui::Button("Add Movement")) {
            session->addMovementToSelected();
        }
        ImGui::Separator();
        if (ImGui::Button("Delete Object")) {
            session->deleteSelected();
        }
        ImGui::EndDisabled();
        ImGui::End();
    }

    std::optional<std::size_t> drawTileGrid(
        const char* gridId,
        const std::optional<std::size_t> highlighted) {
        std::optional<std::size_t> clickedTile;
        const float buttonSize = 32.0F;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float panelRight = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        const auto sheetWidth = static_cast<float>(renderer->spriteSheetWidth());
        const auto sheetHeight = static_cast<float>(renderer->spriteSheetHeight());
        ImGui::PushID(gridId);
        for (std::size_t index = 0; index < core::PaletteTileCount; ++index) {
            const int column = static_cast<int>(index % 14);
            const int row = static_cast<int>(index / 14);
            const ImVec2 uv0{
                static_cast<float>(column * 16) / sheetWidth,
                static_cast<float>(row * 16) / sheetHeight};
            const ImVec2 uv1{
                static_cast<float>((column + 1) * 16) / sheetWidth,
                static_cast<float>((row + 1) * 16) / sheetHeight};

            ImGui::PushID(static_cast<int>(index));
            const bool isSelected = highlighted == index;
            if (isSelected) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25F, 0.65F, 0.30F, 1.0F));
            }
            if (ImGui::ImageButton(
                    "tile",
                    textureId(renderer->spriteSheetBinding()),
                    ImVec2(buttonSize, buttonSize),
                    uv0,
                    uv1)) {
                clickedTile = index;
            }
            if (isSelected) {
                ImGui::PopStyleColor();
            }
            ImGui::PopID();

            const float nextRight = ImGui::GetItemRectMax().x + spacing + buttonSize;
            if (index + 1 < core::PaletteTileCount && nextRight < panelRight) {
                ImGui::SameLine();
            }
        }
        ImGui::PopID();
        return clickedTile;
    }

    void renderScenes() {
        ImGui::TextUnformatted("Scenes");
        std::optional<core::StableId> switchTo;
        for (const auto& scene : session->level().scenes()) {
            const std::string label = scene.name +
                (scene.kind == core::SceneKind::ThreeD ? " (3D)" : " (2D)") +
                "##scene" + std::to_string(scene.id);
            if (ImGui::Selectable(label.c_str(), scene.id == session->activeScene().id)) {
                switchTo = scene.id;
            }
        }
        if (switchTo) {
            session->switchScene(*switchTo);
        }

        ImGui::BeginDisabled(session->editingLocked() || !session->levelLoaded());
        ImGui::SetNextItemWidth(-1.0F);
        ImGui::InputTextWithHint("##sceneName", "New scene name", sceneName, sizeof(sceneName));
        std::optional<core::SceneKind> add;
        if (ImGui::Button("Add 2D")) {
            add = core::SceneKind::TwoD;
        }
        ImGui::SameLine();
        if (ImGui::Button("Add 3D")) {
            add = core::SceneKind::ThreeD;
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(session->level().scenes().size() <= 1);
        if (ImGui::Button("Remove")) {
            session->removeScene(session->activeScene().id);
        }
        ImGui::EndDisabled();
        if (add && session->addScene(sceneName, *add) != nullptr) {
            sceneName[0] = '\0';
        }
        ImGui::EndDisabled();
        if (session->playing() && !session->playReplicatesScenes() &&
            session->level().scenes().size() > 1) {
            ImGui::TextDisabled("Network play shows all players in every scene");
        }
    }

    void renderPalette() {
        ImGui::Begin("tsea");
        renderScenes();
        ImGui::Separator();

        ImGui::BeginDisabled(session->editingLocked());
        if (session->is3D()) {
            ImGui::TextUnformatted("Meshes");
            ImGui::TextDisabled("Choose a shape, then click the ground");
            const auto pending = session->pendingMesh();
            if (ImGui::Selectable("Cube", pending == core::MeshShape::Cube)) {
                session->beginMeshPlacement(core::MeshShape::Cube);
            }
            if (ImGui::Selectable("Plane", pending == core::MeshShape::Plane)) {
                session->beginMeshPlacement(core::MeshShape::Plane);
            }
            if (pending && ImGui::Button("Cancel placement")) {
                session->cancelPlacement();
            }
            ImGui::Separator();
            ImGui::TextDisabled("Right-drag: orbit camera");
            ImGui::TextDisabled("Mouse wheel: zoom");
        } else {
            ImGui::TextUnformatted("Spritesheet palette");
            ImGui::TextDisabled("Choose a tile, then click Game Viewport");
            if (const auto clicked = drawTileGrid("place", session->pendingTile())) {
                session->beginPlacement(*clicked);
            }
            if (session->pendingTile() && ImGui::Button("Cancel placement")) {
                session->cancelPlacement();
            }

            ImGui::Separator();
            ImGui::TextUnformatted("Player sprite");
            ImGui::TextDisabled("Used for every player in this scene during play");
            if (const auto clicked = drawTileGrid("player", session->world().playerTile())) {
                session->setPlayerTile(*clicked);
            }
        }
        ImGui::EndDisabled();
        ImGui::End();
    }

    void renderGameViewport() {
        ImGui::Begin(
            "Game Viewport",
            nullptr,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                ImGuiWindowFlags_NoNavInputs);

        const ImVec2 available = ImGui::GetContentRegionAvail();
        const auto fitted = fitViewport(available.x, available.y);
        const ImVec2 displaySize{fitted.width, fitted.height};
        const ImVec2 cursor = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2{cursor.x + fitted.offsetX, cursor.y + fitted.offsetY});
        const float aspect = displaySize.x / std::max(displaySize.y, 1.0F);

        renderer->setTargetSize(
            static_cast<int>(std::round(displaySize.x)),
            static_cast<int>(std::round(displaySize.y)));
        session->render(*renderer, aspect, hover);
        ImGui::Image(textureId(renderer->targetBinding()), displaySize);

        const bool hovered = ImGui::IsItemHovered();
        const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        if (session->playing()) {
            ViewportInputState input;
            input.hovered = hovered;
            input.focused = focused;
            input.moveRight = ImGui::IsKeyDown(ImGuiKey_D) || ImGui::IsKeyDown(ImGuiKey_RightArrow);
            input.moveLeft = ImGui::IsKeyDown(ImGuiKey_A) || ImGui::IsKeyDown(ImGuiKey_LeftArrow);
            input.moveUp = ImGui::IsKeyDown(ImGuiKey_W) || ImGui::IsKeyDown(ImGuiKey_UpArrow);
            input.moveDown = ImGui::IsKeyDown(ImGuiKey_S) || ImGui::IsKeyDown(ImGuiKey_DownArrow);
            session->submitInput(input);
        }

        if (hovered) {
            const ImVec2 topLeft = ImGui::GetItemRectMin();
            const ImVec2 mouse = ImGui::GetMousePos();
            hover = ViewPointer{
                (mouse.x - topLeft.x) / displaySize.x * 2.0F - 1.0F,
                1.0F - (mouse.y - topLeft.y) / displaySize.y * 2.0F};
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                session->click(*hover, aspect);
            }
            if (session->is3D()) {
                const auto& io = ImGui::GetIO();
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
                    session->orbitCamera(-io.MouseDelta.x * 0.4F, io.MouseDelta.y * 0.4F);
                }
                if (io.MouseWheel != 0.0F) {
                    session->zoomCamera(std::pow(0.9F, io.MouseWheel));
                }
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                session->cancelPlacement();
            }
        } else {
            hover.reset();
        }
        ImGui::End();
    }

    void shutdown() noexcept {
        if (shutdownComplete) {
            return;
        }
        shutdownComplete = true;
        if (session->playing()) {
            session->stopPlay();
        }
        if (device != nullptr) {
            SDL_WaitForGPUIdle(device);
        }
        if (imguiPlatformInitialized) {
            ImGui_ImplSDL3_Shutdown();
            imguiPlatformInitialized = false;
        }
        if (imguiRendererInitialized) {
            ImGui_ImplSDLGPU3_Shutdown();
            imguiRendererInitialized = false;
        }
        if (imguiContextCreated) {
            ImGui::DestroyContext();
            imguiContextCreated = false;
        }
        renderer.reset();
        if (device != nullptr) {
            if (windowClaimed) {
                SDL_ReleaseWindowFromGPUDevice(device, window);
                windowClaimed = false;
            }
            SDL_DestroyGPUDevice(device);
            device = nullptr;
        }
        if (window != nullptr) {
            SDL_DestroyWindow(window);
            window = nullptr;
        }
        if (sdlInitialized) {
            SDL_Quit();
            sdlInitialized = false;
        }
    }

    std::unique_ptr<EditorSession> session;
    EditorRunOptions runOptions;
    SDL_Window* window = nullptr;
    SDL_GPUDevice* device = nullptr;
    std::unique_ptr<GpuRenderer> renderer;
    std::string imguiIniPath;
    std::optional<ViewPointer> hover;
    int portInput = 7777;
    char hostInput[128] = "127.0.0.1";
    char sceneName[64] = "";
    bool sdlInitialized = false;
    bool windowClaimed = false;
    bool imguiContextCreated = false;
    bool imguiPlatformInitialized = false;
    bool imguiRendererInitialized = false;
    bool shutdownComplete = false;
};

EditorApp::EditorApp(std::unique_ptr<EditorSession> session, EditorRunOptions options)
    : impl_(std::make_unique<Impl>(std::move(session), std::move(options))) {}

EditorApp::~EditorApp() = default;

int EditorApp::run() {
    return impl_->run();
}

} // namespace mario::editor
