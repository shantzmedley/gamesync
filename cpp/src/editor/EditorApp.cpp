#include "EditorApp.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include "mario/core/World.hpp"
#include "mario/editor/EditorSession.hpp"
#include "mario/editor/Viewport.hpp"

namespace mario::editor {
namespace {

using core::Vec2;

[[noreturn]] void sdlFailure(const std::string& operation) {
    throw std::runtime_error(operation + ": " + SDL_GetError());
}

ImTextureID textureId(SDL_Texture* texture) {
    return static_cast<ImTextureID>(reinterpret_cast<std::intptr_t>(texture));
}

std::uint8_t colorByte(const float value) {
    return static_cast<std::uint8_t>(
        std::clamp(value, 0.0F, 1.0F) * 255.0F + 0.5F);
}

SDL_FRect toSdl(const ScreenRect rect) {
    return {rect.x, rect.y, rect.width, rect.height};
}

struct TextureDestroyer {
    void operator()(SDL_Texture* texture) const noexcept {
        if (texture != nullptr) {
            SDL_DestroyTexture(texture);
        }
    }
};

using TexturePtr = std::unique_ptr<SDL_Texture, TextureDestroyer>;

} // namespace

// SDL + ImGui shell. All editor behavior lives in EditorSession; this type only
// translates input to session calls and draws the session's render data.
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
        renderer = SDL_CreateRenderer(window, nullptr);
        if (renderer == nullptr) {
            sdlFailure("SDL_CreateRenderer failed");
        }
        SDL_SetRenderVSync(renderer, 1);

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

