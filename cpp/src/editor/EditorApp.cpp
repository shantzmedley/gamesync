#include "EditorApp.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>
#include <imgui_internal.h>

#include "GpuRenderer.hpp"
#include "mario/RuntimeLog.hpp"
#include "mario/core/World.hpp"
#include "mario/editor/EditorSession.hpp"
#include "mario/editor/Viewport.hpp"
#include "mario/editor/ui/FontAssets.hpp"
#include "mario/editor/ui/Icons.hpp"
#include "mario/editor/ui/Theme.hpp"
#include "mario/editor/ui/Widgets.hpp"
#include "mario/gamescripts/Script.hpp"

namespace mario::editor {
namespace {

enum class PaletteSprite { Square, LanternSeed, MaskWarden, Forest };
struct SpriteSelection {
    PaletteSprite kind;
    std::size_t index = 0;
};
constexpr char SpriteDragPayload[] = "MARIO_PALETTE_SPRITE";

[[noreturn]] void sdlFailure(const std::string& operation) {
    throw std::runtime_error(operation + ": " + SDL_GetError());
}

float gamepadAxis(SDL_Gamepad* gamepad, const SDL_GamepadAxis axis) {
    const auto value = SDL_GetGamepadAxis(gamepad, axis);
    return static_cast<float>(value) /
           static_cast<float>(value < 0 ? -SDL_JOYSTICK_AXIS_MIN : SDL_JOYSTICK_AXIS_MAX);
}

ImTextureID textureId(const SDL_GPUTextureSamplerBinding* binding) {
    return static_cast<ImTextureID>(reinterpret_cast<std::intptr_t>(binding));
}

bool spriteButton(const char* label, const SDL_GPUTextureSamplerBinding* binding,
                  const std::array<core::Vec2, 4>& coordinates, const bool selected) {
    if (selected) { ImGui::PushStyleColor(ImGuiCol_Button, ui::ThemeColors::Accent); }
    const bool clicked = ImGui::ImageButton(label, textureId(binding), {32.0F, 32.0F},
                                            {coordinates[3].x, 1.0F - coordinates[3].y},
                                            {coordinates[1].x, 1.0F - coordinates[1].y});
    if (selected) { ImGui::PopStyleColor(); }
    return clicked;
}

std::filesystem::path shaderDirectory() {
    if (const char* base = SDL_GetBasePath()) {
        const auto beside = std::filesystem::path{base} / "shaders";
        if (std::filesystem::exists(beside)) { return beside; }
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

    ~Impl() { shutdown(); }

    int run() {
        try {
            initialize();
            loop();
            int exitCode = 0;
            if (session->levelLoaded() && runOptions.persistLevelOnExit && !session->save("Saved level on exit")) {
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
        const SDL_GPUShaderFormat formats = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL;
        const char* debugSetting = SDL_getenv("MARIO_GPU_DEBUG");
        const bool debug = debugSetting != nullptr && debugSetting[0] == '1';
        // Vulkan is preferred; SDL_GPU_DRIVER overrides the choice.
        if (SDL_GetHint(SDL_HINT_GPU_DRIVER) == nullptr) { device = SDL_CreateGPUDevice(formats, debug, "vulkan"); }
        if (device == nullptr) { device = SDL_CreateGPUDevice(formats, debug, nullptr); }
        if (device == nullptr) { sdlFailure("SDL_CreateGPUDevice failed"); }
    }

    void initialize() {
        MARIO_RUNTIME_LOG("engine", "Editor initialization started");
        if (!SDL_Init(SDL_INIT_VIDEO)) { sdlFailure("SDL_Init failed"); }
        sdlInitialized = true;
        MARIO_RUNTIME_LOG("engine", "SDL video initialized");
        if (SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
            MARIO_RUNTIME_LOG("engine", "SDL gamepad subsystem initialized");
            refreshGamepad();
        } else {
            std::cerr << "Gamepad initialization failed: " << SDL_GetError() << '\n';
        }

        window = SDL_CreateWindow(runOptions.windowTitle.c_str(), 1600, 900,
                                  SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (window == nullptr) { sdlFailure("SDL_CreateWindow failed"); }
        createDevice();
        if (!SDL_ClaimWindowForGPUDevice(device, window)) { sdlFailure("SDL_ClaimWindowForGPUDevice failed"); }
        windowClaimed = true;
        SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
        MARIO_RUNTIME_LOG("engine", "Window and GPU initialized (driver=%s)", SDL_GetGPUDeviceDriver(device));

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        imguiContextCreated = true;
        auto& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        if (runOptions.persistImGuiLayout) {
            char* preferencePath = SDL_GetPrefPath("Mario", "Editor");
            if (preferencePath == nullptr) { sdlFailure("SDL_GetPrefPath failed"); }
            imguiIniPath = (std::filesystem::path{preferencePath} / "imgui.ini").string();
            SDL_free(preferencePath);
            io.IniFilename = imguiIniPath.c_str();
        } else {
            io.IniFilename = nullptr;
        }
        ImGui::StyleColorsDark();
        ui::applyTheme(ImGui::GetStyle());
        static_cast<void>(ui::loadFonts(fonts)); // loadFonts warns on fallback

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
        MARIO_RUNTIME_LOG("engine", "ImGui context, fonts and backends initialized");

        renderer = std::make_unique<GpuRenderer>(device, shaderDirectory(), session->paths().spriteSheet());
        const auto& lanternSheet = session->lanternSeedSprite().texture.resolvedPath;
        if (std::filesystem::is_regular_file(lanternSheet)) {
            lanternSeedBinding = renderer->spriteTextureBinding(lanternSheet);
        }
        const auto& maskSheet = session->maskWardenSprite().texture.resolvedPath;
        if (std::filesystem::is_regular_file(maskSheet)) {
            maskWardenBinding = renderer->spriteTextureBinding(maskSheet);
        }
        const auto& forest = session->forestSprites();
        const auto tilesPerSheet = forest.size() / forestBindings.size();
        for (std::size_t sheet = 0; sheet < forestBindings.size(); ++sheet) {
            const auto& path = forest[sheet * tilesPerSheet].sprite.texture.resolvedPath;
            if (std::filesystem::is_regular_file(path)) { forestBindings[sheet] = renderer->spriteTextureBinding(path); }
        }
        MARIO_RUNTIME_LOG("engine",
                          "Renderer and shaders initialized (Lantern Seed texture=%s, Mask Warden texture=%s)",
                          lanternSeedBinding ? "loaded" : "missing", maskWardenBinding ? "loaded" : "missing");
        session->loadLevel();

        portInput = runOptions.port;
        std::snprintf(hostInput, sizeof(hostInput), "%s", runOptions.joinHost.c_str());
        if (runOptions.autoPlay == AutoPlayMode::Host) {
            session->startHost(runOptions.port);
        } else if (runOptions.autoPlay == AutoPlayMode::Join) {
            session->startJoin(runOptions.joinHost, runOptions.port);
        }
        MARIO_RUNTIME_LOG("engine", "Editor initialized; entering frame loop (Play available=%s)",
                          session->playAvailable() ? "yes" : "no");
    }

    void refreshGamepad() {
        if (gamepad && SDL_GamepadConnected(gamepad.get())) { return; }
        gamepad.reset();
        const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids{SDL_GetGamepads(nullptr), SDL_free};
        if (!ids) {
            std::cerr << "Unable to list gamepads: " << SDL_GetError() << '\n';
            return;
        }
        for (auto id = ids.get(); *id != 0; ++id) {
            gamepad.reset(SDL_OpenGamepad(*id));
            if (gamepad) {
                const char* name = SDL_GetGamepadName(gamepad.get());
                SDL_Log("Using gamepad: %s", name != nullptr ? name : "Unknown");
                return;
            }
            std::cerr << "Unable to open gamepad " << *id << ": " << SDL_GetError() << '\n';
        }
    }

    void loop() {
        bool done = false;
        int renderedFrames = 0;
        auto previousFrame = std::chrono::steady_clock::now();
        while (!done) {
            const auto currentFrame = std::chrono::steady_clock::now();
            const float deltaSeconds =
                std::clamp(std::chrono::duration<float>(currentFrame - previousFrame).count(), 0.0F, 0.1F);
            previousFrame = currentFrame;

            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                ImGui_ImplSDL3_ProcessEvent(&event);
                if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) { done = true; }
                if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                    refreshGamepad();
                }
            }

            session->update(deltaSeconds);

            ImGui_ImplSDLGPU3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();

            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && session->handleEscape()) { done = true; }
            if (!ImGui::GetIO().WantTextInput &&
                (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))) {
                session->deleteSelected();
            }
            renderDockspace();
            renderInspector();
            renderPalette();
            renderGameViewport();

            ImGui::Render();
            present(ImGui::GetDrawData());

            ++renderedFrames;
            if (runOptions.frameLimit > 0 && renderedFrames >= runOptions.frameLimit) { done = true; }
        }
    }

