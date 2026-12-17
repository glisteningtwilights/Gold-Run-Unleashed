// The game's own launch screen, read from the player's APK when the game starts (nothing from it is kept in this repository).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gru_player {
struct Bitmap { int w = 0, h = 0; std::vector<uint8_t> bgra; };   // premultiplied, 8 bits per channel
struct Splash { Bitmap center, bottom; bool ok = false; };

// The Gold Run loading screen: a cropped background and a progress bar made of four images, as the game's Android layout builds it.
struct LoadingScreen { Bitmap background, bar_back, bar_fill, bar_mask, bar_overlay; bool ok = false; };
LoadingScreen load_loading_screen(const std::string& apk_path);
// Draws the loading screen for a window of this size with the bar at `progress` (0..1; the fill slides in, as it does in the game).
Bitmap compose_loading(const LoadingScreen& s, int w, int h, double progress);

// Reads the two launch-screen logos from the APK (largest density) and decodes them.
Splash load_splash(const std::string& apk_path);
// Area-averaged resize that keeps the edges clean at any window size.
Bitmap resized_cover(const Bitmap& in, int w, int h);   // scaled to cover w x h, centred, the rest cropped
Bitmap resized(const Bitmap& in, int w, int h);
// The finished launch screen for a window of this size: the theme colour with the centre logo and the bottom logo placed as the Android theme places them.
Bitmap compose_splash(const Splash& s, int w, int h);
}  // namespace gru_player
