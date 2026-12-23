// Plain JSON settings in settings/, hand-editable. Unknown or missing keys fall back to defaults.
#pragma once
#include "layout.h"
#include <string>

namespace gru_launcher {

enum class Aspect { Phone, Tablet, Desktop, Unlocked };

struct Graphics {
    std::string api = "d3d11";          // "d3d11" (through ANGLE), "native-opengl" or "native-vulkan" (the engine's OpenGL ES / Vulkan calls go to the real driver)
    bool compat_layer = false;          // the optional mobile-graphics translation mode
    std::string window_mode = "windowed";   // "windowed", "borderless" or "fullscreen"
    Aspect aspect = Aspect::Phone;
    double scale = 1.0;                 // window size multiplier for the chosen ratio
    double render_scale = 2.0;          // the game draws at this multiple of the window size and is shrunk to fit (its art is made for ~1080 px wide)
    std::string anti_aliasing = "off";  // "off", "lite", "fxaa" or "smaa"
    bool vsync = true;
    bool widescreen = true;             // wide windows show more of the scene instead of black bars at the sides
    bool widescreen_patches = false;    // extra layout fixes for wide windows (only used while Allow Widescreen is on); off keeps the game as the original lays it out
    int frame_limit = 60;               // 0 = unlimited
};

struct LauncherSettings {
    std::string theme = "dark";         // "dark", "light" or "system"
    std::string accent = "blue";        // "blue", "teal", "green", "violet", "coral" or "gold"
    bool discord_presence = true;       // on by default, can be turned off
    bool debug_console = false;         // open a console window with live log output while the game runs
    bool purchases_enabled = false;     // off by default: purchases are claimed for free instead
    std::string ads_mode = "instant_reward";   // "instant_reward" or "offline"
    bool event_lava_escape = false, event_relic_rush = false;   // limited-time events, run locally (off: the game as it is without a connection)
    bool auto_update = true;            // look for a newer release at start; the installed version also installs it
    std::string update_channel;         // "stable" or "nightly"; empty follows the kind of build that is running
    int last_tab = 0;                   // the tab that was open when the launcher closed
    int window_x = -32768, window_y = -32768;   // where the launcher window was (-32768: not remembered yet)
};

struct WindowSize { int width, height; };

const char* aspect_name(Aspect a);
Aspect aspect_from_name(const std::string& s);
// Client size of the game window for a ratio and scale. Phone 9:16, Tablet 3:4, Desktop 16:9 (landscape); Unlocked (free) starts at 16:9 and is then resizable to any shape.
WindowSize window_size(const Graphics& g);

Graphics load_graphics(const Layout& l);
bool save_graphics(const Layout& l, const Graphics& g, std::string& error);
std::string event_list(const LauncherSettings& s);   // the chosen events for the player's --events option, comma separated; empty if none
LauncherSettings load_launcher(const Layout& l);
bool save_launcher(const Layout& l, const LauncherSettings& s, std::string& error);

}  // namespace gru_launcher
