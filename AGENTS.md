# AGENTS.md

> **Note for all AI agents:** Keep this file up to date! Whenever you discover a non-obvious convention, build quirk, architectural detail, scene layout change, or debugging tip that would help future agents onboard faster, add or update the relevant section in `AGENTS.md`.

## Project Overview

The GitHub repository is `shantzmedley/gamesync`; the local checkout folder and C++ `mario` namespaces/targets retain their existing names. SpriteRenderer saves use `gamesync.components.SpriteRenderer`; `LevelIO` accepts the legacy `tsea.components.SpriteRenderer` name and migrates it on save.

**Mario Editor** is a standalone C++20 2D/3D level editor and runtime built with SDL3, SDL_GPU (HLSL shaders compiled with `dxc`), Dear ImGui (docking), `nlohmann/json`, `stb`, and an optional sibling `SyncVibe` checkout (`../SyncVibe`) for networked Play mode.

## Repository Layout

- `CMakeLists.txt` / `CMakePresets.json` — Build configuration and presets (`windows-x64-debug`, `windows-x64-release`, `wsl2-debug`, `wsl2-release`).
- `level.txt` — The checked-in multi-scene level file (`schemaVersion: 2`).
- `assets/images/spritesheet.png` — Neutral square texture that retains the legacy 224x32 sheet layout (14 columns of 16x16 tiles) so existing tile UVs and `playerTile` values still work. The 2D palette exposes one Square entry and a separate Lantern Seed entry; both support dragging into the viewport or clicking to place.
- `assets/sprites/lantern_seed.blend` — Original 2D Lantern Seed character and its one-second idle loop, authored in the `Lantern Seed - Idle` scene. Run `assets/sprites/export_lantern_seed.py` in Blender's Scripting workspace with this file open to regenerate `lantern_seed_idle.png` (60 transparent 64x64 frames at 60 fps). Both checked-in 2D scenes use it as the player sprite at the standard 32x32 world-unit size; `Light World` also contains a placeable sample at the same size.
- `assets/sprites/mask_warden_{idle,move}_{down,up,left,right}.png` — Four-direction player sprites, rendered from `assets/models/mask_warden.blend` by `assets/sprites/export_mask_warden.py`. Each horizontal sheet contains 18 transparent 128x128 frames sampled from a 90-frame, 30 fps loop and plays at 6 fps. The palette supports placing an idle-down Mask Warden in 2D scenes; the player palette's Mask Warden button selects this appearance per scene. Only the local player switches direction and idle/move, while remote players use the stored idle-down sprite.
- 2D player appearance is stored per scene as an optional `playerSprite` using the same sprite JSON format as a SpriteRenderer's `sprite` (including the optional `animation`). The local player keeps the starting 2D scene's appearance during Play, including across scene changes; a Play session started in 3D uses the first 2D scene entered. **Use selected sprite** copies the selected object's sprite data, not its transform or ID; choosing Square in the player section clears the custom appearance.
- `assets/models/*.obj` — Wavefront `.obj` (+ optional `.mtl` `Kd` diffuse colors) 3D models (e.g. exported from Blender) automatically discovered in 3D scenes via `EditorSession::availableModels()`, unit-normalized by `core::MeshAsset`, cached in `core::MeshAssetCache`, and serialized portably in `level.txt` under `"shape": "custom"` + `"model": "assets/models/<file>.obj"`.
- `.mcp.json` — Workspace MCP config exposing the local `blender` MCP server (`uvx blender-mcp`, paired with the enabled `blender_mcp` addon in Blender 5.0) to all models running in this harness. Export models as `.obj` + `.mtl` (`forward_axis='NEGATIVE_Z'`, `up_axis='Y'`) into `assets/models/` so they appear immediately in 3D scenes.
- `cpp/include/mario/` & `cpp/src/`:
  - `core/` (`Mario::Core`) — Authoring data model (`Level`, `Scene`, `World`, `GameObject`, components, `Math3D`, `ProjectPaths`) and JSON serialization (`LevelIO`, `LevelStore`). No SDL, ImGui, or SyncVibe dependencies.
  - `gamescripts/` (`mario_gamescripts`) — Game-specific scripted behaviors kept outside core engine logic. Built as a CMake `OBJECT` library so static registrars are never dropped by the linker.
  - `play/` (`Mario::Play`) — `SyncVibeNetworkPlaySession` wrapper implementing `INetworkPlaySession` (the only target that includes `<SyncVibe/Runtime.h>`).
  - `editor/` (`Mario::EditorIntegration` + `mario_editor`) — Headless `EditorSession` (state, placement, selection, camera, play loop, script trigger dispatch, rendering via `IRenderer`), `EditorPlayIntegration`, `Viewport`, `CommandLine`, `NetworkScenarios`, plus the SDL3/ImGui/GPU frontend (`EditorApp`, `GpuRenderer`, `main.cpp`, `ui/`).
  - `render/` — `IRenderer`, `RecordingRenderer` (for headless tests), and `Geometry`.
- `cpp/shaders/` — HLSL shaders (`sprite.vert/frag`, `color.vert/frag`) compiled by Vulkan SDK `dxc` to SPIR-V and (on Windows) DXIL.
- `cpp/tests/`:
  - `CoreTests.cpp` (`mario_core_tests`) — Level/World/LevelIO/Math3D unit tests.
  - `EditorTests.cpp` (`mario_editor_tests`) — Headless `EditorSession`, gamescripts, scene switching, rendering, and `FakeNetworkPlaySession` tests.
  - `NetworkPlayTests.cpp` (`mario_network_play_tests`) — Real `SyncVibe` runtime integration tests (built when `MARIO_ENABLE_NETWORK_PLAY=ON`).
  - `cmake/EmbeddingSmoke.cmake` (`mario_cmake_embedding_hygiene`) — Verifies `add_subdirectory` embedding hygiene.

