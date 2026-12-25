// The debug menu: a small window over the game (F1) for giving yourself currency and setting the multiplier. It only asks; the game thread makes the changes.
#pragma once
#ifdef _WIN32
#include <windows.h>
#include <vector>
#include "gru/cheats.h"

namespace gru_player {
struct CheatChange { int item; long long amount; bool set; };
// Window thread: opens the menu next to the game window, or closes it. `focus` is told when the program as a whole gains or loses the keyboard.
void debug_menu_toggle(HWND game, void (*focus)(bool gained));
bool debug_menu_owns(HWND window);                // the menu or one of its controls
bool debug_menu_message(MSG& message);            // keys in the menu (Tab, Enter, Esc, F1); true when it was one of them
// Game thread.
bool debug_menu_open();
std::vector<CheatChange> debug_menu_changes();    // what has been asked for since the last call
void debug_menu_show(const gru::CheatValues& now);
}  // namespace gru_player
#endif
