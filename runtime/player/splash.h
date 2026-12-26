// The game's own launch screen, read from the player's APK when the game starts (nothing from it is kept in this repository).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gru_player {
struct Bitmap { int w = 0, h = 0; std::vector<uint8_t> bgra; };   // premultiplied, 8 bits per channel
struct Splash { Bitmap center, bottom; std::string lottie; std::vector<uint8_t> sound; bool ok = false; };

// The Gold Run loading screen: a cropped background and a progress bar made of four images, as the game's Android layout builds it.
struct LoadingScreen { Bitmap background, bar_back, bar_fill, bar_mask, bar_overlay; bool ok = false; bool chosen = false; };   // chosen: the background is a picture the player picked
// A picture file, WebP, JPEG or PNG. False if it cannot be read.
bool load_picture(const std::string& path, Bitmap& out);
// `picture`: a file with another background for it, WebP, JPEG or PNG; empty for the APK's own.
LoadingScreen load_loading_screen(const std::string& apk_path, const std::string& picture = {});
// Draws the loading screen for a window of this size with the bar at `progress` (0..1; the fill slides in, as it does in the game).
Bitmap compose_loading(const LoadingScreen& s, int w, int h, double progress);

// Layout units for the launch screen and the loading screen. A portrait window is taken as 360 dp wide (a phone, and a tablet at the same proportions). A window wider than it is tall
// uses the same layout as a phone of its height, so the logos never outgrow the window; the loading screen is then a square panel (the game's own picture is square) centred in the window.
double splash_dp(int w, int h);
int loading_panel_width(int w, int h);
// Reads the two launch-screen logos from the APK (largest density) and decodes them.
Splash load_splash(const std::string& apk_path);
// Area-averaged resize that keeps the edges clean at any window size.
Bitmap resized_cover(const Bitmap& in, int w, int h);   // scaled to cover w x h, centred, the rest cropped
Bitmap resized(const Bitmap& in, int w, int h);
// The finished launch screen for a window of this size: the theme colour with the centre logo and the bottom logo placed as the Android theme places them.
Bitmap compose_splash(const Splash& s, int w, int h);
// The same screen with the Outfit7 logo animation at `seconds` into it (falls back to the still logo when the animation cannot be played).
Bitmap compose_splash_animated(const Splash& s, int w, int h, double seconds);
constexpr double kSplashSeconds = 45.0 / 24.0;   // 45 frames at 24 per second
}  // namespace gru_player
