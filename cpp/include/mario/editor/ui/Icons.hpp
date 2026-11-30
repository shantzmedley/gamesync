#pragma once

// Font Awesome 6 solid codepoints, rendered from the merged fa-solid-900.ttf.
// `u8` literals are char8_t in C++20; the MARIO_ICON helper casts back to
// const char* for ImGui's UTF-8 API.
namespace mario::editor::ui {

// Not constexpr: MSVC rejects reinterpret_cast in a constexpr context.
inline const char* icon(const char8_t* text) { return reinterpret_cast<const char*>(text); }

#define MARIO_ICON_SAVE ::mario::editor::ui::icon(u8"")     // floppy-disk
#define MARIO_ICON_PLAY ::mario::editor::ui::icon(u8"")     // play
#define MARIO_ICON_HOST ::mario::editor::ui::icon(u8"")     // server
#define MARIO_ICON_JOIN ::mario::editor::ui::icon(u8"")     // link
#define MARIO_ICON_STOP ::mario::editor::ui::icon(u8"")     // stop
#define MARIO_ICON_SCENE ::mario::editor::ui::icon(u8"")    // sitemap
#define MARIO_ICON_SECTION ::mario::editor::ui::icon(u8"")  // layer-group
#define MARIO_ICON_CUBE ::mario::editor::ui::icon(u8"")     // cube
#define MARIO_ICON_PLANE ::mario::editor::ui::icon(u8"")    // cube+
#define MARIO_ICON_SPRITE ::mario::editor::ui::icon(u8"")   // image
#define MARIO_ICON_PLAYER ::mario::editor::ui::icon(u8"")   // users
#define MARIO_ICON_OBJECT ::mario::editor::ui::icon(u8"")   // box
#define MARIO_ICON_MOVEMENT ::mario::editor::ui::icon(u8"") // sliders
#define MARIO_ICON_ERROR ::mario::editor::ui::icon(u8"")    // circle-exclamation
#define MARIO_ICON_GAUGE ::mario::editor::ui::icon(u8"")    // gauge-high
#define MARIO_ICON_GLOBE ::mario::editor::ui::icon(u8"")    // globe
#define MARIO_ICON_NETWORK ::mario::editor::ui::icon(u8"")  // network-wired
#define MARIO_ICON_GAMEPAD ::mario::editor::ui::icon(u8"")  // gamepad
#define MARIO_ICON_TRASH ::mario::editor::ui::icon(u8"")    // trash-can
#define MARIO_ICON_CAMERA ::mario::editor::ui::icon(u8"")   // camera

} // namespace mario::editor::ui