    void present(ImDrawData* drawData) {
        SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device);
        if (commands == nullptr) { sdlFailure("SDL_AcquireGPUCommandBuffer failed"); }
        SDL_GPUTexture* swapchain = nullptr;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, window, &swapchain, nullptr, nullptr)) {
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
        if (!SDL_SubmitGPUCommandBuffer(commands)) { sdlFailure("SDL_SubmitGPUCommandBuffer failed"); }
    }

    std::uint16_t clampedPort() const { return static_cast<std::uint16_t>(std::clamp(portInput, 1, 65535)); }

    void renderDockspace() {
        const ImGuiWindowFlags flags = ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking |
                                       ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                       ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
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
            if (ui::toolbarButton(MARIO_ICON_SAVE, "Save", true, "Save the level (also saved on exit)")) {
                session->save();
            }
            ImGui::SameLine();

            ImGui::BeginDisabled(!session->canStartPlay());
            if (ui::toolbarButton(MARIO_ICON_PLAY, "Play", true,
                                  session->playAvailable() ? "Run a private local session on a random port"
                                                           : session->playStatus().c_str())) {
                session->startLocalPlay();
            }
            ImGui::EndDisabled();

            ImGui::SameLine();
            ImGui::BeginDisabled(!session->canStartPlay());
            ImGui::SetNextItemWidth(70.0F);
            ImGui::InputInt("Port", &portInput, 0, 0);
            if (ui::toolbarButton(MARIO_ICON_HOST, "Host", true,
                                  "Act as the server on this port; other editors can Join")) {
                session->startHost(clampedPort());
            }
            ImGui::SetNextItemWidth(120.0F);
            ImGui::InputText("Address", hostInput, sizeof(hostInput));
            if (ui::toolbarButton(MARIO_ICON_JOIN, "Join", true, "Connect as a client to Address:Port")) {
                session->startJoin(hostInput, clampedPort());
            }
            ImGui::EndDisabled();

            ImGui::SameLine();
            if (ui::toolbarButton(MARIO_ICON_STOP, "Stop", session->playing(), "Stop the play session")) {
                session->stopPlay();
            }
            if (session->playing()) {
                ImGui::SameLine();
                bool scriptControl = session->playerControlMode() == PlayerControlMode::Script;
                const bool hasController = session->hasPlayerControlScript();
                ImGui::BeginDisabled(!hasController && !scriptControl);
                if (ImGui::Checkbox("AI control", &scriptControl)) {
                    session->setPlayerControlMode(scriptControl ? PlayerControlMode::Script : PlayerControlMode::Human);
                }
                ImGui::EndDisabled();
                if (!hasController) { ImGui::SetItemTooltip("Attach Player Target Controller to a sprite in this scene"); }
            }
            ImGui::EndMenuBar();
        }

        const float dockHeight = ImGui::GetContentRegionAvail().y - ui::StatusBarHeight;
        ImGui::DockSpace(initializeDockLayout(), ImVec2(0.0F, dockHeight), ImGuiDockNodeFlags_PassthruCentralNode);
        renderStatusBar();
        ImGui::End();
    }

    ImGuiID initializeDockLayout() {
        const ImGuiID dockspaceId = ImGui::GetID("MarioEditorDockNode");
        if (ImGui::DockBuilderGetNode(dockspaceId) == nullptr) {
            ImGui::DockBuilderRemoveNode(dockspaceId);
            ImGui::DockBuilderAddNode(
                dockspaceId, static_cast<ImGuiDockNodeFlags>(static_cast<int>(ImGuiDockNodeFlags_DockSpace) |
                                                             static_cast<int>(ImGuiDockNodeFlags_PassthruCentralNode)));
            ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);
            ImGuiID center = dockspaceId;
            const ImGuiID palette = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.22F, nullptr, &center);
            const ImGuiID inspector = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.24F, nullptr, &center);
            ImGui::DockBuilderDockWindow("gamesync", palette);
            ImGui::DockBuilderDockWindow("Inspector", inspector);
            ImGui::DockBuilderDockWindow("Game Viewport", center);
            ImGui::DockBuilderFinish(dockspaceId);
        }
        return dockspaceId;
    }

    void renderStatusBar() {
        // Thin strip inside the dockspace host window, below the DockSpace.
        const ImVec2 cursor = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2{cursor.x + 6.0F, cursor.y + 4.0F});
        ImGui::PushFont(fonts.small);
        ImGui::PushStyleColor(ImGuiCol_Text, ui::ThemeColors::Text);

        const auto playState = session->playState();
        char buffer[192];

        std::snprintf(buffer, sizeof(buffer), "%s (%s)", session->activeScene().name.c_str(),
                      session->is3D() ? "3D" : "2D");
        ui::statusPill(MARIO_ICON_SCENE, buffer, ui::ThemeColors::Accent);

        std::snprintf(buffer, sizeof(buffer), "%s | %zu objects", session->status().c_str(),
                      session->world().objects().size());
        ImGui::SameLine();
        ui::statusPill(MARIO_ICON_OBJECT, buffer, ui::ThemeColors::Text);

        const std::size_t players = session->renderPlayers().size();
        std::snprintf(buffer, sizeof(buffer), "%s | players:%zu",
                      playState.role == PlaySessionRole::Host ? "Host" : "Client", players);
        ImGui::SameLine();
        ui::statusPill(MARIO_ICON_NETWORK, buffer, ui::ThemeColors::Text);

        if (playState.port != 0) {
            std::snprintf(buffer, sizeof(buffer), "%s:%u", playState.endpoint.c_str(),
                          static_cast<unsigned int>(playState.port));
            ImGui::SameLine();
            ui::statusPill(MARIO_ICON_GLOBE, buffer, ui::ThemeColors::Text);
        }

        std::snprintf(buffer, sizeof(buffer), "%s | connected:%s assigned:%s | tick:%llu", playState.status.c_str(),
                      playState.connected ? "yes" : "no", playState.assigned ? "yes" : "no",
                      static_cast<unsigned long long>(playState.tick));
        ImGui::SameLine();
        ui::statusPill(MARIO_ICON_GAUGE, buffer, ui::ThemeColors::Text);

        if (!playState.latestError.empty()) {
            ImGui::SameLine();
            ui::statusPillError(MARIO_ICON_ERROR, playState.latestError.c_str());
        }

        ImGui::PopStyleColor();
        ImGui::PopFont();
    }

    void renderInspector() {
        ImGui::Begin("Inspector");
        core::GameObject* selected = session->selectedObject();
        if (selected == nullptr) {
            ui::hint("No object selected");
            ImGui::End();
            return;
        }

        char header[160];
        std::snprintf(header, sizeof(header), "Object %llu — %s", static_cast<unsigned long long>(selected->id),
                      selected->name.c_str());
        ui::sectionHeader(MARIO_ICON_OBJECT, header);
        ImGui::BeginDisabled(session->editingLocked());
        if (session->is3D()) {
            ui::propertyRow("Position",
                            [&] { ImGui::DragFloat3("##position", &selected->transform.position.x, 1.0F); });
            ui::propertyRow("Rotation",
                            [&] { ImGui::DragFloat3("##rotation", &selected->transform.rotation.x, 1.0F); });
            ui::propertyRow("Scale",
                            [&] { ImGui::DragFloat3("##scale", &selected->transform.scale.x, 1.0F, 1.0F, 4096.0F); });
        } else {
            char position[64];
            std::snprintf(position, sizeof(position), "%.0f, %.0f", selected->transform.position.x,
                          selected->transform.position.y);
            ui::propertyRow("Position", [&] { ImGui::TextUnformatted(position); });
            ui::propertyRow("Size", [&] {
                float scale[2] = {selected->transform.scale.x, selected->transform.scale.y};
                if (ImGui::DragFloat2("##size", scale, 1.0F, 1.0F, 4096.0F, "%.0f")) {
                    selected->transform.scale.x = std::max(1.0F, scale[0]);
                    selected->transform.scale.y = std::max(1.0F, scale[1]);
                    session->setStatus("Edited sprite size");
                }
            });
            char zIndex[32];
            std::snprintf(zIndex, sizeof(zIndex), "%d", selected->zIndex);
            ui::propertyRow("Z index", [&] { ImGui::TextUnformatted(zIndex); });
        }

        if (auto* sprite = selected->spriteRenderer()) {
            ui::propertyRow("Tint", [&] {
                float tint[4] = {sprite->tint.r, sprite->tint.g, sprite->tint.b, sprite->tint.a};
                if (ImGui::ColorEdit4("##tint", tint)) {
                    sprite->tint = {tint[0], tint[1], tint[2], tint[3]};
                    session->setStatus("Edited sprite tint");
                }
            });
        } else if (auto* mesh = selected->meshRenderer()) {
            if (mesh->shape == core::MeshShape::Custom) {
                ui::propertyRow("Model", [&] {
                    const std::string name = mesh->modelPath.empty() ? "(none)" : mesh->modelPath.filename().string();
                    ImGui::TextUnformatted(name.c_str());
                });
            }
            ui::propertyRow("Color", [&] {
                float color[4] = {mesh->color.r, mesh->color.g, mesh->color.b, mesh->color.a};
                if (ImGui::ColorEdit4("##meshcolor", color)) {
                    mesh->color = {color[0], color[1], color[2], color[3]};
                    session->setStatus("Edited mesh color");
                }
            });
        }

        ImGui::Separator();
        ui::sectionHeader(MARIO_ICON_MOVEMENT, "Movement");
        if (auto* movement = selected->movement()) {
            int pattern = movement->pattern == core::MovementPattern::Horizontal ? 0 : 1;
            const char* patterns[] = {"Horizontal", "Vertical"};
            ui::propertyRow("Pattern", [&] {
                if (ImGui::Combo("##pattern", &pattern, patterns, 2)) {
                    movement->pattern =
                        pattern == 0 ? core::MovementPattern::Horizontal : core::MovementPattern::Vertical;
                    session->setStatus("Edited movement pattern");
                }
            });
            ui::propertyRow("Distance", [&] {
                if (ImGui::DragFloat("##distance", &movement->distance, 1.0F, 0.0F, 1024.0F, "%.0f")) {
                    movement->distance = std::max(0.0F, movement->distance);
                    session->setStatus("Edited movement distance");
                }
            });
            ui::propertyRow("Speed", [&] {
                if (ImGui::DragFloat("##speed", &movement->speed, 1.0F, 0.0F, 1024.0F, "%.0f")) {
                    movement->speed = std::max(0.0F, movement->speed);
                    session->setStatus("Edited movement speed");
                }
            });
            ui::hint("Moves back and forth while Play runs");
            if (ImGui::Button("Remove Movement")) { session->removeMovementFromSelected(); }
        } else if (auto* scripted = selected->scriptedMovement()) {
            // Property rows come from the behavior's descriptor, so a new
            // gamescript needs no editor code.
            const auto* descriptor = gamescripts::ScriptRegistry::instance().find(scripted->typeName);
            if (descriptor != nullptr) {
                for (const auto& property : descriptor->properties) {
                    float value = scripted->properties.count(property.name) > 0
                                     ? scripted->properties[property.name]
                                     : property.default_value;
                    ui::propertyRow(property.name.c_str(), [&] {
                        if (ImGui::DragFloat(("##" + property.name).c_str(), &value, property.step, property.minimum,
                                              property.maximum, "%.2f")) {
                            value = std::clamp(value, property.minimum, property.maximum);
                            scripted->properties[property.name] = value;
                            session->setStatus("Edited " + property.name);
                        }
                    });
                }
                if (ImGui::Button(("Remove " + descriptor->label).c_str())) { session->removeScriptedFromSelected(); }
            }
        }
        if (session->is3D()) {
            // 3D meshes keep the simple Movement toggle; scripted components
            // are 2D-sprite only.
            if (selected->movement() == nullptr && ImGui::Button("Add Movement")) { session->addMovementToSelected(); }
        } else if (selected->spriteRenderer() != nullptr) {
            // 2D sprites get the component menu: Movement plus every
            // registered gamescript.
            if (ImGui::Button("Add Component")) { ImGui::OpenPopup("##components"); }
            if (ImGui::BeginPopup("##components")) {
                ImGui::BeginDisabled(selected->movement() != nullptr || selected->scriptedMovement() != nullptr);
                if (ImGui::MenuItem("Movement (ping-pong)")) { session->addMovementToSelected(); }
                ImGui::EndDisabled();
                for (const auto& script : gamescripts::ScriptRegistry::instance().all()) {
                    ImGui::BeginDisabled(selected->movement() != nullptr || selected->scriptedMovement() != nullptr);
                    if (ImGui::MenuItem(script.label.c_str())) { session->addScriptedToSelected(script.typeName); }
                    ImGui::EndDisabled();
                }
                ImGui::Separator();
                ImGui::TextDisabled("One script per sprite");
                ImGui::EndPopup();
            }
        }
        ImGui::Separator();
        if (ui::iconButton(MARIO_ICON_TRASH, "delete", true, "Delete the selected object")) {
            session->deleteSelected();
        }
        ImGui::EndDisabled();
        ImGui::End();
    }

    void renderScenes() {
        ui::sectionHeader(MARIO_ICON_SCENE, "Scenes");
        std::optional<core::StableId> switchTo;
        for (const auto& scene : session->level().scenes()) {
            const std::string label = scene.name + (scene.kind == core::SceneKind::ThreeD ? " (3D)" : " (2D)") +
                                      "##scene" + std::to_string(scene.id);
            if (ImGui::Selectable(label.c_str(), scene.id == session->activeScene().id)) { switchTo = scene.id; }
        }
        if (switchTo) { session->switchScene(*switchTo); }

        ImGui::BeginDisabled(session->editingLocked() || !session->levelLoaded());
        ImGui::SetNextItemWidth(-1.0F);
        ImGui::InputTextWithHint("##sceneName", "New scene name", sceneName, sizeof(sceneName));
        std::optional<core::SceneKind> add;
        if (ImGui::Button("Add 2D")) { add = core::SceneKind::TwoD; }
        ImGui::SameLine();
        if (ImGui::Button("Add 3D")) { add = core::SceneKind::ThreeD; }
        ImGui::SameLine();
        ImGui::BeginDisabled(session->level().scenes().size() <= 1);
        if (ImGui::Button("Remove")) { session->removeScene(session->activeScene().id); }
        ImGui::EndDisabled();
        if (add && session->addScene(sceneName, *add) != nullptr) { sceneName[0] = '\0'; }
        ImGui::EndDisabled();
        if (session->playing() && !session->playReplicatesScenes() && session->level().scenes().size() > 1) {
            ui::hint("Network play shows all players in every scene");
        }
    }

    void beginSpritePlacement(const SpriteSelection sprite) {
        switch (sprite.kind) {
        case PaletteSprite::Square: session->beginPlacement(0); break;
        case PaletteSprite::LanternSeed: session->beginLanternSeedPlacement(); break;
        case PaletteSprite::MaskWarden: session->beginMaskWardenPlacement(); break;
        case PaletteSprite::Forest: session->beginForestSpritePlacement(sprite.index); break;
        }
    }

    void placementSpriteButton(const char* label, const SDL_GPUTextureSamplerBinding* binding,
                               const std::array<core::Vec2, 4>& coordinates, const SpriteSelection sprite,
                               const bool selected) {
        if (spriteButton(label, binding, coordinates, selected)) { beginSpritePlacement(sprite); }
        ImGui::SetItemTooltip("%s", label);
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(SpriteDragPayload, &sprite, sizeof(sprite));
            ImGui::TextUnformatted(label);
            ImGui::EndDragDropSource();
        }
    }

    void renderForestPalette() {
        constexpr const char* Themes[] = {"Light World forest ruins", "Dark World forest ruins"};
        const auto& entries = session->forestSprites();
        const auto tilesPerSheet = entries.size() / forestBindings.size();
        for (std::size_t sheet = 0; sheet < forestBindings.size(); ++sheet) {
            if (!ImGui::CollapsingHeader(Themes[sheet])) { continue; }
            if (forestBindings[sheet] == nullptr) {
                ui::hint("Forest ruins spritesheet not found in assets/sprites");
                continue;
            }
            ImGui::PushID(Themes[sheet]);
            const auto& style = ImGui::GetStyle();
            const float stride = 32.0F + 2.0F * style.FramePadding.x + style.ItemSpacing.x;
            const auto columns = std::clamp(static_cast<int>((ImGui::GetContentRegionAvail().x + style.ItemSpacing.x)
                                                             / stride), 1, 8);
            for (std::size_t tile = 0; tile < tilesPerSheet; ++tile) {
                if (tile % static_cast<std::size_t>(columns) != 0) { ImGui::SameLine(); }
                const auto index = sheet * tilesPerSheet + tile;
                const auto& entry = entries[index];
                placementSpriteButton(entry.label, forestBindings[sheet], entry.sprite.textureCoordinates,
                                      {PaletteSprite::Forest, index}, session->pendingForestSprite(index));
            }
            ImGui::PopID();
        }
    }

    void renderPalette() {
        ImGui::Begin("gamesync");
        renderScenes();
        ImGui::Separator();

        ImGui::BeginDisabled(session->editingLocked());
        if (session->is3D()) {
            ui::sectionHeader(MARIO_ICON_CUBE, "Meshes");
            ui::hint("Choose a shape, then click the ground");
            const auto pending = session->pendingMesh();
            const auto& pendingModel = session->pendingModel();
            if (ImGui::Selectable("Cube", pending == core::MeshShape::Cube)) {
                session->beginMeshPlacement(core::MeshShape::Cube);
            }
            if (ImGui::Selectable("Plane", pending == core::MeshShape::Plane)) {
                session->beginMeshPlacement(core::MeshShape::Plane);
            }
            ImGui::Separator();
            ui::sectionHeader(MARIO_ICON_CUBE, "Blender Models (.obj)");
            const auto models = session->availableModels();
            if (models.empty()) {
                ui::hint("Export .obj from Blender into assets/models/");
            } else {
                for (const auto& model : models) {
                    const bool isSelected = pending == core::MeshShape::Custom && pendingModel && *pendingModel == model;
                    const std::string label = model.filename().string() + "##model";
                    if (ImGui::Selectable(label.c_str(), isSelected)) {
                        session->beginCustomMeshPlacement(model);
                    }
                }
            }
            if (ImGui::Button("Reload Models")) { session->reloadModels(); }
            if (pending && ImGui::Button("Cancel placement")) { session->cancelPlacement(); }
            ImGui::Separator();
            ui::hint("Right-drag: orbit camera");
            ui::hint("Mouse wheel: zoom");
        } else {
            ui::sectionHeader(MARIO_ICON_SPRITE, "Spritesheet palette");
            ui::hint("Drag to Game Viewport, or click to select");
            const auto squareCoordinates = core::spriteCoordinatesForTile(0);
            placementSpriteButton("Square", renderer->spriteSheetBinding(), squareCoordinates, {PaletteSprite::Square},
                                  session->pendingTile().has_value());
            if (lanternSeedBinding != nullptr) {
                ImGui::SameLine();
                placementSpriteButton("Lantern Seed", lanternSeedBinding, session->lanternSeedSprite().textureCoordinates,
                                      {PaletteSprite::LanternSeed}, session->pendingLanternSeed());
            } else {
                ui::hint("Lantern Seed spritesheet not found in assets/sprites");
            }
            if (maskWardenBinding != nullptr) {
                ImGui::SameLine();
                placementSpriteButton("Mask Warden", maskWardenBinding, session->maskWardenSprite().textureCoordinates,
                                      {PaletteSprite::MaskWarden}, session->pendingMaskWarden());
            } else {
                ui::hint("Mask Warden spritesheet not found in assets/sprites");
            }
            renderForestPalette();
            if (session->hasPendingSpritePlacement() && ImGui::Button("Cancel placement")) {
                session->cancelPlacement();
            }

            ImGui::Separator();
            ui::sectionHeader(MARIO_ICON_PLAYER, "Player sprite");
            ui::hint("Local player keeps this appearance when changing 2D scenes");
            const auto& playerSprite = session->world().playerSprite();
            if (playerSprite) {
                const auto filename = playerSprite->texture.resolvedPath.filename().string();
                ImGui::TextUnformatted(filename.c_str());
            }
            const auto* selected = session->selectedObject();
            ImGui::BeginDisabled(selected == nullptr || selected->spriteRenderer() == nullptr);
            if (ImGui::Button("Use selected sprite")) { session->useSelectedSpriteForPlayer(); }
            ImGui::EndDisabled();
            if (spriteButton("Square##player", renderer->spriteSheetBinding(), squareCoordinates, !playerSprite)) {
                session->setPlayerTile(0);
            }
            ImGui::SetItemTooltip("Use Square as the player sprite");
            if (ImGui::Button("Mask Warden##player")) { session->useMaskWardenForPlayer(); }
            ImGui::SetItemTooltip("Use the four-direction animated Mask Warden for the local player");

            ImGui::Separator();
            ui::sectionHeader(MARIO_ICON_CAMERA, "2D view");
            const float steps[] = {16.0F, 32.0F, 64.0F};
            int step = session->snapStep() == 16.0F ? 0 : session->snapStep() == 64.0F ? 2 : 1;
            ui::propertyRow("Snap", [&] {
                if (ImGui::Combo("##snap", &step, "16 units\0 32 units\0 64 units\0", -1)) {
                    session->setSnapStep(steps[step]);
                }
            });
            if (ImGui::Button("Reset camera")) { session->resetCamera2D(); }
            ui::hint("Wheel: zoom (at cursor)");
            ui::hint("Middle-drag: pan");
            ui::hint("[: finer snap  ]: coarser snap");
        }
        ImGui::EndDisabled();
        ImGui::End();
    }

    void renderGameViewport() {
        ImGui::Begin("Game Viewport", nullptr,
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavInputs);

        const ImVec2 available = ImGui::GetContentRegionAvail();
        const auto fitted = fitViewport(available.x, available.y);
        const ImVec2 displaySize{fitted.width, fitted.height};
        const ImVec2 cursor = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2{cursor.x + fitted.offsetX, cursor.y + fitted.offsetY});
        const float aspect = displaySize.x / std::max(displaySize.y, 1.0F);

        renderer->setTargetSize(static_cast<int>(std::round(displaySize.x)),
                                static_cast<int>(std::round(displaySize.y)));
        session->render(*renderer, aspect, hover);
        ImGui::Image(textureId(renderer->targetBinding()), displaySize);

        const bool hovered = ImGui::IsItemHovered();
        const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        const ImVec2 topLeft = ImGui::GetItemRectMin();
        const ImVec2 mouse = ImGui::GetMousePos();
        const ViewPointer pointer{(mouse.x - topLeft.x) / displaySize.x * 2.0F - 1.0F,
                                  1.0F - (mouse.y - topLeft.y) / displaySize.y * 2.0F};
        if (!session->is3D() && !session->editingLocked() && ImGui::BeginDragDropTarget()) {
            if (const auto* payload = ImGui::AcceptDragDropPayload(SpriteDragPayload);
                payload != nullptr && payload->IsDelivery() && payload->DataSize == static_cast<int>(sizeof(SpriteSelection))) {
                SpriteSelection sprite{};
                std::memcpy(&sprite, payload->Data, sizeof(sprite));
                beginSpritePlacement(sprite);
                session->click(pointer, aspect);
            }
            ImGui::EndDragDropTarget();
        }
        if (session->playing()) {
            ViewportInputState input;
            input.hovered = hovered;
            input.focused = focused;
            input.moveRight = ImGui::IsKeyDown(ImGuiKey_D) || ImGui::IsKeyDown(ImGuiKey_RightArrow);
            input.moveLeft = ImGui::IsKeyDown(ImGuiKey_A) || ImGui::IsKeyDown(ImGuiKey_LeftArrow);
            input.moveUp = ImGui::IsKeyDown(ImGuiKey_W) || ImGui::IsKeyDown(ImGuiKey_UpArrow);
            input.moveDown = ImGui::IsKeyDown(ImGuiKey_S) || ImGui::IsKeyDown(ImGuiKey_DownArrow);
            if (gamepad && (hovered || focused) && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0 &&
                SDL_GamepadConnected(gamepad.get())) {
                input.leftStick = {gamepadAxis(gamepad.get(), SDL_GAMEPAD_AXIS_LEFTX),
                                   -gamepadAxis(gamepad.get(), SDL_GAMEPAD_AXIS_LEFTY)};
                input.moveRight = input.moveRight || SDL_GetGamepadButton(gamepad.get(), SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
                input.moveLeft = input.moveLeft || SDL_GetGamepadButton(gamepad.get(), SDL_GAMEPAD_BUTTON_DPAD_LEFT);
                input.moveUp = input.moveUp || SDL_GetGamepadButton(gamepad.get(), SDL_GAMEPAD_BUTTON_DPAD_UP);
                input.moveDown = input.moveDown || SDL_GetGamepadButton(gamepad.get(), SDL_GAMEPAD_BUTTON_DPAD_DOWN);
            }
            session->submitInput(input);
        }

        if (hovered) {
            hover = pointer;
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { session->click(*hover, aspect); }
            if (session->is3D()) {
                const auto& io = ImGui::GetIO();
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
                    session->orbitCamera(-io.MouseDelta.x * 0.4F, io.MouseDelta.y * 0.4F);
                }
                if (io.MouseWheel != 0.0F) { session->zoomCamera(std::pow(0.9F, io.MouseWheel)); }
            } else {
                const auto& io = ImGui::GetIO();
                if (io.MouseWheel != 0.0F) { session->zoomCamera2D(io.MouseWheel, hover); }
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                    session->panCamera2D(-io.MouseDelta.x, -io.MouseDelta.y);
                }
                if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) { session->cycleSnapStep(-1); }
                if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) { session->cycleSnapStep(1); }
                if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl, ImGuiKey_0)) { session->resetCamera2D(); }
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { session->cancelPlacement(); }
            }
        } else {
            hover.reset();
        }
        ImGui::End();
    }

    void shutdown() noexcept {
        if (shutdownComplete) { return; }
        shutdownComplete = true;
        MARIO_RUNTIME_LOG("engine", "Editor shutdown started");
        if (session->playing()) { session->stopPlay(); }
        if (device != nullptr) { SDL_WaitForGPUIdle(device); }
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
            gamepad.reset();
            SDL_Quit();
            sdlInitialized = false;
        }
        MARIO_RUNTIME_LOG("engine", "Editor shutdown complete");
    }

    std::unique_ptr<EditorSession> session;
    EditorRunOptions runOptions;
    std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)> gamepad{nullptr, SDL_CloseGamepad};
    SDL_Window* window = nullptr;
    SDL_GPUDevice* device = nullptr;
    std::unique_ptr<GpuRenderer> renderer;
    const SDL_GPUTextureSamplerBinding* lanternSeedBinding = nullptr;
    std::array<const SDL_GPUTextureSamplerBinding*, 2> forestBindings{};
    const SDL_GPUTextureSamplerBinding* maskWardenBinding = nullptr;
    ui::LoadedFonts fonts;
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

int EditorApp::run() { return impl_->run(); }

} // namespace mario::editor
