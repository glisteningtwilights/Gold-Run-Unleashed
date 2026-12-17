// The game's own launch screen, read from the player's APK when the game starts (nothing from it is kept in this repository).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gru_player {
struct Bitmap { int w = 0, h = 0; std::vector<uint8_t> bgra; };   // premultiplied, 8 bits per channel
struct Splash { Bitmap center, bottom; bool ok = false; };

// Reads the two launch-screen logos from the APK (largest density) and decodes them.
Splash load_splash(const std::string& apk_path);
// Area-averaged resize that keeps the edges clean at any window size.
Bitmap resized(const Bitmap& in, int w, int h);
// The finished launch screen for a window of this size: the theme colour with the centre logo and the bottom logo placed as the Android theme places them.
Bitmap compose_splash(const Splash& s, int w, int h);
}  // namespace gru_player