## Game-Specific Scripting (`cpp/src/gamescripts/`)

Game-specific behaviors live one-per-file in `cpp/src/gamescripts/` and self-register at static initialization via `MARIO_REGISTER_SCRIPT(descriptorFn)` (defined in `cpp/include/mario/gamescripts/Script.hpp`).

- Adding a new `.cpp` file in `cpp/src/gamescripts/` automatically picks it up via `file(GLOB ... CONFIGURE_DEPENDS)` in `CMakeLists.txt` — no edits to `CMakeLists.txt`, `LevelIO`, or `EditorApp` are required.
- **Link gotcha:** Executables that rely on `ScriptRegistry` (e.g., `mario_editor`, `mario_editor_tests`, `mario_network_play_tests`) must link `mario_gamescripts` directly in `target_link_libraries` so the `.obj` registrars are placed directly on the link line rather than dropped from `mario_core.lib`.
- `ScriptDescriptor` supports:
  - `typeName` — Persisted in `level.txt` (e.g. `"mario.components.ScenePortal"`).
  - `label` — Shown in the Inspector's "Add Component" menu.
  - `properties` — Named float properties (`ScriptProperty`) automatically serialized by `LevelIO` and rendered as drag widgets in `EditorApp`.
  - `offset` (optional) — Returns a 2D world offset from the authored sprite position at `seconds` during Play (used by `SineWaveMovement`, `CircularMovement`).
  - `onPlayerTouch` (optional) — Called once when the local player begins overlapping the sprite's 2D AABB during Play, receiving a `ScriptContext` (`currentSceneId`, `playerPosition`, `switchScene`). Edge-triggered via `EditorSession::overlappingScripts_` (seeded on scene entry to prevent ping-pong loops).
- Existing scripts:
  - `SineWaveMovement.cpp` (`mario.components.SineWaveMovement`)
  - `CircularMovement.cpp` (`mario.components.CircularMovement`)
  - `ScenePortal.cpp` (`mario.components.ScenePortal`) — Switches the local player to `targetSceneId` on touch while preserving their `(x, y)` coordinates on the destination 2D map.

## Current Scenes in `level.txt`

- **Scene `1` (`Light World`, `2d`)** — Active starting scene. Contains a square portal (`UniqueId: 3`, `(0, 384)`) targeting scene `7` (`Dark World`).
- **Scene `6` (`Scene 2`, `3d`)** — 3D scene with a cube.
- **Scene `7` (`Dark World`, `2d`)** — Contains a square portal (`UniqueId: 1`, `(864, 160)`) targeting scene `1` (`Light World`).

## Play Mode & Networking Notes

- SDL gamepad discovery and polling live in `EditorApp`; `normalizedViewportInput` handles the stick deadzone, speed scaling, and keyboard/D-pad priority without depending on SDL.
- Runtime players live only in `INetworkPlaySession` snapshots and are never inserted into `core::World` or saved to `level.txt`.
- Switching between 2D scenes (`EditorSession::switchScene` -> `bindPlayScene` -> `play_.setLocalScene`) preserves the player's `(x, y)` coordinates in both `SyncVibeNetworkPlaySession` and `FakeNetworkPlaySession`, and replicates each player's `scene_id` through `SyncVibe::Runtime` so players in different scenes are hidden from each other.
- `EditorSession` is completely independent of SDL/ImGui/GPU/filesystem so all editor logic, scene transitions, and scripts can be unit-tested deterministically in `mario_editor_tests`.
- **Save-on-exit gotcha:** `mario_editor.exe` automatically saves `level.txt` on normal exit. Close any running `mario_editor.exe` before editing `level.txt` on disk or rebuilding `mario_editor.exe`, otherwise closing the old instance will overwrite `level.txt` with its stale in-memory state.

## Build & Test

Runtime diagnostics are opt-in via `-DMARIO_ENABLE_RUNTIME_LOGGING=ON`. Use `mario/RuntimeLog.hpp` for event logs; guard any log-only state or work with `#ifdef MARIO_ENABLE_RUNTIME_LOGGING`. Keep frame-loop logging transition-based or aggregated, and label network counters as observations at the SyncVibe API boundary rather than packet counts.

Windows clang/Visual Studio and MSVC Debug builds emit CodeView/PDB symbols (clang uses `-g -Xclang -gcodeview`). Use LLDB, not GDB: GDB cannot resolve this build's source breakpoints. In newer CLion versions, the toolbar's `Debug | GDB` dropdown selects a separate debugger profile per run configuration/CMake profile; choose LLDB there, even after changing the CMake toolchain to Visual Studio. The selection is stored in `.idea/workspace.xml` under `SelectedDebugProfileService`, separately from toolchains. Run versus Debug does not change the CMake build type or symbol flags; do not add `-gdwarf-4` globally to work around a debugger mismatch.

An active CLion/CMake build directory exists at `cmake-build-debug/` (and VS/presets under `out/build/`). To build and run the test suite from `cmake-build-debug`:

```powershell
cmake --build C:\Users\Shantz\Mario\cmake-build-debug --target mario_core_tests mario_editor_tests mario_editor
ctest --test-dir C:\Users\Shantz\Mario\cmake-build-debug --output-on-failure -R "mario_core_tests|mario_editor_tests|mario_network_play_tests"
```

Core-only / offline configure examples are documented in `README.MD`.
