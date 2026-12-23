// The window that edits Lava Escape's and Relic Rush's rewards: change, generate, import and export them.
#pragma once
#include "events.h"
#include <windows.h>

struct WindowLook {   // so it matches the launcher
    HWND owner; int dpi; HFONT font, bold, small_font; COLORREF bg, surface, text, muted, bad; HBRUSH bg_brush, surface_brush; bool dark; void (*draw_button)(const DRAWITEMSTRUCT*);
};
// Waits until the window is closed. True if the player saved something different, which is then in `track`.
bool edit_rewards(const WindowLook& look, const std::string& event, gru_launcher::Track& track);