        if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer)) {
            throw std::runtime_error("ImGui SDL3 backend initialization failed");
        }
        imguiPlatformInitialized = true;
        if (!ImGui_ImplSDLRenderer3_Init(renderer)) {
            throw std::runtime_error("ImGui SDL_Renderer3 backend initialization failed");
        }
        imguiRendererInitialized = true;

        spriteSheet = loadTexture(session->paths().spriteSheet());
        session->loadLevel();

        portInput = runOptions.port;
        std::snprintf(hostInput, sizeof(hostInput), "%s", runOptions.joinHost.c_str());
        if (runOptions.autoPlay == AutoPlayMode::Host) {
            session->startHost(runOptions.port);
        } else if (runOptions.autoPlay == AutoPlayMode::Join) {
            session->startJoin(runOptions.joinHost, runOptions.port);
        }
    }

    TexturePtr loadTexture(const std::filesystem::path& file) {
        int width = 0;
        int height = 0;
        int channels = 0;
        stbi_uc* pixels = stbi_load(file.string().c_str(), &width, &height, &channels, 4);
        if (pixels == nullptr) {
            throw std::runtime_error(
                "Unable to load image " + file.string() + ": " + stbi_failure_reason());
        }
        const auto freePixels = [](stbi_uc* data) { stbi_image_free(data); };
        std::unique_ptr<stbi_uc, decltype(freePixels)> ownedPixels(pixels, freePixels);

        TexturePtr texture{SDL_CreateTexture(
            renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width, height)};
        if (!texture) {
            sdlFailure("SDL_CreateTexture for spritesheet failed");
        }
        if (!SDL_UpdateTexture(texture.get(), nullptr, pixels, width * 4)) {
            sdlFailure("SDL_UpdateTexture for spritesheet failed");
        }
        SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_NEAREST);
        spriteSheetWidth = width;
        spriteSheetHeight = height;
        return texture;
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

            ImGui_ImplSDLRenderer3_NewFrame();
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

            SDL_SetRenderTarget(renderer, nullptr);
            SDL_SetRenderDrawColor(renderer, 20, 22, 26, 255);
            SDL_RenderClear(renderer);
            ImGui::Render();
            ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
            SDL_RenderPresent(renderer);

            ++renderedFrames;
            if (runOptions.frameLimit > 0 && renderedFrames >= runOptions.frameLimit) {
                done = true;
            }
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
                "| %zu objects | %s | players:%zu",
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
        ImGui::Text(
            "Position: %.0f, %.0f",
            selected->transform.position.x,
            selected->transform.position.y);
        ImGui::Text("Z index: %d", selected->zIndex);

        if (auto* sprite = selected->spriteRenderer()) {
            float tint[4] = {sprite->tint.r, sprite->tint.g, sprite->tint.b, sprite->tint.a};
            if (ImGui::ColorEdit4("Sprite Tint", tint)) {
                sprite->tint = {tint[0], tint[1], tint[2], tint[3]};
                session->setStatus("Edited sprite tint");
            }
        } else {
            ImGui::TextDisabled("Selected object has no SpriteRenderer");
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Movement");
        ImGui::BeginDisabled(session->editingLocked());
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
        if (ImGui::Button("Delete Sprite")) {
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
        ImGui::PushID(gridId);
        for (std::size_t index = 0; index < core::PaletteTileCount; ++index) {
            const int column = static_cast<int>(index % 14);
            const int row = static_cast<int>(index / 14);
            const ImVec2 uv0{
                static_cast<float>(column * 16) / static_cast<float>(spriteSheetWidth),
                static_cast<float>(row * 16) / static_cast<float>(spriteSheetHeight)
            };
            const ImVec2 uv1{
                static_cast<float>((column + 1) * 16) / static_cast<float>(spriteSheetWidth),
                static_cast<float>((row + 1) * 16) / static_cast<float>(spriteSheetHeight)
            };

            ImGui::PushID(static_cast<int>(index));
            const bool isSelected = highlighted == index;
            if (isSelected) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25F, 0.65F, 0.30F, 1.0F));
            }
            if (ImGui::ImageButton(
                    "tile", textureId(spriteSheet.get()), ImVec2(buttonSize, buttonSize), uv0, uv1)) {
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

    void renderPalette() {
        ImGui::Begin("tsea");
        ImGui::TextUnformatted("Spritesheet palette");
        ImGui::TextDisabled("Choose a tile, then click Game Viewport");
        ImGui::BeginDisabled(session->editingLocked());
        if (const auto clicked = drawTileGrid("place", session->pendingTile())) {
            session->beginPlacement(*clicked);
        }
        if (session->pendingTile() && ImGui::Button("Cancel placement")) {
            session->cancelPlacement();
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Player sprite");
        ImGui::TextDisabled("Used for every player during Play/Host/Join");
        if (const auto clicked = drawTileGrid("player", session->world().playerTile())) {
            session->setPlayerTile(*clicked);
        }
        ImGui::EndDisabled();
        ImGui::End();
    }

    void ensureViewportTarget(const int width, const int height) {
        if (viewportTarget && viewportWidth == width && viewportHeight == height) {
            return;
        }
        viewportTarget.reset();
        viewportTarget = TexturePtr{SDL_CreateTexture(
            renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, width, height)};
        if (!viewportTarget) {
            sdlFailure("SDL_CreateTexture for Game Viewport failed");
        }
        SDL_SetTextureScaleMode(viewportTarget.get(), SDL_SCALEMODE_NEAREST);
        viewportWidth = width;
        viewportHeight = height;
    }

    void drawSprite(
        const ViewportProjection& projection,
        const core::Vec2 position,
        const core::Vec2 size,
        const std::array<core::Vec2, 4>& coordinates,
        const core::Color tint,
        SDL_FRect& destination) {
        const auto source = textureSourceRect(coordinates, spriteSheetWidth, spriteSheetHeight);
        const SDL_FRect sdlSource{source.x, source.y, source.width, source.height};
        destination = toSdl(projection.worldToScreen(position, size));
        SDL_SetTextureColorMod(
            spriteSheet.get(), colorByte(tint.r), colorByte(tint.g), colorByte(tint.b));
        SDL_SetTextureAlphaMod(spriteSheet.get(), colorByte(tint.a));
        SDL_RenderTexture(renderer, spriteSheet.get(), &sdlSource, &destination);
    }

    void renderWorld(const std::optional<Vec2> hover) {
        if (!SDL_SetRenderTarget(renderer, viewportTarget.get())) {
            sdlFailure("SDL_SetRenderTarget failed");
        }
        SDL_SetRenderDrawColor(renderer, 31, 35, 42, 255);
        SDL_RenderClear(renderer);

        const ViewportProjection projection{
            static_cast<float>(viewportWidth), static_cast<float>(viewportHeight)};
        SDL_SetRenderDrawColor(renderer, 61, 67, 78, 255);
        for (const auto& line : projection.gridLines(GridSize)) {
            SDL_RenderLine(renderer, line.x1, line.y1, line.x2, line.y2);
        }

        const bool playing = session->playing();
        for (const auto& sprite : session->renderSprites(hover)) {
            SDL_FRect destination{};
            drawSprite(
                projection, sprite.position, sprite.size,
                sprite.textureCoordinates, sprite.tint, destination);
            if (sprite.selected) {
                SDL_SetRenderDrawColor(renderer, 255, 210, 60, 255);
                SDL_RenderRect(renderer, &destination);
            } else if (sprite.hasMovement && !playing) {
                SDL_SetRenderDrawColor(renderer, 90, 170, 255, 255);
                SDL_RenderRect(renderer, &destination);
            }
        }

        for (const auto& player : session->renderPlayers()) {
            SDL_FRect destination{};
            drawSprite(
                projection, player.position, {player.size, player.size},
                player.textureCoordinates, player.tint, destination);
            if (player.local) {
                SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
                SDL_RenderRect(renderer, &destination);
            }
        }
        SDL_SetRenderTarget(renderer, nullptr);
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

        ensureViewportTarget(
            std::max(1, static_cast<int>(std::round(displaySize.x))),
            std::max(1, static_cast<int>(std::round(displaySize.y))));
        renderWorld(hoverWorld);
        ImGui::Image(textureId(viewportTarget.get()), displaySize);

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
            const ViewportProjection projection{displaySize.x, displaySize.y};
            hoverWorld = projection.screenToWorld(mouse.x - topLeft.x, mouse.y - topLeft.y);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                session->clickAt(*hoverWorld);
            }
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                session->cancelPlacement();
            }
        } else {
            hoverWorld.reset();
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
        viewportTarget.reset();
        spriteSheet.reset();
        if (imguiRendererInitialized) {
            ImGui_ImplSDLRenderer3_Shutdown();
            imguiRendererInitialized = false;
        }
        if (imguiPlatformInitialized) {
            ImGui_ImplSDL3_Shutdown();
            imguiPlatformInitialized = false;
        }
        if (imguiContextCreated) {
            ImGui::DestroyContext();
            imguiContextCreated = false;
        }
        if (renderer != nullptr) {
            SDL_DestroyRenderer(renderer);
            renderer = nullptr;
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
    SDL_Renderer* renderer = nullptr;
    TexturePtr spriteSheet;
    TexturePtr viewportTarget;
    int spriteSheetWidth = 0;
    int spriteSheetHeight = 0;
    int viewportWidth = 0;
    int viewportHeight = 0;
    std::string imguiIniPath;
    std::optional<Vec2> hoverWorld;
    int portInput = 7777;
    char hostInput[128] = "127.0.0.1";
    bool sdlInitialized = false;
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
