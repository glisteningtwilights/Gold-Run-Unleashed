#pragma once
#include <atomic>
#include <functional>
#include <string>
#include "gru/jni.h"

namespace gru {

// Size of the screen the engine sees (set before the session starts).
void set_display_size(int width, int height);

// Registers the stand-ins for the Android/Unity Java classes the engine calls into.
extern std::atomic<float> g_game_progress;   // the game's own loading progress, 0..1
extern std::atomic<bool> g_ui_settled;    // the game has had time to lay its UI out at full texture size; only then is the game shown
extern std::atomic<bool> g_loading_hidden;   // the game asked for its loading screen to go away
// Rewarded videos and purchases have no shop or ad network behind them here: the player is asked instead, or gets the item straight away.
enum class Offer { Off, Ask, Give };
struct Offers {
    Offer ads = Offer::Off, purchases = Offer::Off;
    std::function<bool(const std::string& title, const std::string& question)> ask;   // shows the question and waits for the answer; without it the answer is yes
};
extern std::atomic<int> g_patch_soon;   // counts down the frames in which the widescreen patches look for something new right away: a page is about to open that stays only briefly
extern std::atomic<int> g_screen_soon;  // the same for a screen or page that has just been made, for the event screens only
extern Offers g_offers;   // set before the session starts
void open_offers(Machine& m);   // once the game's code is running: lets it show them at all
// What the phone's on-screen keyboard would do: the game opens it for a text field, and the PC's keyboard then types into it (Session::type).
struct TextInput { bool open = false; std::string text; int limit = 0; };
extern TextInput g_text_input;
void install_android_java(Jvm& jvm, const std::string& data_dir);

// Touch input: builds a Java MotionEvent stand-in the engine can read through JNI (pass it to UnityPlayer.nativeInjectEvent).
struct TouchPointer { int id; float x, y; };
constexpr int kActionDown = 0, kActionUp = 1, kActionMove = 2, kActionCancel = 3, kActionPointerDown = 5, kActionPointerUp = 6;
// Keyboard and mouse events, built the way Android builds them for a physical keyboard and mouse. Keycodes are Android's (A = 29, DPAD_LEFT = 21, ESCAPE = 111 ...).
constexpr int kKeyDown = 0, kKeyUp = 1;
constexpr int kActionHoverMove = 7, kActionScroll = 8, kActionButtonPress = 11, kActionButtonRelease = 12;
uint64_t new_key_event(Jvm& jvm, int action, int keycode, int scancode, int meta, int repeat, int unicode, int64_t down_time_ns, int64_t event_time_ns, bool gamepad = false);
uint64_t new_mouse_event(Jvm& jvm, int action, float x, float y, int buttons, int action_button, float vscroll, float hscroll, int64_t down_time_ns, int64_t event_time_ns);
uint64_t new_motion_event(Jvm& jvm, int action, const std::vector<TouchPointer>& pointers, int64_t down_time_ns, int64_t event_time_ns);

}  // namespace gru
