#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

// the mod menu (F10, the gear), the activity's own view over the game: native/menu_bridge.cpp
namespace app {

bool MenuOpen();
bool Capturing();  // a key binding waits for a key: never in the mod menu, the game's options bind them
void SetMenu(bool open);
void ToggleMenu();
void DrawUi(double fps);  // GameInfo::ui: the frame rate, the touch controls' font scale
inline constexpr uint32_t kFpsCapRefresh = 1;  // Settings::fps_cap: just under the display's refresh rate
void PaceFrame();  // app::Pace, with kFpsCapRefresh; game thread, after the present

// the panel's rows, for the game's own options menu
namespace rows {

enum class Kind { Heading, Value, Bind };
struct Row {
    Kind kind;
    int id;  // a bind row's input action
    const char* label;
};
// 0 graphics, 1 touch controls, 2 general, 3 mouse and keyboard, 4 cheats (the mod menu's alone, not in the game's
// options), 5 credits (the title menu's CREDITS), 6 visual effects and 7 weapons (the mod menu's alone)
const Row* Page(int page, size_t* count);
// the sticks' rows, on the game's control setup page; the panel shows them on its touch controls page
const Row* Controller(size_t* count);
std::string Value(const Row& row, int step = 0);  // what the row shows, stepped first when step is not zero
void Defaults(int page);
bool Restorable(int page);  // the page ends with RESTORE DEFAULTS in the game's options
// false for a row shown greyed that takes no change: HDR output without an HDR display
bool Enabled(const Row& row);
// a row whose step opens something rather than changing a value: no arrows beside it in the game's options
bool Opens(const Row& row);
bool Plain(const Row& row);  // shown as text alone: a credit with no link

}  // namespace rows

}  // namespace app
