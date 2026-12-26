#include "gru/session.h"
#include "gru/detour.h"
#include "gru/prof.h"
#include <array>
#include <map>
#include <set>
#include <algorithm>
#include "gru/android_java.h"
#include "gru/audio.h"
#include "gru/country.h"
#include "gru/links.h"
#include "gru/events.h"
#include "gru/gles.h"
#include "gru/vk.h"
#include "gru/il2cpp_bridge.h"
#include "ramps.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

namespace gru {

// The engine asks the system how many cores and how much memory there are by reading Linux's /proc and /sys.
// Windows has neither, so the player writes the answers to a folder and points those paths at it.
static std::string write_sysinfo(const std::string& dir) {
    namespace fs = std::filesystem; std::error_code ec;
    unsigned cores = std::thread::hardware_concurrency(); if (cores < 1) cores = 1; if (cores > 16) cores = 16;   // what this PC really has (the guest's per-core bookkeeping stops at 16)
    if (const char* fc = std::getenv("GRU_FAKE_CORES")) cores = unsigned(std::atoi(fc));
    unsigned long long kb = 4ull * 1024 * 1024;
    if (const char* fm = std::getenv("GRU_FAKE_MEM_MB")) kb = std::strtoull(fm, nullptr, 10) * 1024;
#ifdef _WIN32
    MEMORYSTATUSEX ms{}; ms.dwLength = sizeof ms; if (GlobalMemoryStatusEx(&ms)) kb = ms.ullTotalPhys / 1024;   // the real amount of memory
#endif
    fs::create_directories(dir + "/proc", ec); fs::create_directories(dir + "/sys/devices/system/cpu", ec);
    { std::ofstream f(dir + "/proc/cpuinfo", std::ios::binary);
      for (unsigned i = 0; i < cores; i++) f << "processor\t: " << i << "\nBogoMIPS\t: 38.40\nFeatures\t: fp asimd evtstrm aes pmull sha1 sha2 crc32 atomics fphp asimdhp\nCPU implementer\t: 0x41\nCPU architecture: 8\nCPU variant\t: 0x1\nCPU part\t: 0xd0c\nCPU revision\t: 1\n\n";
      f << "Hardware\t: Generic PC\n"; }
    { std::ofstream f(dir + "/proc/meminfo", std::ios::binary); f << "MemTotal:       " << kb << " kB\nMemFree:        " << kb / 2 << " kB\nMemAvailable:   " << kb / 2 << " kB\n"; }
    std::string last = "0-" + std::to_string(cores - 1);
    for (const char* n : {"present", "possible", "online"}) { std::ofstream f(dir + "/sys/devices/system/cpu/" + n, std::ios::binary); f << last << "\n"; }
    for (unsigned i = 0; i < cores; i++) {
        std::string c = dir + "/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpufreq"; fs::create_directories(c, ec);
        { std::ofstream cap(dir + "/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpu_capacity", std::ios::binary); cap << "1024\n"; }
        for (const char* n : {"cpuinfo_max_freq", "scaling_max_freq"}) { std::ofstream f(c + "/" + n, std::ios::binary); f << "2800000\n"; }
    }
    return dir;
}

Session::Session() = default;
Session::~Session() = default;

uint64_t Session::native(const char* tail) const {
    auto it = jvm_->natives.find(std::string("com/unity3d/player/") + tail);
    return it == jvm_->natives.end() ? 0 : it->second;
}

bool Session::start(const SessionOptions& opt, std::string& err) {
    event_plan_ = opt.event_plan; city_snow_ = opt.city_snow;
    auto step = [&](const char* text, double f) { std::fprintf(stderr, "step: %s\n", text); if (opt.on_step) opt.on_step(text, f); };
    machine_ = std::make_unique<Machine>();
    Machine& m = *machine_; m.start_preemption();
    m.data_dir = opt.data_dir; m.user_dir = opt.user_dir; m.cache_dir = opt.cache_dir.empty() ? opt.user_dir + "/cache" : opt.cache_dir; m.apk_path = opt.assets_path.empty() ? opt.apk_path : opt.assets_path;
#ifndef _WIN32
    if (std::getenv("GRU_FAKE_SYSINFO"))
#endif
        m.sysinfo_dir = write_sysinfo(m.cache_dir + "/sysinfo");
    { std::error_code ec; std::filesystem::create_directories(opt.user_dir, ec);
      std::filesystem::create_directories(m.cache_dir, ec);
      if (m.cache_dir != opt.user_dir + "/cache") for (const char* old : {"/cache/sysinfo", "/cache/gl_programs"}) std::filesystem::remove_all(opt.user_dir + old, ec);
      for (const char* old : {"/cache", "/files", "/obb"}) std::filesystem::remove(opt.user_dir + old, ec);   // empty folders earlier versions made (remove() leaves any that hold something)
      // saves from earlier versions lived in a package-named folder: move them up one level
      for (const auto& e : std::filesystem::directory_iterator(opt.user_dir, ec)) { const std::string n = e.path().filename().string(); if (n.compare(0, 4, "com.") != 0 || !e.is_directory()) continue;
          std::error_code ec2; std::filesystem::remove_all(e.path() / "files" / "il2cpp", ec2); std::filesystem::remove_all(e.path() / "files" / "MeshCache", ec2);
          if (std::filesystem::exists(e.path() / "shared_prefs")) { std::filesystem::create_directories(opt.user_dir + "/preferences", ec2); for (const auto& f : std::filesystem::directory_iterator(e.path() / "shared_prefs", ec2)) std::filesystem::rename(f.path(), opt.user_dir + "/preferences/" + f.path().filename().string(), ec2); }
          if (std::filesystem::exists(e.path() / "files")) { std::filesystem::create_directories(opt.user_dir + "/files", ec2); for (const auto& f : std::filesystem::directory_iterator(e.path() / "files", ec2)) std::filesystem::rename(f.path(), opt.user_dir + "/files/" + f.path().filename().string(), ec2); }
          std::filesystem::remove_all(e.path(), ec2); break; }
      for (const char* regen : {"/files/il2cpp", "/files/MeshCache"}) std::filesystem::remove_all(opt.user_dir + regen, ec); }
    step("Loading the game libraries", 0.10);
    const std::pair<const char*, uint64_t> libs[] = {{"libil2cpp.so", 0x10000000}, {"libmain.so", 0x1C000000}, {"libunity.so", 0x20000000}};
    for (auto& [n, base] : libs) if (!m.load_library(opt.lib_dir + "/" + n, base, err)) { err = std::string("could not load ") + n + ": " + err; return false; }
    win_w_ = opt.width; win_h_ = opt.height; set_display_size(opt.width, opt.height); set_native_size(opt.width, opt.height);
    step("Starting graphics", 0.40);
    install_graphics(m, opt.width, opt.height);
    jvm_ = std::make_unique<Jvm>(m);
    install_android_java(*jvm_, m.data_dir);
    step("Preparing the engine", 0.50);
    for (auto& [n, base] : libs) { auto* img = m.image(n); for (uint64_t fn : img->init_array) m.call(fn, {0, 0, 0}); }
    for (const char* n : {"libmain.so", "libunity.so"}) {
        auto* img = m.image(n); auto e = img->exports.find("JNI_OnLoad");
        if (e != img->exports.end()) m.call(e->second, {jvm_->java_vm(), 0});
    }
    step("Starting the engine", 0.70);
    uint64_t init = native("UnityPlayer.initJni(Landroid/content/Context;I)V");
    if (!init) { err = "the engine did not register its native methods"; return false; }
    m.call(init, {jvm_->env(), jvm_->new_instance("com/unity3d/player/UnityPlayer"), jvm_->new_instance("android/app/Activity"), 0});
    player_ = jvm_->new_instance("com/unity3d/player/UnityPlayerForActivityOrService");
    const char* P = "UnityPlayerForActivityOrService";
    auto pn = [&](const char* tail) { return native((std::string(P) + tail).c_str()); };
    render_ = pn(".nativeRender()Z"); inject_ = native("UnityPlayer.nativeInjectEvent(Landroid/view/InputEvent;)Z"); focus_ = pn(".nativeFocusChanged(Z)V");
    if (!render_) { err = "the engine has no render entry point"; return false; }
    step("Loading game data", 0.85);
    set_focus(true);
    recreate_ = pn(".nativeRecreateGfxState(ILandroid/view/Surface;)V");
    if (recreate_) m.call(recreate_, {jvm_->env(), player_, 0, jvm_->new_instance("android/view/Surface")});
    if (auto f = pn(".nativeResume()V")) m.call(f, {jvm_->env(), player_});
    return true;
}

void Session::resize(int width, int height) {
    if (width < 2 || height < 2) return;
    win_w_ = width; win_h_ = height;
    set_display_size(width, height); set_native_size(width, height); set_surface_size(width, height); set_vulkan_window_size(width, height);
    std::fprintf(stderr, "[gru] window resized to %dx%d\n", width, height);
    if (recreate_) machine_->call(recreate_, {jvm_->env(), player_, 0, jvm_->new_instance("android/view/Surface")});
    if (wide_) widescreen(true);   // the cameras work their shape out again for the new window
    g_screen_soon = 24;
}

void Session::close() {
    if (!g_loading_hidden) return;   // still loading: nothing new to save
    set_focus(false);
    if (auto pause = native("UnityPlayerForActivityOrService.nativePause()Z")) machine_->call(pause, {jvm_->env(), player_});
    for (int i = 0; i < 100; i++) yield_to_background();   // some of the saving happens on the game's other threads
    std::fprintf(stderr, "[gru] the game was paused and has saved\n"); machine_->print_memory();
}

void Session::set_focus(bool focused) { if (focus_) machine_->call(focus_, {jvm_->env(), player_, uint64_t(focused)}); }

void Session::carry_on_after_errors() {
    // For an error it calls fatal, the game reports it to Android and then sleeps for ever, waiting for Android to close the app. Nothing does that here, so it
    // showed as a freeze (an animation error from switching characters quickly was one). The whole handler is replaced with one of ours, which returns.
    machine_->add_shim("gru_fatal_error", [this](Machine& m, const uint64_t* a) -> uint64_t {   // (string message, string stack), both il2cpp strings
        auto& mem = m.mem();
        auto text = [&](uint64_t s) { std::string out; if (!s) return out; const int n = std::min(mem.read<int32_t>(s + 0x10), 2000);
            for (int i = 0; i < n; i++) { const uint16_t c = mem.read<uint16_t>(s + 0x14 + i * 2);
                if (c < 0x80) out += char(c); else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 63)); }
                else { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 63)); out += char(0x80 | (c & 63)); } }
            return out; };
        const std::string message = text(a[0]);
        std::fprintf(stderr, "[game] fatal error: %s\n%s\n", message.c_str(), text(a[1]).c_str());
        if (on_fatal_error_) on_fatal_error_(message);
        return 0; });
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    uint64_t k = br.klass("Outfit7.Enterprise.NativePlatform", "ExceptionHandlingPlugin");
    uint64_t fatal = k ? br.method(k, "DispatchFatalException", 2) : 0;
    const uint64_t code = fatal ? mem.read<uint64_t>(fatal) : 0;
    if (!code) { std::fprintf(stderr, "[gru] could not patch the game's fatal error handler: an error may freeze the game\n"); return; }
    // The game's compiled code takes it that the handler never returns, so nothing valid follows the call: returning there ran into the next function and looped
    // for ever. Its one caller is changed to call it and then leave through its own ordinary return.
    int callers = 0;
    for (uint64_t at = code - 0x100000; at < code + 0x100000; at += 4) {
        const uint32_t w = mem.read<uint32_t>(at);
        if ((w & 0xFC000000u) != 0x94000000u || at + (int64_t(int32_t(w << 6) >> 6) * 4) != code) continue;   // bl to the handler
        if (mem.read<uint32_t>(at - 8) != 0x52800029u || mem.read<uint32_t>(at - 4) != 0x39001109u) continue;   // after "mark as already sent"
        uint64_t leave = 0;
        for (uint64_t e = at - 12; e > at - 0x80 && !leave; e -= 4)
            if (mem.read<uint32_t>(e) == 0xA9414FF4u && mem.read<uint32_t>(e + 4) == 0xA8C257FEu && mem.read<uint32_t>(e + 8) == 0xD65F03C0u) leave = e;
        if (!leave) continue;
        mem.write<uint32_t>(at - 8, 0x94000000u | (uint32_t((int64_t(code) - int64_t(at - 8)) / 4) & 0x03FFFFFFu));   // bl handler (and do not mark it: later errors are reported too)
        mem.write<uint32_t>(at - 4, 0x14000000u | (uint32_t((int64_t(leave) - int64_t(at - 4)) / 4) & 0x03FFFFFFu));   // b <the caller's return>
        mem.write<uint32_t>(at, 0xD4200000u);                                                                      // never reached
        machine_->invalidate_code(at - 8, 12); callers++;
    }
    if (callers != 1) { std::fprintf(stderr, "[gru] the game's fatal error handler is not as expected (%d callers found): an error may freeze the game\n", callers); return; }
    const uint32_t jump[2] = {0x58000050u, 0xD61F0200u};   // ldr x16, #8; br x16
    mem.write<uint32_t>(code, jump[0]); mem.write<uint32_t>(code + 4, jump[1]); mem.write<uint64_t>(code + 8, machine_->stub_for("gru_fatal_error"));
    machine_->invalidate_code(code, 16);
}
// Debugging aid: a FormatException reaches the log with no callers ("at System.Number.ThrowOverflowOrFormatException" and nothing above), which says nothing
// about what could not be parsed. The throwing function is made to report the game functions on the stack first; it then throws as it always did.
void Session::trace_format_errors() {
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    uint64_t k = br.klass("System", "Number");
    uint64_t method = k ? br.method(k, "ThrowOverflowOrFormatException", 2) : 0;
    const uint64_t code = method ? mem.read<uint64_t>(method) : 0;
    constexpr uint64_t rva = 0x34cf6fc, text_begin = 0x14e4af0, text_end = 0x355f650;   // this build's library
    if (!code || mem.read<uint32_t>(code) != 0xF81E0FFEu || mem.read<uint32_t>(code + 4) != 0xA9014FF4u || mem.read<uint32_t>(code + 8) != 0x36000220u || mem.read<uint32_t>(code + 12) != 0xAA0103E0u) {
        std::fprintf(stderr, "[gru] format errors will not be traced: the game is not as expected\n"); return; }
    const uint64_t base = code - rva;
    fix_animation_loops(base); keep_animations_loaded(base); notice_new_screens(base);
    machine_->add_shim("gru_format_error", [base](Machine& m, const uint64_t* a) -> uint64_t {   // (-, -, stack pointer, return address)
        static int reports = 0; if (reports >= 8) return 0; reports++;
        std::string out = "[game] a number could not be read; called from libil2cpp+0x"; char b[24];
        std::snprintf(b, sizeof b, "%llx", static_cast<unsigned long long>(a[3] - base)); out += b;
        int found = 0;
        for (uint64_t at = a[2]; at < a[2] + 0x1000 && found < 24; at += 8) {   // no frame pointers to follow: every saved value that returns to just after a call
            const uint64_t v = m.mem().read<uint64_t>(at);
            if (v < base + text_begin || v >= base + text_end || (v & 3)) continue;
            const uint32_t w = m.mem().read<uint32_t>(v - 4);
            if ((w & 0xFC000000u) != 0x94000000u && (w & 0xFFFFFC1Fu) != 0xD63F0000u) continue;
            std::snprintf(b, sizeof b, " 0x%llx", static_cast<unsigned long long>(v - base)); out += b; found++; }
        std::fprintf(stderr, "%s\n", out.c_str());
        return 0; });
    // keep the arguments, call the report, put them back, then do what the four replaced instructions did and carry on
    const uint32_t body[18] = {0xa9bd07e0u, 0xa9010fe2u, 0xf90013feu, 0x9100c3e2u, 0xaa1e03e3u, 0x580001b0u, 0xd63f0200u, 0xf94013feu, 0xa9410fe2u, 0xa8c307e0u,
                               0xf81e0ffeu, 0xa9014ff4u, 0x36000080u, 0xaa0103e0u, 0x580000d0u, 0xd61f0200u, 0x580000d0u, 0xd61f0200u};
    const uint64_t at = machine_->alloc(96, 16);
    for (int i = 0; i < 18; i++) mem.write<uint32_t>(at + i * 4, body[i]);
    mem.write<uint64_t>(at + 72, machine_->stub_for("gru_format_error")); mem.write<uint64_t>(at + 80, code + 16); mem.write<uint64_t>(at + 88, code + 0x4c);
    machine_->invalidate_code(at, 96);
    mem.write<uint32_t>(code, 0x58000050u); mem.write<uint32_t>(code + 4, 0xD61F0200u); mem.write<uint64_t>(code + 8, at);   // ldr x16, #8; br x16
    machine_->invalidate_code(code, 16);
}

// "AnimationState is null", every frame, after switching characters. Each layer of a character's animation has two places that take turns: a new state plays in the one the old
// state is not using, and the turn passes on. When a state's animation loops, the game stops it and plays it again (a random pick), but in the place whose turn is next, without
// passing the turn on. The next state then goes to that same place, and if it happens to pick the same animation it overwrites the one still playing. So a loop is
// made to stay in its own place: the turn is changed for the length of that one call. AnimationStateMachineOld.State.Play(animation, layer, ..., is it a new state).
void Session::fix_animation_loops(uint64_t base) {
    static std::set<uint64_t> changed; constexpr uint64_t kTurn = 0x98;   // Layer.AnimationIndex, 0 or 1
    if (!detour(*machine_, base + 0x2911b40, {0xD10203FFu, 0xA9027BFDu, 0xA9036FFCu, 0xA90467FAu}, "gru_animation_turn", [](Machine& m, const uint64_t* a) -> uint64_t {
            auto& g = m.mem(); const uint64_t layer = a[2]; if (!layer) return 0; const auto flip = [&] { g.write<int32_t>(layer + kTurn, g.read<int32_t>(layer + kTurn) < 1); };
            if (changed.erase(layer)) flip();   // back to what it was before the loop
            if (!(a[7] & 1)) { flip(); changed.insert(layer); }
            return 0; })) std::fprintf(stderr, "[gru] looping animations are left as they are: the game is not as expected\n");
}

// The game also unloads animation clips it takes to be unused. There is memory to spare on a PC, so the clips stay loaded. `base` is where the game's library is.
void Session::keep_animations_loaded(uint64_t base) {
    auto& mem = machine_->mem();
    const uint64_t unload = base + 0x290ce28;   // Outfit7.Animation.AnimationClipInfo.Unload
    mem.write<uint32_t>(unload, 0xD65F03C0u);   // ret
    machine_->invalidate_code(unload, 4);
    // Closing the character screen ends with Resources.UnloadUnusedAssets, so the next opening loads and unpacks it all again (about twice as long). The game
    // still cleans up at its other points (changing yards and some screen changes).
    const uint64_t cleanup = base + 0x2dc3aec;   // CharacterSelectionState.OnExit's closing branch to it
    if (mem.read<uint32_t>(cleanup) == 0x140CD0EEu) { mem.write<uint32_t>(cleanup, 0xD65F03C0u); machine_->invalidate_code(cleanup, 4); }
    else std::fprintf(stderr, "[gru] the character screen will reload each time: the game is not as expected\n");
}

void Session::frame() {
    // As soon as the game's own code is running (it reports loading progress): an error during loading froze it just the same.
    if (!errors_patched_ && (g_loading_hidden || g_game_progress > 0)) { errors_patched_ = true; carry_on_after_errors(); trace_format_errors(); open_offers(*machine_); install_links(*machine_); install_country(*machine_); install_events(*machine_, event_plan_); install_ramps(*machine_); if (!city_snow_) stop_boss_snow(*machine_); }
    if (errors_patched_) { country_between_frames(*machine_); ramps_between_frames(*machine_); }
    if (!event_plan_.empty()) events_between_frames(*machine_);
    if (esc_recent_ > 0) esc_recent_--;
    if (quit_in_ > 0 && --quit_in_ == 0 && machine_->quit_hook) { std::fprintf(stderr, "[gru] exit confirmed: closing the window\n"); machine_->quit_hook(); }
    const auto steady = [] { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    audio_pump(*machine_, steady());   // real time: the speakers play at real speed
    const bool prof = g_prof.on;
    if (prof) { g_prof.code_reads = g_prof.gl_ns = g_prof.other_ns = 0; std::fill(g_prof.by_stub.begin(), g_prof.by_stub.end(), 0); }
    const auto t0 = steady();
    machine_->call(render_, {jvm_->env(), player_});
    static long n = 0, logged = 0; n++;
    const int64_t took = steady() - t0;
    if (prof) {   // debug mode: say where the time went. "game code" is everything that is not a call into the runtime, which is the translated game plus the translator building code the first time it runs
        static int64_t sum_took = 0, sum_gl = 0, sum_other = 0, sum_reads = 0; sum_took += took; sum_gl += g_prof.gl_ns; sum_other += g_prof.other_ns; sum_reads += g_prof.code_reads;
        const auto ms = [](int64_t ns) { return static_cast<double>(ns) / 1e6; };
        if (took > 80000000 && logged < 300) {
            logged++; size_t best[3] = {0, 0, 0}; int64_t bn[3] = {0, 0, 0};
            for (size_t i = 0; i < g_prof.by_stub.size(); i++) { int64_t v = g_prof.by_stub[i]; for (int k = 0; k < 3; k++) if (v > bn[k]) { for (int m = 2; m > k; m--) { bn[m] = bn[m - 1]; best[m] = best[m - 1]; } bn[k] = v; best[k] = i; break; } }
            std::fprintf(stderr, "[hitch] frame %ld took %.0f ms: graphics calls %.0f ms, other runtime calls %.0f ms, game code %.0f ms, new code translated: %lld instructions; slowest calls:", n, ms(took), ms(g_prof.gl_ns), ms(g_prof.other_ns), ms(took - g_prof.gl_ns - g_prof.other_ns), static_cast<long long>(g_prof.code_reads));
            for (int k = 0; k < 3; k++) if (bn[k] > 1000000) std::fprintf(stderr, " %s %.0f ms", machine_->stub_name(best[k]).c_str(), ms(bn[k]));
            std::fprintf(stderr, "\n");
        }
        if (n % 1800 == 0) machine_->print_memory();
        if (n % 300 == 0) { std::fprintf(stderr, "[prof] last 300 frames, per frame: %.1f ms total = graphics calls %.1f + other runtime calls %.1f + game code %.1f; new instructions translated %lld\n", ms(sum_took) / 300, ms(sum_gl) / 300, ms(sum_other) / 300, ms(sum_took - sum_gl - sum_other) / 300, static_cast<long long>(sum_reads)); sum_took = sum_gl = sum_other = sum_reads = 0; }
    } else if (took > 80000000 && logged < 300) { logged++; std::fprintf(stderr, "[hitch] frame %ld took %lld ms\n", n, static_cast<long long>(took / 1000000)); }   // a stall on the first frame of a screen is what makes it look wrong
}

void Session::print_java_calls(const char* filter) {
    for (auto& [k, c] : jvm_->java_calls) if (!filter || k.find(filter) != std::string::npos) std::fprintf(stderr, "[javacalls] %s x%d%s\n", k.c_str(), c, jvm_->unimplemented_java.count(k) ? "  (no implementation)" : "");
}

void Session::key(int keycode, bool down, int repeat, int unicode, bool gamepad) {
    if (!inject_) return; int64_t now = Machine::now_ns(); if (down && !repeat) key_down_ns_ = now;
    if (!down) patch_input_ = 6;
    auto ev = new_key_event(*jvm_, down ? kKeyDown : kKeyUp, keycode, 0, 0, repeat, unicode, key_down_ns_, now, gamepad);
    machine_->call(inject_, {jvm_->env(), player_, ev});
}

void Session::mouse(int action, float x, float y, int buttons, int action_button, float vscroll, float hscroll) {
    if (!inject_) return; int64_t now = Machine::now_ns(); if (action == kActionDown) mouse_down_ns_ = now;
    if (action != kActionHoverMove && action != kActionScroll) { static int n = 0; if (n++ < 400) std::fprintf(stderr, "[input] to the game: mouse action %d at %.0f,%.0f buttons %d\n", action, x, y, buttons); }
    auto ev = new_mouse_event(*jvm_, action, x, y, buttons, action_button, vscroll, hscroll, mouse_down_ns_, now);
    machine_->call(inject_, {jvm_->env(), player_, ev});
}

// Small values handed to the game for one call live in a fixed block (the machine's allocator never frees, so allocating per call leaked a little every time).
static uint64_t tmp_slot(Machine& m, int slot) { static uint64_t base = m.alloc(16 * 32); return base + 16 * uint64_t(slot & 31); }

void Session::touch(int action, int id, float x, float y) {
    if (!inject_) return;
    if (action == kActionUp) patch_input_ = 6;
    int64_t now = Machine::now_ns();
    if (action == kActionDown) { down_.push_back({id, x, y}); down_ns_ = now; }
    else for (auto& p : down_) if (p.id == id) { p.x = x; p.y = y; }
    std::vector<TouchPointer> ptrs = down_;
    auto ev = new_motion_event(*jvm_, action, ptrs, down_ns_, now);
    machine_->call(inject_, {jvm_->env(), player_, ev});
    if (action == kActionUp || action == kActionCancel) { for (size_t i = 0; i < down_.size(); i++) if (down_[i].id == id) { down_.erase(down_.begin() + i); break; } }
}

}  // namespace gru

namespace gru {
bool Session::move_character(int direction) {   // 0 left, 1 right, 2 up (jump), 3 down (slide)
    // The game's own movement call, with its MoveActions flags (Left 1, Right 2, Jump 4, Down 8). No touches are made. (The swipe handlers on the input controller throw when
    // nothing has touched the screen, so they are not used.) The game says whether it took the move; a refused one is logged a few times to help tune it.
    static const int action[] = {1, 2, 4, 8}; static const char* names[] = {"left", "right", "jump", "down"};
    if (direction < 0 || direction > 3) return false;
    Il2cppBridge br(*machine_);
    uint64_t mgr = br.call_static("Outfit7.TalkingTomGoldRun.GameState", "TtgrGameStateManager", "get_Instance"); if (!mgr) return false;
    uint64_t cur = br.call_method(mgr, "get_CurrentState"); if (!cur || br.class_name(cur) != "RunnerState") return false;
    uint64_t v = tmp_slot(*machine_, 0); machine_->mem().write<uint64_t>(v, uint64_t(action[direction]));
    bool found = false; uint64_t r = br.call_method(cur, "TryMoveCharacter", {v}, &found);
    uint64_t p = r ? br.unbox(r) : 0; bool took = p && machine_->mem().read<uint8_t>(p) != 0;
    static int logged = 0; if (logged < 40) { logged++; std::fprintf(stderr, "[input] move %s -> %s\n", names[direction], !found ? "method not found" : took ? "taken" : "refused by the game"); }
    return took;
}
void Session::quality(bool fix) {
    // The game turns texture reduction on for devices it thinks are weak, and sizes some of its UI from the (reduced) texture size, so the UI comes out small and
    // jumps to full size when the textures are later reloaded. This PC has no such limit, so reduction is switched off, and kept off whenever the game switches it on.
    Il2cppBridge br(*machine_); const char* ns = "UnityEngine"; auto& mem = machine_->mem();
    auto geti = [&](const char* n) { uint64_t o = br.call_static(ns, "QualitySettings", n); uint64_t p = o ? br.unbox(o) : 0; return p ? int(mem.read<int32_t>(p)) : -1; };
    auto setv = [&](const char* n, int v) { uint64_t m = machine_->alloc(8); mem.write<uint64_t>(m, uint64_t(v)); br.call_static(ns, "QualitySettings", n, {m}); };
    if (!fix) return;
    static bool said = false; if (!said) { said = true; std::fprintf(stderr, "[quality] texture reduction and mip streaming are kept off from now on (quality level %d)\n", geti("GetQualityLevel")); }
    setv("set_streamingMipmapsActive", 0); setv("set_globalTextureMipmapLimit", 0);
}
void Session::frame_rate(int fps) {
    // The engine paces itself to the limit the game asks for (60) with its own waits, so a different limit has to be told to it too. Only written when it differs.
    Il2cppBridge br(*machine_); const char* ns = "UnityEngine"; auto& mem = machine_->mem(); const int want = (fps > 0 && fps <= 120) ? fps : 120;   // above ~120 the game's own clock stops advancing (seen at 144, 240, 500, 1000)
    auto geti = [&](const char* cls, const char* n) { uint64_t o = br.call_static(ns, cls, n); uint64_t p = o ? br.unbox(o) : 0; return p ? int(mem.read<int32_t>(p)) : -2; };
    auto seti = [&](const char* cls, const char* n, int v) { uint64_t m = machine_->alloc(8); mem.write<uint64_t>(m, uint64_t(uint32_t(v))); br.call_static(ns, cls, n, {m}); };
    const int cur = geti("Application", "get_targetFrameRate");
    { static int first = 0; if (first++ < 2) std::fprintf(stderr, "[fps] the game asks for %d frames per second, vertical sync %d\n", cur, geti("QualitySettings", "get_vSyncCount")); }
    if (cur != -2 && cur != want) { seti("Application", "set_targetFrameRate", want); static int said = 0; if (said++ < 5) std::fprintf(stderr, "[fps] the game's limit %d is now %d\n", cur, want); }
    if (geti("QualitySettings", "get_vSyncCount") > 0) seti("QualitySettings", "set_vSyncCount", 0);
}
void Session::time_probe() {
    // The game's own view of time and screen size, once a second, so a UI that moves too slowly can be traced to the clock it is driven by.
    Il2cppBridge br(*machine_); const char* ns = "UnityEngine";
    auto f = [&](const char* cls, const char* n) { uint64_t o = br.call_static(ns, cls, n); uint64_t p = o ? br.unbox(o) : 0; return p ? machine_->mem().read<float>(p) : -1.0f; };
    auto i = [&](const char* cls, const char* n) { uint64_t o = br.call_static(ns, cls, n); uint64_t p = o ? br.unbox(o) : 0; return p ? int(machine_->mem().read<int32_t>(p)) : -1; };
    std::fprintf(stderr, "[time] scale=%.3f dt=%.4f unscaled_dt=%.4f unscaled_time=%.2f real=%.2f screen=%dx%d\n", f("Time", "get_timeScale"), f("Time", "get_deltaTime"), f("Time", "get_unscaledDeltaTime"), f("Time", "get_unscaledTime"), f("Time", "get_realtimeSinceStartup"), i("Screen", "get_width"), i("Screen", "get_height"));
    std::fprintf(stderr, "[screen] dpi=%.2f dpi_factor=%.3f target_fps=%d vsync=%d\n", f("Screen", "get_dpi"), f("QualitySettings", "get_resolutionScalingFixedDPIFactor"), i("Application", "get_targetFrameRate"), i("QualitySettings", "get_vSyncCount"));
}

// Every canvas and canvas scaler the game has, with the numbers that decide how big its UI is. Debug aid: a UI that is the wrong size shows up here as a scale factor
// or reference resolution that differs from what the screen size would give.
void Session::canvas_probe() {
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    uint64_t obj = br.klass("UnityEngine", "Object"), canvas = br.klass("UnityEngine", "Canvas");
    if (!obj || !canvas) { std::fprintf(stderr, "[canvas] classes not found (Object %llx, Canvas %llx)\n", (unsigned long long)obj, (unsigned long long)canvas); return; }
    uint64_t find = br.method(obj, "FindObjectsOfType", 2); if (!find) { for (auto& mm : br.find("FindObjects", "Object")) std::fprintf(stderr, "[canvas] have %s.%s/%d\n", mm.cls.c_str(), mm.name.c_str(), mm.params); for (auto& mm : br.find("get_scaleFactor", "Canvas")) std::fprintf(stderr, "[canvas] have %s.%s/%d\n", mm.cls.c_str(), mm.name.c_str(), mm.params); return; }
    auto str = [&](uint64_t o) { std::string r; if (!o) return r; int n = mem.read<int32_t>(o + 0x10); for (int k = 0; k < n && k < 48; k++) { uint16_t c = mem.read<uint16_t>(o + 0x14 + 2 * k); r += c < 128 ? char(c) : '?'; } return r; };
    auto fl = [&](uint64_t o, const char* n) { uint64_t b = br.call_method(o, n); uint64_t p = b ? br.unbox(b) : 0; return p ? mem.read<float>(p) : -1.0f; };
    auto in = [&](uint64_t o, const char* n) { uint64_t b = br.call_method(o, n); uint64_t p = b ? br.unbox(b) : 0; return p ? int(mem.read<int32_t>(p)) : -1; };
    auto each = [&](uint64_t k, auto fn) { uint64_t arr = br.invoke(find, 0, {br.type_object(k), 0}); if (!arr) return; int n = mem.read<int32_t>(arr + 0x18); for (int j = 0; j < n && j < 60; j++) fn(mem.read<uint64_t>(arr + 0x20 + 8 * j)); };
    each(canvas, [&](uint64_t c) { if (!in(c, "get_isRootCanvas") && false) return;
        uint64_t rd = br.call_method(c, "get_renderingDisplaySize"); uint64_t rp = rd ? br.unbox(rd) : 0;
        std::fprintf(stderr, "[canvas] %-28s mode=%d scale=%.3f order=%d display=%.0fx%.0f\n", str(br.call_method(c, "get_name")).c_str(), in(c, "get_renderMode"), fl(c, "get_scaleFactor"), in(c, "get_sortingOrder"), rp ? mem.read<float>(rp) : -1.f, rp ? mem.read<float>(rp + 4) : -1.f); });
}
void Session::wide_probe() {
    Il2cppBridge br(*machine_); auto& mem = machine_->mem(); const char* ns = "Outfit7.Util.CameraUtil"; const char* cls = "CameraAspectRatioFix";
    auto f = [&](const char* n) { uint64_t o = br.call_static(ns, cls, n); uint64_t p = o ? br.unbox(o) : 0; return p ? mem.read<float>(p) : -1.0f; };
    auto b = [&](const char* n) { uint64_t o = br.call_static(ns, cls, n); uint64_t p = o ? br.unbox(o) : 0; return p ? int(mem.read<uint8_t>(p)) : -1; };
    std::fprintf(stderr, "[wide] aspect=%.4f min_supported=%.4f can_clip=%d debug_disable=%d\n", f("get_AspectRatio"), f("get_MinSupportedAspectRatio"), b("get_CanClipCanvas"), b("get_DebugDisableClipCanvas"));
}
void Session::widescreen(bool on) {
    wide_ = on;
    Il2cppBridge br(*machine_); auto& mem = machine_->mem(); uint64_t v = machine_->alloc(8); mem.write<uint64_t>(v, on ? 1 : 0);
    br.call_static("Outfit7.Util.CameraUtil", "CameraAspectRatioFix", "set_DebugDisableClipCanvas", {v});
    uint64_t obj = br.klass("UnityEngine", "Object"); uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find) return;
    int n_total = 0;
    auto each = [&](const char* ns2, const char* cls2, const char* m1, const char* m2) {   // ask every such component in the scene to work its size out again
        uint64_t k = br.klass(ns2, cls2); if (!k) { std::fprintf(stderr, "[wide] class %s not found\n", cls2); return; }
        uint64_t arr = br.invoke(find, 0, {br.type_object(k), 0}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0;
        for (int j = 0; j < n && j < 40; j++) { uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j); bool f1 = false, f2 = false; br.call_method(c, m1, {}, &f1); if (m2) br.call_method(c, m2, {}, &f2); n_total++;
            std::fprintf(stderr, "[wide] %s #%d: %s %s\n", cls2, j, f1 ? "ok" : "no method", m2 ? (f2 ? "ok" : "no method") : ""); }
    };
    each("Outfit7.Util.CameraUtil", "CameraAspectRatioFix", "Recalculate", nullptr);
    each("Outfit7.TalkingTomGoldRun.Utils.CameraUtils", "CameraAspectRatioViewportRect", "SetCorrectSize", "OnViewportChanged");
    each("Outfit7.TalkingTomGoldRun.Utils.CameraUtils", "O7CameraAspectRatio", "SetCorrectSize", "OnViewportChanged");
}
void Session::widescreen_patches(bool on) { patches_ = on; if (!on) bottom_patched_ = false; }
// Widescreen Patches. Each patch only moves the game's own layout objects and puts them back when the window is no longer wide, so the plain widescreen mode stays as the original lays things out.

// Character screen: seven carousel slots instead of five, so that a wide window shows five characters and the two outermost slots stay just off-screen (they are where the next character is loaded).
// The slot count is compiled into the game's code, so a few instructions are rewritten in memory. Every edit states the instruction it expects to find; if any differs (another game build) nothing is touched.
// True from the frame the patched character screen goes away until slots_tick has put the original code back. Checked every frame: the screen can be reopened
// within a few frames, and it then starts with five slots while the code still expects seven, which breaks the game.
bool Session::slots_closed() {
    if (!slots_ctl_) return false;
    Il2cppBridge br(*machine_);
    uint64_t b = br.call_method(slots_ctl_, "get_isActiveAndEnabled"); uint64_t p = b ? br.unbox(b) : 0;
    return !p || !machine_->mem().read<uint8_t>(p);
}

void Session::slots_tick() {
    if (slots_state_ < 0 || !patches_ || !wide_) return;
    struct Edit { uint64_t rva; uint32_t was, now; };
    static const Edit kEdits[] = {
        {0x2b27c08, 0x5100080a, 0x51000c0a}, {0x2b27c18, 0x528000b8, 0x528000f8}, {0x2b279f4, 0x7100091f, 0x71000d1f}, {0x2b27a00, 0x52800021, 0x52800041},
        {0x2b23050, 0x71000d1f, 0x7100111f}, {0x2b2305c, 0x52800041, 0x52800061}, {0x2b27aa4, 0x71000d1f, 0x7100111f}, {0x2b27ab0, 0x52800061, 0x52800081},
        {0x2b28728, 0x7100151f, 0x71001d1f}, {0x2b28938, 0x7100151f, 0x71001d1f}, {0x2b28220, 0x51000a89, 0x51000e89}, {0x2b28224, 0x11000a8b, 0x11000e8b},
        {0x2b280b8, 0x7100081f, 0x71000c1f}, {0x2b280c4, 0x7100041f, 0x7100081f}, {0x2daf5a0, 0x710006df, 0x71000adf}, {0x2daf71c, 0x7100113f, 0x7100193f},
        {0x2daf724, 0xf9402100, 0xf9402900}, {0x2db0124, 0x7100113f, 0x7100193f}, {0x2db012c, 0xf9402100, 0xf9402900}, {0x2db0dd8, 0x7100103f, 0x7100183f},
        {0x2db1060, 0x52800089, 0x528000c9}};
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    if (!ctl_class_) { auto m = br.find("MoveSideCharactersOffScreen", "CharacterSelectionController"); if (m.empty()) { slots_state_ = -1; return; } ctl_class_ = m[0].klass; }
    uint64_t obj = br.klass("UnityEngine", "Object"), tcls = br.klass("UnityEngine", "Transform");
    uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0, inst = obj ? br.method(obj, "Instantiate", 1) : 0; if (!find || !tcls || !inst) return;
    const ElfImage* img = machine_->image("libil2cpp.so"); if (!img) { slots_state_ = -1; return; } const uint64_t base = img->base;
    auto code_is = [&](bool edited) { for (auto& e : kEdits) if (mem.read<uint32_t>(base + e.rva) != (edited ? e.now : e.was)) return false; return true; };
    auto write_code = [&](bool edited) { for (auto& e : kEdits) mem.write<uint32_t>(base + e.rva, edited ? e.now : e.was); machine_->invalidate_code(base + 0x2b20000, 0x100000); };
    {   // With the upgrades panel open the game pushes its two outer (hidden) slots further out, picking them by number. The character right of the centre can end up
        // with that push (seen as standing too far right). A wide window needs no push at all, so the function is told to return none, open screen or not.
        constexpr uint32_t kRva = 0x2db0dcc, kWas = 0x34000108, kNone = 0x14000008;   // cbz w8, +0x20  ->  b +0x20
        const bool none = win_h_ <= 0 || float(win_w_) / float(win_h_) > 1.45f;
        const uint32_t word = mem.read<uint32_t>(base + kRva), want = none ? kNone : kWas;
        if ((word == kWas || word == kNone) && word != want) { mem.write<uint32_t>(base + kRva, want); machine_->invalidate_code(base + 0x2b20000, 0x100000); }
    }
    const bool patched = code_is(true);
    // Looking for the screen goes through every object in the game, slow enough to be felt as stutter. So it is only looked for while the game says that screen is up.
    if (!slots_ctl_ && !patched) {
        const uint64_t game = br.call_static("Outfit7.TalkingTomGoldRun.GameState", "TtgrGameStateManager", "get_Instance");
        const uint64_t state = game ? br.call_method(game, "get_CurrentState") : 0;
        const std::string name = state ? br.class_name(state) : "";
        if (name.find("CharacterSelection") == std::string::npos) return;
    }
    uint64_t arr = br.invoke(find, 0, {br.type_object(ctl_class_), 0}); const int n = arr ? mem.read<int32_t>(arr + 0x18) : 0;
    if (n < 1) {   // the screen is closed: put the original code back, so that the next opening (which starts with five slots again) finds code and data that agree
        slots_ctl_ = 0;
        if (patched && slots_mgr_) {
            uint64_t list = br.class_name(slots_mgr_) == "CharacterSelectionManager" ? mem.read<uint64_t>(slots_mgr_ + 0x88) : 0;
            const int size = list ? mem.read<int32_t>(list + 0x18) : 0; uint64_t items = list ? mem.read<uint64_t>(list + 0x10) : 0;
            if (list && items && size == 7) {   // the shown characters: the middle five are the ones the original code expects
                for (int k = 0; k < 5; k++) mem.write<uint64_t>(items + 0x20 + 8 * k, mem.read<uint64_t>(items + 0x20 + 8 * (k + 1)));
                mem.write<uint64_t>(items + 0x20 + 8 * 5, 0); mem.write<uint64_t>(items + 0x20 + 8 * 6, 0); mem.write<int32_t>(list + 0x18, 5); mem.write<int32_t>(list + 0x1c, mem.read<int32_t>(list + 0x1c) + 1);
                write_code(false); std::fprintf(stderr, "[patch] character screen closed: original slots restored\n");
            }
        }
        return;
    }
    uint64_t c = mem.read<uint64_t>(arr + 0x20); if (!c) return;
    if (!patched && !code_is(false)) { std::fprintf(stderr, "[patch] character screen: this game build differs, the original layout is kept\n"); slots_state_ = -1; return; }
    if (!slots_buf_) slots_buf_ = machine_->alloc(256);
    uint64_t sets[2] = {mem.read<uint64_t>(c + 0x28), mem.read<uint64_t>(c + 0x30)}; if (!sets[0] || !sets[1]) return;
    const int len0 = mem.read<int32_t>(sets[0] + 0x18), len1 = mem.read<int32_t>(sets[1] + 0x18);
    auto str = [&](uint64_t o) { std::string r; if (!o) return r; int m = mem.read<int32_t>(o + 0x10); for (int k = 0; k < m && k < 40; k++) { uint16_t ch = mem.read<uint16_t>(o + 0x14 + 2 * k); r += ch < 128 ? char(ch) : '?'; } return r; }; (void)str;
    auto vec = [&](uint64_t o, const char* getter, float* out) { uint64_t b = br.call_method(o, getter); uint64_t p = b ? br.unbox(b) : 0; if (!p) return false; for (int i = 0; i < 3; i++) out[i] = mem.read<float>(p + 4 * i); return true; };
    auto setvec = [&](uint64_t o, const char* setter, const float* v) { for (int i = 0; i < 3; i++) mem.write<float>(slots_buf_ + 4 * i, v[i]); br.call_method(o, setter, {slots_buf_}); };
    const float aspect = win_w_ > 0 && win_h_ > 0 ? float(win_w_) / float(win_h_) : 1.78f;
    const bool widewin = aspect > 1.45f;
    const float half = 1.5f * aspect, dw = std::min(1.3f, std::max(0.55f, (half + 0.75f) / 3));   // how far the window sees sideways; the outer slots sit just beyond that
    uint64_t mgr = mem.read<uint64_t>(c + 0x68); if (mgr) slots_mgr_ = mgr;
    slots_ctl_ = c;
    uint64_t convert_centre = 0;
    if (len0 == 5 || len1 == 5 || !patched) {   // a freshly opened screen (five slots), or one whose code is still the original
        if (!mgr) return;
        uint64_t centre_obj = br.call_method(mgr, "get_CurrentCenterCharacter");   // read with the code as it is now
        if (!centre_obj) return;
        uint64_t centre_data = machine_->call(base + 0x2d29efc, {centre_obj, 0});   // what the game itself does before SetCenterCharacter: the character's data, whose field +0x10 is what it takes
        uint64_t center = centre_data ? mem.read<uint64_t>(centre_data + 0x10) : 0;
        if (!center) return;
        uint64_t newarr[2] = {sets[0], sets[1]};
        if (len0 == 5 && len1 == 5) for (int s = 0; s < 2; s++) {
            uint64_t old = sets[s]; uint64_t na = br.call_raw("il2cpp_array_new", {tcls, 7}); if (!na) { std::fprintf(stderr, "[patch] character screen: could not make the position list\n"); slots_state_ = -1; return; }
            uint64_t src[2] = {mem.read<uint64_t>(old + 0x20), mem.read<uint64_t>(old + 0x20 + 8 * 4)}, cl[2] = {0, 0};
            for (int k = 0; k < 2; k++) { uint64_t r = br.invoke(inst, 0, {src[k]}); if (!r || br.class_name(r) != "Transform") { std::fprintf(stderr, "[patch] character screen: could not copy a slot position (%s)\n", r ? br.class_name(r).c_str() : "null"); slots_state_ = -1; return; }
                uint64_t par = br.call_method(src[k], "get_parent"); if (par) br.call_method(r, "set_parent", {par}); cl[k] = r; }
            mem.write<uint64_t>(na + 0x20, cl[0]); for (int i = 0; i < 5; i++) mem.write<uint64_t>(na + 0x20 + 8 * (i + 1), mem.read<uint64_t>(old + 0x20 + 8 * i)); mem.write<uint64_t>(na + 0x20 + 8 * 6, cl[1]);
            newarr[s] = na;
        }
        else if (len0 != 7 || len1 != 7) return;   // neither five nor seven: not ours to touch
        if (!patched) write_code(true);
        mem.write<uint64_t>(c + 0x28, newarr[0]); mem.write<uint64_t>(c + 0x30, newarr[1]); sets[0] = newarr[0]; sets[1] = newarr[1];
        std::fprintf(stderr, "[patch] character screen: seven slots (window %.2f:1)\n", aspect);
        convert_centre = center;   // the shown list is rebuilt below, once the slots are where they belong: the characters take their places from the slot positions of the moment
    }
    if (mem.read<int32_t>(sets[0] + 0x18) == 7 && mem.read<int32_t>(sets[1] + 0x18) == 7) {   // lay the slots out (the game's own aspect fitters may move them again, so this is repeated)
        for (int s = 0; s < 2; s++) {
            uint64_t tr[7]; float lp[7][3]; bool ok = true; for (int i = 0; i < 7 && ok; i++) { tr[i] = mem.read<uint64_t>(sets[s] + 0x20 + 8 * i); ok = tr[i] && vec(tr[i], "get_localPosition", lp[i]); } if (!ok) continue;
            if (std::getenv("GRU_SLOTS_DEBUG")) { std::fprintf(stderr, "[slots] set %d mode %d:", s, int(mem.read<uint8_t>(mgr + 0x98))); for (int i = 0; i < 7; i++) std::fprintf(stderr, " (%.2f %.2f %.2f)", lp[i][0], lp[i][1], lp[i][2]); std::fprintf(stderr, "\n"); }
            float want[7];
            if (widewin) { for (int i = 0; i < 7; i++) want[i] = lp[3][2] + (i - 3) * dw; }   // five visible, spread over the window, the outer two just past its edges
            else { for (int i = 1; i < 6; i++) want[i] = lp[i][2]; want[0] = lp[1][2] + (lp[1][2] - lp[2][2]); want[6] = lp[5][2] + (lp[5][2] - lp[4][2]); }   // as the original: only the two new slots are placed, beyond the old outer ones
            for (int i = 0; i < 7; i++) if (std::fabs(lp[i][2] - want[i]) > 0.01f) { lp[i][2] = want[i]; setvec(tr[i], "set_localPosition", lp[i]); }
        }
        if (widewin) {   // the backdrop must reach the window's edges
            if (!slots_str_) slots_str_ = machine_->alloc_cstr("CharacterSelectionBG");
            uint64_t name = br.call_raw("il2cpp_string_new", {slots_str_}); uint64_t go = name ? br.call_static("UnityEngine", "GameObject", "Find", {name}) : 0; uint64_t bt = go ? br.call_method(go, "get_transform") : 0; float sc[3];
            if (bt && vec(bt, "get_localScale", sc)) { if (slots_bg_x_ <= 0) slots_bg_x_ = sc[0]; const float w = std::max(slots_bg_x_, 3.0f * aspect + 0.5f); if (std::fabs(sc[0] - w) > 0.01f) { sc[0] = w; setvec(bt, "set_localScale", sc); } }
        }
    }
    if (convert_centre && mgr) {   // rebuild the shown list with seven characters, then do what the game does after that when the screen opens: start their selection animations
        br.call_method(mgr, "SetCenterCharacter", {convert_centre});
        const uint64_t centre = br.call_method(mgr, "get_CurrentCenterCharacter"), list = mem.read<uint64_t>(mgr + 0x88), items = list ? mem.read<uint64_t>(list + 0x10) : 0, all = mem.read<uint64_t>(mgr + 0x28);
        if (centre && mem.read<uint64_t>(centre + 0x18)) machine_->call(base + 0x2d2a98c, {mem.read<uint64_t>(centre + 0x18), 1, 0});   // SetAnimationSelectionCurrent
        for (int i = 0, k = items ? mem.read<int32_t>(list + 0x18) : 0; all && i < k; i++) if (const uint64_t one = mem.read<uint64_t>(items + 0x20 + 8 * i); one && mem.read<uint64_t>(one + 0x18)) machine_->call(base + 0x2b222f4, {all, one, 1, 0});   // Character3DManager.SetAnimationSelectionAction
    }
}

static void ui_tree_dump(Machine& machine, uint64_t patch_buf);
// The widescreen patches find their screens by going through every object in the game, slow enough to be felt as stutter. A screen only needs that soon after it appears:
// after a change of game state, dialog or window size, or (outside a run) after a click or key. Otherwise menus are looked over now and then, and a run not at all.
bool Session::patch_search_due() {
    Il2cppBridge br(*machine_);
    const uint64_t game = br.call_static("Outfit7.TalkingTomGoldRun.GameState", "TtgrGameStateManager", "get_Instance");
    const uint64_t state = game ? br.call_method(game, "get_CurrentState") : 0;
    const std::array<uint64_t, 5> now = {state, br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveModal"),
                                         br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveState"), uint64_t(win_w_), uint64_t(win_h_)};
    if (now != patch_seen_) { patch_seen_ = now; patch_fresh_ = 10; }   // ten looks, half a second apart
    const bool running = state && br.class_name(state) == "RunnerState";
    if (running) patch_input_ = 0;
    if (patch_fresh_ > 0) { patch_fresh_--; return true; }
    if (g_patch_soon > 0) return true;
    if (patch_input_ > 0) { patch_input_--; return true; }
    return !running && ++patch_idle_ % 4 == 0;
}
void Session::patch_tick() {
    if (!patches_ || !wide_) return;
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    { static int tick = 0; if (std::getenv("GRU_UI_TREE") && ++tick % 6 == 0) ui_tree_dump(*machine_, patch_buf_); }
    const bool search = patch_search_due();
    if (search) event_screens_tick();
    uint64_t obj = br.klass("UnityEngine", "Object"), group = br.klass("UnityEngine.UI", "HorizontalLayoutGroup");
    uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find || !group) return;
    if (!patch_buf_) patch_buf_ = machine_->alloc(64);
    auto str = [&](uint64_t o) { std::string r; if (!o) return r; int n = mem.read<int32_t>(o + 0x10); for (int k = 0; k < n && k < 40; k++) { uint16_t c = mem.read<uint16_t>(o + 0x14 + 2 * k); r += c < 128 ? char(c) : '?'; } return r; };
    auto get = [&](uint64_t o, const char* n, float* out, int count) { uint64_t b = br.call_method(o, n); uint64_t p = b ? br.unbox(b) : 0; if (!p) return false; for (int i = 0; i < count; i++) out[i] = mem.read<float>(p + 4 * i); return true; };
    auto put = [&](uint64_t o, const char* n, float x, float y) { mem.write<float>(patch_buf_, x); mem.write<float>(patch_buf_ + 4, y); br.call_method(o, n, {patch_buf_}); };
    {   // Full-screen backgrounds (the settings pages, the end-of-round screen) are a square picture with flat margins that portrait never shows; in a wide window the margins appear as blue bars. Scaled up a little they cover.
        static std::map<uint64_t, std::array<float, 3>> bg_orig; constexpr float kCover = 1.22f;
        uint64_t raw = br.klass("UnityEngine.UI", "RawImage"); uint64_t rarr = search && raw ? br.invoke(find, 0, {br.type_object(raw), 0}) : 0; int rn = rarr ? mem.read<int32_t>(rarr + 0x18) : 0;
        for (int j = 0; j < rn && j < 200; j++) {
            uint64_t c = mem.read<uint64_t>(rarr + 0x20 + 8 * j); uint64_t go = c ? br.call_method(c, "get_gameObject") : 0; if (!go || str(br.call_method(go, "get_name")) != "img_background") continue;
            uint64_t ab = br.call_method(go, "get_activeInHierarchy"); uint64_t ap = ab ? br.unbox(ab) : 0; if (!ap || !mem.read<uint8_t>(ap)) continue;
            uint64_t rt = br.call_method(c, "get_transform"), top = rt; if (!rt) continue;
            for (int k = 0; k < 20; k++) { uint64_t up = br.call_method(top, "get_parent"); if (!up || br.class_name(up) != "RectTransform") break; top = up; }
            float canvas[4], sc[3]; if (!get(top, "get_rect", canvas, 4) || !get(rt, "get_localScale", sc, 3) || canvas[3] < 1) continue;
            const bool wide = canvas[2] / canvas[3] > 1.5f; auto it = bg_orig.find(c);
            auto same = [&](float a, float b) { return std::fabs(a - b) < 0.002f; };
            const bool ours = it != bg_orig.end() && same(sc[0], it->second[0] * kCover) && same(sc[1], it->second[1] * kCover);
            if (wide && !ours) {
                bg_orig[c] = {sc[0], sc[1], sc[2]};
                mem.write<float>(patch_buf_, sc[0] * kCover); mem.write<float>(patch_buf_ + 4, sc[1] * kCover); mem.write<float>(patch_buf_ + 8, sc[2]); br.call_method(rt, "set_localScale", {patch_buf_});
                std::fprintf(stderr, "[patch] background: scaled up to cover a %.0fx%.0f window\n", canvas[2], canvas[3]);
            } else if (!wide && ours) {
                mem.write<float>(patch_buf_, it->second[0]); mem.write<float>(patch_buf_ + 4, it->second[1]); mem.write<float>(patch_buf_ + 8, it->second[2]); br.call_method(rt, "set_localScale", {patch_buf_}); bg_orig.erase(it);
            }
        }
    }
    {   // The two panels before a race are as wide as the window and together taller than a wide one: drawn at half size, in an area twice as large so that they still reach the edges.
        static std::map<uint64_t, std::array<float, 2>> size_orig; constexpr float kSmaller = 0.5f;   // their area -> its own sizeDelta
        uint64_t ck = br.klass("UnityEngine", "Canvas"), carr = search && ck ? br.invoke(find, 0, {br.type_object(ck), 0}) : 0; const int cn = carr ? mem.read<int32_t>(carr + 0x18) : 0;
        for (int j = 0; j < cn && j < 200; j++) {
            uint64_t c = mem.read<uint64_t>(carr + 0x20 + 8 * j); if (!c || str(br.call_method(c, "get_name")) != "Canvas_Race") continue;
            uint64_t root = br.call_method(c, "get_transform"); float rect[4]; if (!root || !get(root, "get_rect", rect, 4) || rect[3] < 1) continue;
            const bool wide = rect[2] / rect[3] > 1.2f;
            static uint64_t name = 0; if (!name) name = machine_->alloc_cstr("pnl_content");
            uint64_t t = br.call_method(root, "Find", {br.call_raw("il2cpp_string_new", {name})}); float size[2]; if (!t || !get(t, "get_sizeDelta", size, 2)) continue;
            const float extra[2] = {rect[2] * (1 / kSmaller - 1), rect[3] * (1 / kSmaller - 1)}; auto it = size_orig.find(t);
            const bool ours = it != size_orig.end() && std::fabs(size[0] - it->second[0] - extra[0]) < 1 && std::fabs(size[1] - it->second[1] - extra[1]) < 1;
            auto set = [&](float width, float height, float scale) { put(t, "set_sizeDelta", width, height); for (int k = 0; k < 3; k++) mem.write<float>(patch_buf_ + 4 * k, k < 2 ? scale : 1.0f); br.call_method(t, "set_localScale", {patch_buf_}); };
            if (wide && !ours) { if (it == size_orig.end()) size_orig[t] = {size[0], size[1]}; const auto& o = size_orig[t]; set(o[0] + extra[0], o[1] + extra[1], kSmaller); }
            else if (!wide && it != size_orig.end()) { set(it->second[0], it->second[1], 1.0f); size_orig.erase(it); }
        }
    }
    {   // Effects fixed to the run camera (the white and black fades, the skip-ahead burst) are sized for a narrower view: in a wide window they stop short of the sides. Stretched sideways to cover.
        struct Fx { const char* name; float covers; const char* counter; bool both; };   // covers = the widest aspect the original just fills; counter = child that must not stretch
        static const Fx fxs[] = {{"DipToWhiteController", 1.50f, nullptr, true}, {"DipToWhiteFinishLineController", 1.50f, nullptr, true}, {"DipToWhiteHeadStartEnd", 1.50f, nullptr, true}, {"DipToWhiteControllerHeadStart", 1.50f, nullptr, true},
                                 {"DipToBlackController", 1.50f, nullptr, true}, {"DipToBlackController2", 1.50f, nullptr, true}, {"HeadStartEffect", 1.59f, "Outter", false}};
        static std::map<std::string, uint64_t> cbuf; auto cstr = [&](const char* t) { auto& b = cbuf[t]; if (!b) b = machine_->alloc_cstr(t); return b; };
        static std::map<uint64_t, std::array<float, 3>> fx_orig;   // transform -> its own scale before we touched it
        uint64_t cams = br.call_static("UnityEngine", "Camera", "get_allCameras"); const int cn = cams ? int(mem.read<uint64_t>(cams + 0x18)) : 0;
        for (int ci = 0; ci < cn && ci < 16; ci++) {
            uint64_t cam = mem.read<uint64_t>(cams + 0x20 + 8 * ci); if (!cam) continue;
            if (str(br.call_method(cam, "get_name")) != "RunnerCamera") continue;
            uint64_t ab = br.call_method(cam, "get_aspect"), ap = ab ? br.unbox(ab) : 0; if (!ap) continue; const float aspect = mem.read<float>(ap);
            uint64_t ctr = br.call_method(cam, "get_transform"); if (!ctr) continue;
            for (const Fx& fx : fxs) {
                uint64_t nm = cstr(fx.name), t = br.call_method(ctr, "Find", {br.call_raw("il2cpp_string_new", {nm})}); if (!t) continue;
                float sc[3]; if (!get(t, "get_localScale", sc, 3)) continue;
                auto it = fx_orig.find(t); float f = aspect > fx.covers ? aspect / fx.covers * 1.04f : 1.0f;
                auto setx = [&](uint64_t tr, const float* base, float k) { mem.write<float>(patch_buf_, base[0] * k); mem.write<float>(patch_buf_ + 4, base[1] * (fx.both ? k : 1.f)); mem.write<float>(patch_buf_ + 8, base[2]); br.call_method(tr, "set_localScale", {patch_buf_}); };
                auto child = [&]() -> uint64_t { if (!fx.counter) return 0; uint64_t cn2 = cstr(fx.counter); return br.call_method(t, "Find", {br.call_raw("il2cpp_string_new", {cn2})}); };
                const bool ours = it != fx_orig.end() && std::fabs(sc[0] - it->second[0] * f) < 0.001f * it->second[0] && f != 1.0f;
                if (f != 1.0f && !ours) {
                    if (it == fx_orig.end()) fx_orig[t] = {sc[0], sc[1], sc[2]};
                    const auto& o = fx_orig[t]; setx(t, o.data(), f);
                    if (uint64_t ch = child()) { float cs[3]; if (get(ch, "get_localScale", cs, 3) && fx_orig.find(ch) == fx_orig.end()) fx_orig[ch] = {cs[0], cs[1], cs[2]}; if (fx_orig.count(ch)) setx(ch, fx_orig[ch].data(), 1.0f / f); }
                    std::fprintf(stderr, "[patch] %s: stretched x%.2f for a %.2f window\n", fx.name, f, aspect);
                } else if (f == 1.0f && it != fx_orig.end()) {
                    setx(t, it->second.data(), 1.0f); if (uint64_t ch = child()) if (fx_orig.count(ch)) setx(ch, fx_orig[ch].data(), 1.0f);
                    fx_orig.erase(it);
                }
            }
        }
    }
    uint64_t arr = search ? br.invoke(find, 0, {br.type_object(group), 0}) : 0; int n = arr ? mem.read<int32_t>(arr + 0x18) : 0;
    for (int j = 0; j < n && j < 80; j++) {
        uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j); uint64_t go = c ? br.call_method(c, "get_gameObject") : 0;
        if (!go) continue;
        const std::string gname = str(br.call_method(go, "get_name")); if (gname != "pnl_bottom_content" && gname != "pnl_bottom") continue;   // the home screen's row of three buttons (shop, Go, build), and the end-of-round screen's
        uint64_t rt = br.call_method(c, "get_transform"), top = rt; if (!rt) return;
        int kind = 0;
        if (gname == "pnl_bottom") {   // many screens have a pnl_bottom: only the end-of-round one (its root is called GameOver) is a row of those buttons
            uint64_t root = rt; for (int k = 0; k < 20; k++) { uint64_t up = br.call_method(root, "get_parent"); if (!up) break; root = up; }
            uint64_t rgo = br.call_method(root, "get_gameObject"); if (!rgo || str(br.call_method(rgo, "get_name")).rfind("GameOver", 0) != 0) continue; kind = 1; }
        float* orig = bottom_orig_[kind];
        for (int k = 0; k < 12; k++) { uint64_t up = br.call_method(top, "get_parent"); if (!up || br.class_name(up) != "RectTransform") break; top = up; }   // up to the canvas itself
        float canvas[4]; if (!get(top, "get_rect", canvas, 4)) { std::fprintf(stderr, "[patch] no rect on %s\n", br.class_name(top).c_str()); return; }
        const float cw = canvas[2], ch = canvas[3]; if (cw < 1 || ch < 1) return;
        float amin[2], amax[2], size[2], pos[2];
        if (!get(rt, "get_anchorMin", amin, 2) || !get(rt, "get_anchorMax", amax, 2) || !get(rt, "get_sizeDelta", size, 2) || !get(rt, "get_anchoredPosition", pos, 2)) { std::fprintf(stderr, "[patch] cannot read the row's layout (%s)\n", br.class_name(rt).c_str()); return; }
        const bool patched = amin[0] > 0.4f;
        if (!patched) { orig[0] = amin[0]; orig[1] = amin[1]; orig[2] = amax[0]; orig[3] = amax[1]; orig[4] = size[0]; orig[5] = size[1]; orig[6] = pos[0]; orig[7] = pos[1]; }
        const bool wide = cw / ch > 0.85f;
        const float target = std::min(cw, ch * 0.75f);   // as wide as the row is on a tablet
        if (wide && (!patched || std::fabs(size[0] - target) > 1.0f)) {
            put(rt, "set_anchorMin", 0.5f, orig[1]); put(rt, "set_anchorMax", 0.5f, orig[3]);
            put(rt, "set_sizeDelta", target, orig[5]); put(rt, "set_anchoredPosition", 0.0f, orig[7]); bottom_patched_ = true;
            std::fprintf(stderr, "[patch] %s buttons: canvas %.0fx%.0f, row narrowed to %.0f\n", kind ? "end-of-round" : "bottom", cw, ch, target);
        } else if (!wide && patched) {
            put(rt, "set_anchorMin", orig[0], orig[1]); put(rt, "set_anchorMax", orig[2], orig[3]);
            put(rt, "set_sizeDelta", orig[4], orig[5]); put(rt, "set_anchoredPosition", orig[6], orig[7]); bottom_patched_ = false;
            std::fprintf(stderr, "[patch] bottom buttons: window is no longer wide, layout put back\n");
        }
        continue;
    }
}
static void ui_tree_dump(Machine& machine, uint64_t patch_buf) {   // temporary: backgrounds and aspect fitters that are showing, with their paths and rectangles
    Il2cppBridge br(machine); auto& mem = machine.mem(); (void)patch_buf;
    uint64_t obj = br.klass("UnityEngine", "Object"); uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find) return;
    auto str = [&](uint64_t o) { std::string r; if (!o) return std::string("-"); int n = mem.read<int32_t>(o + 0x10); for (int k = 0; k < n && k < 60; k++) { uint16_t c = mem.read<uint16_t>(o + 0x14 + 2 * k); r += c < 128 ? char(c) : '?'; } return r; };
    auto fl = [&](uint64_t o, const char* n, float* out, int count) { uint64_t b = br.call_method(o, n); uint64_t p = b ? br.unbox(b) : 0; if (!p) return false; for (int i = 0; i < count; i++) out[i] = mem.read<float>(p + 4 * i); return true; };
    auto geti = [&](uint64_t o, const char* n) { uint64_t b = br.call_method(o, n); uint64_t p = b ? br.unbox(b) : 0; return p ? mem.read<int32_t>(p) : -1; };
    auto ratio = [&](uint64_t o) { uint64_t b = br.call_method(o, "get_aspectRatio"); uint64_t p = b ? br.unbox(b) : 0; return p ? mem.read<float>(p) : -1.0f; };
    auto rect_line = [&](uint64_t rt) { float r[4] = {0}, a0[2] = {0}, a1[2] = {0}, sd[2] = {0}, ap[2] = {0}, sc[3] = {1, 1, 1}; fl(rt, "get_rect", r, 4); fl(rt, "get_anchorMin", a0, 2); fl(rt, "get_anchorMax", a1, 2); fl(rt, "get_sizeDelta", sd, 2); fl(rt, "get_anchoredPosition", ap, 2); fl(rt, "get_localScale", sc, 3);
        char b[300]; std::snprintf(b, sizeof b, "rect %.0fx%.0f anchors (%.2f,%.2f)-(%.2f,%.2f) sizeDelta %.0f,%.0f pos %.0f,%.0f scale %.2f,%.2f", r[2], r[3], a0[0], a0[1], a1[0], a1[1], sd[0], sd[1], ap[0], ap[1], sc[0], sc[1]); return std::string(b); };
    for (const char* cls : {"Image", "RawImage", "AspectRatioFitter"}) {
        uint64_t k = br.klass(std::string(cls) == "AspectRatioFitter" ? "UnityEngine.UI" : "UnityEngine.UI", cls); if (!k) continue;
        uint64_t arr = br.invoke(find, 0, {br.type_object(k), 0}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0;
        for (int j = 0; j < n && j < 400; j++) {
            uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j); uint64_t go = c ? br.call_method(c, "get_gameObject") : 0; if (!go) continue;
            std::string nm = str(br.call_method(go, "get_name")); std::string low = nm; for (auto& ch : low) ch = char(std::tolower((unsigned char)ch));
            bool isfit = std::string(cls) == "AspectRatioFitter"; if (!isfit && low.find("back") == std::string::npos && low.find("bg") == std::string::npos) continue;
            uint64_t b = br.call_method(go, "get_activeInHierarchy"); uint64_t pb = b ? br.unbox(b) : 0; if (!pb || !mem.read<uint8_t>(pb)) continue;
            uint64_t rt = br.call_method(c, "get_transform"); std::string path = nm; std::string chain;
            for (uint64_t up = rt; up;) { uint64_t par = br.call_method(up, "get_parent"); if (!par) break; uint64_t pgo = br.call_method(par, "get_gameObject"); path = str(br.call_method(pgo, "get_name")) + "/" + path; if (br.class_name(par) == "RectTransform") { float r[4] = {0}; fl(par, "get_rect", r, 4); char t[64]; std::snprintf(t, sizeof t, " [%s %.0fx%.0f]", str(br.call_method(pgo, "get_name")).c_str(), r[2], r[3]); chain += t; } up = par; }
            std::fprintf(stderr, "[tree] %s %s: %s\n[tree]    %s%s\n", cls, path.c_str(), rect_line(rt).c_str(), isfit ? (std::string("mode ") + std::to_string(geti(c, "get_aspectMode")) + " ratio " + std::to_string(ratio(c)) + "  ").c_str() : "", chain.c_str());
        }
    }
}
void Session::safer_area_kick() {
    Il2cppBridge br(*machine_);
    br.call_static("Outfit7.Package.SaferArea", "SaferAreaSystem", "ForceCallbacksImmediately");
}
// Guest threads only run while the main thread waits. A frame that finishes without waiting at all (the engine polling for its loader) would starve them, so a very short
// frame is followed by a real 1 ms wait in the guest, which lets the loader threads run.
void Session::yield_to_background() { machine_->call(machine_->stub_for("usleep"), {1000}); }
void Session::ui_probe() {   // debug aid (F11): what the character upgrade buttons are showing, as the game sees it
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    uint64_t obj = br.klass("UnityEngine", "Object"), ctl = br.klass("Outfit7.TalkingTomGoldRun.Controller.UI", "PowerUpgradeOpenUiController");
    uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find || !ctl) { std::fprintf(stderr, "[ui] upgrade button class not found\n"); return; }
    auto str = [&](uint64_t o) { std::string r; if (!o) return std::string("-"); int n = mem.read<int32_t>(o + 0x10); for (int k = 0; k < n && k < 60; k++) { uint16_t c = mem.read<uint16_t>(o + 0x14 + 2 * k); r += c < 128 ? char(c) : '?'; } return r; };
    auto nm = [&](uint64_t o) { return o ? str(br.call_method(o, "get_name")) : std::string("-"); };
    auto flt = [&](uint64_t o, const char* n, int i) { uint64_t b = br.call_method(o, n); uint64_t p = b ? br.unbox(b) : 0; return p ? mem.read<float>(p + 4 * i) : -1.0f; };
    auto flag = [&](uint64_t o, const char* n) { uint64_t b = br.call_method(o, n); uint64_t p = b ? br.unbox(b) : 0; return p ? int(mem.read<uint8_t>(p)) : -1; };
    auto image = [&](const char* label, uint64_t img) {
        if (!img) { std::fprintf(stderr, "[ui]   %s: none\n", label); return; }
        uint64_t sp = br.call_method(img, "get_sprite"), mat = br.call_method(img, "get_material"), tex = sp ? br.call_method(sp, "get_texture") : 0, sh = mat ? br.call_method(mat, "get_shader") : 0;
        std::fprintf(stderr, "[ui]   %s %s: enabled %d sprite %s texture %s material %s shader %s colour %.2f %.2f %.2f %.2f\n", label, nm(img).c_str(), flag(img, "get_enabled"), nm(sp).c_str(), nm(tex).c_str(), nm(mat).c_str(), nm(sh).c_str(),
            flt(img, "get_color", 0), flt(img, "get_color", 1), flt(img, "get_color", 2), flt(img, "get_color", 3)); };
    uint64_t arr = br.invoke(find, 0, {br.type_object(ctl), 0}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0; std::fprintf(stderr, "[ui] %d upgrade buttons\n", n);
    for (int j = 0; j < n && j < 12; j++) { uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j);
        std::fprintf(stderr, "[ui] button %d (%s) active %d\n", j, nm(c).c_str(), flag(c, "get_isActiveAndEnabled"));
        image("image 0x80", mem.read<uint64_t>(c + 0x80)); image("image 0x88", mem.read<uint64_t>(c + 0x88));
        for (int off : {0xb8, 0xc0, 0xc8, 0xd0}) std::fprintf(stderr, "[ui]   sprite field 0x%x: %s\n", off, nm(mem.read<uint64_t>(c + off)).c_str()); }
}
void Session::input_probe() {
    // Lists the game's own movement and input entry points so keys can be wired to them directly (no touches, no swipes). Names stay in the log, not in the repo.
    Il2cppBridge br(*machine_); auto& mem = machine_->mem(); int shown = 0;
    auto enum_values = [&](uint64_t k) {
        std::string out; uint64_t it = machine_->alloc(8); mem.write<uint64_t>(it, 0);
        for (;;) { uint64_t f = br.call_raw("il2cpp_class_get_fields", {k, it}); if (!f) break;
            if (!(br.call_raw("il2cpp_field_get_flags", {f}) & 0x10)) continue;   // static fields only: the enum members
            uint64_t v = machine_->alloc(8); mem.write<uint64_t>(v, 0); br.call_raw("il2cpp_field_static_get_value", {f, v});
            out += machine_->cstr(br.call_raw("il2cpp_field_get_name", {f})) + "=" + std::to_string(int32_t(mem.read<uint32_t>(v))) + " "; }
        return out; };
    for (const char* needle : {"TryMoveCharacter", "Swipe", "OnInput", "HandleInput", "OnTouch"}) {
        for (auto& m : br.find(needle)) {
            if (++shown > 60) { std::fprintf(stderr, "[input] (more not shown)\n"); return; }
            std::fprintf(stderr, "[input] %s.%s.%s(%d params)%s\n", m.ns.c_str(), m.cls.c_str(), m.name.c_str(), m.params, m.is_static ? " static" : "");
            for (int i = 0; i < m.params; i++) { uint64_t pk = br.param_class(m.method, i); if (!pk) continue;
                std::fprintf(stderr, "[input]     param %d: %s %s\n", i, br.name_of(pk).c_str(), (br.call_raw("il2cpp_class_is_enum", {pk}) & 0xff) ? enum_values(pk).c_str() : ""); }
        }
    }
}
static bool bool_of_node_available(Il2cppBridge& br, Machine& m, uint64_t node) { uint64_t b = br.call_method(node, "get_IsAvailable"), p = b ? br.unbox(b) : 0; return p && m.mem().read<uint8_t>(p); }
bool Session::nav_command(int command) {
    // The game already has keyboard/gamepad menu navigation (a focus cursor driven by navigation commands). A key press is handed to it as the same command a gamepad would give,
    // after telling the game that a controller is now the active input, which is what makes it show its cursor. No touches are made.
    static const char* names[] = {"none", "up", "down", "left", "right", "submit", "back", "right trigger", "buy head start", "hit robber", "left trigger"};
    if (command < 1 || command > 10) return false;
    Il2cppBridge br(*machine_);
    uint64_t main_obj = br.call_static("Outfit7.TalkingTomGoldRun", "Main", "get_Instance"); if (!main_obj) return false;
    uint64_t router = br.field_object(main_obj, "ControllerInputRouter"), activity = br.field_object(main_obj, "InputDeviceActivityController");
    static int logged = 0; const bool say = logged < 120; if (say) logged++;
    if (!router) { if (say) std::fprintf(stderr, "[input] menu %s -> the game has no controller router\n", names[command]); return false; }
    if (activity) br.call_method(activity, "NotifyControllerActivity");
    { uint64_t off = tmp_slot(*machine_, 1); machine_->mem().write<uint64_t>(off, 1); br.call_static("Outfit7.Input", "ControllerNavigationCursorHelper", "set_DisabledCursor", {off}); }   // no cursor: the focused item is highlighted instead
    uint64_t v = tmp_slot(*machine_, 2); machine_->mem().write<uint64_t>(v, uint64_t(command));
    // Tab and trigger keys must not move the focus: remember it, and put it back if the game moved it.
    const bool keep_focus = command == 7 || command == 8 || command == 9 || command == 10;
    auto active_graph = [&]() { uint64_t g = br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveModal"); return g ? g : br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveState"); };
    uint64_t g0 = keep_focus ? active_graph() : 0, n0 = g0 ? br.call_method(g0, "get_FocusedNode") : 0;
    bool found = false; br.call_method(router, "HandleCommand", {v}, &found);
    if (keep_focus && g0 && n0) { uint64_t g1 = active_graph(); if (g1 == g0 && br.call_method(g1, "get_FocusedNode") != n0 && bool_of_node_available(br, *machine_, n0)) { br.call_method(g1, "Focus", {n0}); static int said2 = 0; if (said2 < 10) { said2++; std::fprintf(stderr, "[input] focus put back after %s\n", names[command]); } } }
    if (say) std::fprintf(stderr, "[input] menu %s -> %s\n", names[command], found ? "sent to the game's router" : "HandleCommand not found");
    // The outline belongs to direction-key navigation only: tab and trigger keys (Q/E), head start, robber and B hide it until the next direction key.
    if (found) { if (command >= 1 && command <= 4) highlight_focused(); else if (command == 5 || command == 6) { if (hl_node_) highlight_focused(); } else clear_highlight(); }
    return found;
}
// The focused item is shown by an outline the renderer draws around it; nothing in the game's own objects is changed.
// What is drawn for the item: the image of its button when it has one, else the focus node's own rectangle (tabs, missions, close buttons, 3D items).
static uint64_t pick_transform(Il2cppBridge& br, uint64_t node, std::string* what, uint64_t* graphic) {
    *graphic = 0;
    uint64_t target = br.field_object(node, "ActionTarget");
    uint64_t btn = target ? br.field_object(target, "ButtonPlus") : 0; if (!btn && target) btn = br.field_object(target, "Button");
    if (btn) {
        bool found = false; uint64_t tg = br.call_method(btn, "get_targetGraphic", {}, &found); if (!found) tg = br.call_method(btn, "get_TargetGraphic", {}, &found);
        uint64_t tr = tg ? br.call_method(tg, "get_transform") : 0; if (tr) { *graphic = tg; if (what) *what = "target graphic " + br.class_name(tg); return tr; }
        if (what) *what = "the button itself"; return br.call_method(btn, "get_transform");
    }
    uint64_t rect = br.field_object(node, "Rect"); if (rect) { if (what) *what = "node rect"; return rect; }
    if (what) *what = "node"; return br.call_method(node, "get_transform");
}
static std::string obj_name(Il2cppBridge& br, Machine& m, uint64_t o) {
    uint64_t sref = o ? br.call_method(o, "get_name") : 0; if (!sref) return "-";
    auto& mem = m.mem(); int n = mem.read<int32_t>(sref + 0x10); std::string r; for (int k = 0; k < n && k < 40; k++) r += char(mem.read<uint16_t>(sref + 0x14 + 2 * k) & 0x7f); return r;
}
static int instance_id(Il2cppBridge& br, Machine& m, uint64_t obj) { uint64_t b = br.call_method(obj, "GetInstanceID"), p = b ? br.unbox(b) : 0; return p ? m.mem().read<int32_t>(p) : 0; }
// Where the item is on screen: its rectangle's corners as 0..1 from the top left.
// Items on a screen-space canvas are placed against that canvas's own rectangle (no camera needed); 3D items are projected through whichever of the game's cameras sees them.
static bool project_rect(Il2cppBridge& br, Machine& m, uint64_t tr, uint64_t, float out[4], const char** why) {
    auto& mem = m.mem(); *why = "";
    auto vec3 = [&](uint64_t o, float* v) { uint64_t p = o ? br.unbox(o) : 0; if (!p) return false; for (int i = 0; i < 3; i++) v[i] = mem.read<float>(p + 4 * i); return true; };
    auto num = [&](uint64_t o, int32_t* v) { uint64_t p = o ? br.unbox(o) : 0; if (!p) return false; *v = mem.read<int32_t>(p); return true; };
    struct Frame { float pos[3], rt[3], up[3], ls[3], rect[4]; };
    auto frame = [&](uint64_t t, Frame& f) { if (!vec3(br.call_method(t, "get_position"), f.pos) || !vec3(br.call_method(t, "get_right"), f.rt) || !vec3(br.call_method(t, "get_up"), f.up) || !vec3(br.call_method(t, "get_lossyScale"), f.ls)) return false;
        uint64_t rc = br.call_method(t, "get_rect"), rp = rc ? br.unbox(rc) : 0; if (!rp) return false; for (int i = 0; i < 4; i++) f.rect[i] = mem.read<float>(rp + 4 * i); return true; };
    Frame it; if (!frame(tr, it)) { *why = "no position or rect"; return false; }
    float w3[4][3]; for (int c = 0; c < 4; c++) { const float lx = it.rect[0] + (c & 1 ? it.rect[2] : 0), ly = it.rect[1] + (c & 2 ? it.rect[3] : 0); for (int i = 0; i < 3; i++) w3[c][i] = it.pos[i] + it.rt[i] * lx * it.ls[0] + it.up[i] * ly * it.ls[1]; }
    // 1) the canvas this item sits on
    static uint64_t canvas_type = 0; if (!canvas_type) { uint64_t k = br.klass("UnityEngine", "Canvas"); canvas_type = k ? br.type_object(k) : 0; }
    uint64_t root = 0;
    if (canvas_type) { uint64_t a = tr; for (int d = 0; d < 16 && a && !root; d++) { uint64_t cv = br.call_method(a, "GetComponent", {canvas_type}); if (cv) root = br.call_method(cv, "get_rootCanvas"); if (!root) root = cv; a = br.call_method(a, "get_parent"); } }
    int32_t mode = -1; if (root) num(br.call_method(root, "get_renderMode"), &mode);
    float nx[4], ny[4];
    if (root && (mode == 0 || mode == 1)) {
        uint64_t rt = br.call_method(root, "get_transform"); Frame cf; if (!rt || !frame(rt, cf) || cf.rect[2] < 1 || cf.rect[3] < 1 || cf.ls[0] == 0 || cf.ls[1] == 0) { *why = "canvas rectangle unavailable"; return false; }
        for (int c = 0; c < 4; c++) { float d[3]; for (int i = 0; i < 3; i++) d[i] = w3[c][i] - cf.pos[i];
            const float lx = (d[0] * cf.rt[0] + d[1] * cf.rt[1] + d[2] * cf.rt[2]) / cf.ls[0], ly = (d[0] * cf.up[0] + d[1] * cf.up[1] + d[2] * cf.up[2]) / cf.ls[1];
            nx[c] = (lx - cf.rect[0]) / cf.rect[2]; ny[c] = 1.f - (ly - cf.rect[1]) / cf.rect[3]; }
        *why = mode == 0 ? "overlay canvas" : "camera canvas";
    } else {
        // 2) a 3D item: try the game's cameras, take the first that sees all four corners in front of it
        uint64_t arr = br.call_static("UnityEngine", "Camera", "get_allCameras"); if (!arr) { *why = "no camera list"; return false; }
        const uint64_t n = mem.read<uint64_t>(arr + 0x18); bool done = false; static int said = 0;
        for (uint64_t ci = 0; ci < n && ci < 16 && !done; ci++) {
            uint64_t cam = mem.read<uint64_t>(arr + 0x20 + 8 * ci); if (!cam) continue;
            bool f1 = false; uint64_t ob = br.call_method(cam, "get_orthographic", {}, &f1); if (f1 && ob && mem.read<uint8_t>(br.unbox(ob))) continue;
            uint64_t pr = br.call_method(cam, "get_pixelRect"), pp = pr ? br.unbox(pr) : 0; if (!pp) continue;
            const float pw = mem.read<float>(pp) + mem.read<float>(pp + 8), ph = mem.read<float>(pp + 4) + mem.read<float>(pp + 12); if (pw < 1 || ph < 1) continue;
            float tx[4], ty[4]; bool ok = true;
            for (int c = 0; c < 4 && ok; c++) { uint64_t v = tmp_slot(m, 4 + c); for (int i = 0; i < 3; i++) mem.write<float>(v + 4 * i, w3[c][i]); float sp[3];
                if (!vec3(br.call_method(cam, "WorldToScreenPoint", {v}), sp) || sp[2] <= 0) ok = false; else { tx[c] = sp[0] / pw; ty[c] = 1.f - sp[1] / ph; } }
            if (!ok) continue;
            const float cx = (tx[0] + tx[3]) / 2, cy = (ty[0] + ty[3]) / 2; if (cx < -0.1f || cx > 1.1f || cy < -0.1f || cy > 1.1f) continue;
            for (int c = 0; c < 4; c++) { nx[c] = tx[c]; ny[c] = ty[c]; } done = true; if (said < 6) { said++; std::fprintf(stderr, "[input] outline: camera %llu of %llu sees it\n", (unsigned long long)ci, (unsigned long long)n); }
        }
        if (!done) { *why = n ? "no camera sees it" : "no cameras"; return false; }
        *why = "3D item";
    }
    float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f; for (int c = 0; c < 4; c++) { minx = std::min(minx, nx[c]); maxx = std::max(maxx, nx[c]); miny = std::min(miny, ny[c]); maxy = std::max(maxy, ny[c]); }
    out[0] = minx; out[1] = miny; out[2] = maxx; out[3] = maxy; return true;
}
void Session::outline_off() { gru::set_outline(0, 0, 0, 0, false); }
// Place the outline over the item; it is looked up fresh each time (no handles kept: the game's GC-handle calls return nothing here).
bool Session::outline_update(uint64_t tr, uint64_t g) {
    Il2cppBridge br(*machine_); float r[4]; const char* why = "";
    static int said = 0; const bool say = said < 120;
    if (!tr || !project_rect(br, *machine_, tr, g, r, &why)) {
        gru::set_outline(0, 0, 0, 0, false);
        static std::string lastwhy; std::string w = tr ? why : "no item"; if (say && w != lastwhy) { said++; std::fprintf(stderr, "[input] outline: cannot place it (%s)\n", w.c_str()); } lastwhy = w; return false; }
    static float last[4] = {-9, -9, -9, -9}; bool moved = false; for (int i = 0; i < 4; i++) if (std::fabs(last[i] - r[i]) > 0.01f) moved = true; for (int i = 0; i < 4; i++) last[i] = r[i];
    if (say && moved) { said++; std::fprintf(stderr, "[input] outline: %s, x %.3f..%.3f y %.3f..%.3f of the screen\n", why, r[0], r[2], r[1], r[3]); }
    gru::set_outline(r[0], r[1], r[2], r[3], true); return true;
}
void Session::clear_highlight() { outline_off(); hl_node_ = 0; }
void Session::highlight_tick() {
    if (!hl_node_) return;
    static unsigned n = 0; if (++n % 2 == 0) highlight_focused();   // follows the item (and focus the game moves by itself)
}
void Session::highlight_focused() {
    Il2cppBridge br(*machine_);
    uint64_t graph = br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveModal"); if (!graph) graph = br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveState");
    uint64_t node = graph ? br.call_method(graph, "get_FocusedNode") : 0;
    static int logged = 0; const bool say = logged < 120;
    if (!node) { if (hl_node_) { outline_off(); hl_node_ = 0; if (say) { logged++; std::fprintf(stderr, "[input] highlight: nothing is focused\n"); } } return; }
    const int nid = instance_id(br, *machine_, node); const bool changed = nid != hl_node_; hl_node_ = nid ? nid : 1;
    std::string what; uint64_t g = 0, tr = pick_transform(br, node, &what, &g);
    if (changed && say) { logged++; uint64_t par = tr ? br.call_method(tr, "get_parent") : 0; std::fprintf(stderr, "[input] highlight: outlining %s '%s' (parent '%s')\n", what.c_str(), tr ? obj_name(br, *machine_, tr).c_str() : "-", par ? obj_name(br, *machine_, par).c_str() : "-"); }
    outline_update(tr, g);
}
bool Session::in_run() {
    Il2cppBridge br(*machine_);
    uint64_t mgr = br.call_static("Outfit7.TalkingTomGoldRun.GameState", "TtgrGameStateManager", "get_Instance");
    return mgr && br.class_name(br.call_method(mgr, "get_CurrentState")) == "RunnerState";
}
bool Session::run_paused() {
    Il2cppBridge br(*machine_);
    uint64_t gc = br.call_static("Outfit7.TalkingTomGoldRun.Runner", "GameController", "get_Instance");
    uint64_t pb = gc ? br.unbox(br.call_method(gc, "get_Paused")) : 0;
    return pb && machine_->mem().read<uint8_t>(pb) != 0;
}
// The first active (on screen) instance of a game screen class, found the way the probes do.
static uint64_t find_active(Il2cppBridge& br, Machine& m, const char* ns, const char* cls) {
    auto& mem = m.mem(); uint64_t obj = br.klass("UnityEngine", "Object"), k = br.klass(ns, cls);
    uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find || !k) return 0;
    uint64_t arr = br.invoke(find, 0, {br.type_object(k), 0}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0;
    for (int j = 0; j < n && j < 8; j++) { uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j); uint64_t b = c ? br.call_method(c, "get_isActiveAndEnabled") : 0, p = b ? br.unbox(b) : 0; if (p && mem.read<uint8_t>(p)) return c; }
    return 0;
}
// Is there one of the game's own buttons under this point (0..1 from the top left)? Used so that in a run a click only reaches the game when it hits a real button (pause, skip ahead).
bool Session::ui_button_at(float nx, float ny) {
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    uint64_t obj = br.klass("UnityEngine", "Object"); uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find) return false;
    for (const char* ns_cls : {"Outfit7.UI|AbstractActionButton", "UnityEngine.UI|Selectable"}) {
        std::string a = ns_cls; auto bar = a.find('|'); uint64_t k = br.klass(a.substr(0, bar).c_str(), a.substr(bar + 1).c_str()); if (!k) continue;
        uint64_t arr = br.invoke(find, 0, {br.type_object(k), 0}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0;
        for (int j = 0; j < n && j < 200; j++) { uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j); if (!c) continue;
            uint64_t b = br.call_method(c, "get_isActiveAndEnabled"), p = b ? br.unbox(b) : 0; if (!p || !mem.read<uint8_t>(p)) continue;
            uint64_t tr = br.call_method(c, "get_transform"); float r[4]; const char* why = ""; if (!tr || !project_rect(br, *machine_, tr, 0, r, &why)) continue;
            if (nx >= r[0] && nx <= r[2] && ny >= r[1] && ny <= r[3]) return true; }
    }
    return false;
}
static int bool_of(Il2cppBridge& br, Machine& m, uint64_t boxed) { uint64_t p = boxed ? br.unbox(boxed) : 0; return p ? int(m.mem().read<uint8_t>(p)) : -1; }
// Where the clickable things are right now (the game's own navigation nodes: buttons, close buttons, tabs, vaults, the garage's 3D items, plus its other buttons such as pause,
// skip ahead and the dynamite), as 0..1 rectangles. This is the only part that calls into the game, so it runs a few times a second at most; hover tests then use the list.
void Session::refresh_hover() {
    Il2cppBridge br(*machine_); auto& mem = machine_->mem(); hover_rects_.clear();
    uint64_t obj = br.klass("UnityEngine", "Object"); uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find) return;
    struct Src { const char* ns; const char* cls; bool node; float max_area; int cap; };
    static const Src srcs[] = {{"Outfit7.Input", "ControllerNavigationNode", true, 0.5f, 120}, {"Outfit7.UI", "AbstractActionButton", false, 0.2f, 60}, {"UnityEngine.UI", "Selectable", false, 0.2f, 60}};
    for (const Src& sc : srcs) {
        uint64_t k = br.klass(sc.ns, sc.cls); if (!k) continue;
        uint64_t arr = br.invoke(find, 0, {br.type_object(k), 0}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0;
        for (int j = 0; j < n && j < sc.cap; j++) { uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j); if (!c) continue;
            uint64_t b = br.call_method(c, "get_isActiveAndEnabled"), p = b ? br.unbox(b) : 0; if (!p || !mem.read<uint8_t>(p)) continue;
            uint64_t tr = sc.node ? br.field_object(c, "Rect") : 0; if (!tr) tr = br.call_method(c, "get_transform");
            float r[4]; const char* why = ""; if (!tr || !project_rect(br, *machine_, tr, 0, r, &why)) continue;
            if ((r[2] - r[0]) * (r[3] - r[1]) > sc.max_area) continue;   // as big as the screen: not something to point at
            hover_rects_.push_back({r[0], r[1], r[2], r[3]}); }
    }
}
bool Session::hover_at(float nx, float ny) const {
    for (auto& r : hover_rects_) if (nx >= r[0] && nx <= r[2] && ny >= r[1] && ny <= r[3]) return true;
    return false;
}
// The scroll view under the pointer: its sensitivity says how far one wheel notch moves it (the shop's is much stronger than the garage's).
float Session::scroll_sensitivity_at(float nx, float ny) {
    Il2cppBridge br(*machine_); auto& mem = machine_->mem(); static int said = 0;
    uint64_t obj = br.klass("UnityEngine", "Object"), k = br.klass("UnityEngine.UI", "ScrollRect"); uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find || !k) return 1.f;
    uint64_t arr = br.invoke(find, 0, {br.type_object(k), 0}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0; float best = 1.f, best_area = 2.f;
    for (int j = 0; j < n && j < 40; j++) { uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j); if (!c) continue;
        uint64_t b = br.call_method(c, "get_isActiveAndEnabled"), p = b ? br.unbox(b) : 0; if (!p || !mem.read<uint8_t>(p)) continue;
        uint64_t tr = br.field_object(c, "m_Viewport"); if (!tr) tr = br.call_method(c, "get_transform");
        float r[4]; const char* why = ""; if (!tr || !project_rect(br, *machine_, tr, 0, r, &why)) continue;
        if (nx < r[0] || nx > r[2] || ny < r[1] || ny > r[3]) continue;
        uint64_t sb = br.call_method(c, "get_scrollSensitivity"), sp = sb ? br.unbox(sb) : 0; const float sens = sp ? mem.read<float>(sp) : 1.f;
        const float area = (r[2] - r[0]) * (r[3] - r[1]);
        if (said < 12) { said++; std::fprintf(stderr, "[input] scroll view under the pointer: sensitivity %.2f, %.2f x %.2f of the screen\n", sens, r[2] - r[0], r[3] - r[1]); }
        if (area < best_area && sens > 0.001f && sens < 1000.f) { best_area = area; best = sens; } }
    return best;
}
// The "exit the game?" dialog: its Yes button does not quit through a mouse click here, so a click that lands on it is pressed the way a controller would, then the window closes.
bool Session::exit_dialog_click(float nx, float ny) {
    Il2cppBridge br(*machine_); auto& mem = machine_->mem(); static int said = 0;
    // find the dialog even if the engine does not report it as active: after Esc this looks at every instance, on screen or not
    uint64_t obj = br.klass("UnityEngine", "Object"), k = br.klass("Outfit7.TalkingTomGoldRun.Controller.UI.Dialog", "ExitGameDialogController");
    uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0;
    if (!find || !k) { if (esc_recent_ > 0 && said < 8) { said++; std::fprintf(stderr, "[input] exit dialog: class lookup failed (find %d, class %d)\n", find ? 1 : 0, k ? 1 : 0); } return false; }
    uint64_t dlg = 0; int total = 0, act = 0;
    for (int inactive = 0; inactive < 2 && !dlg; inactive++) {
        if (inactive && esc_recent_ <= 0) break;   // the all-objects search only runs while the exit dialog can be open (after Esc): on every click it froze the game when a screen closed
        uint64_t arr = br.invoke(find, 0, {br.type_object(k), uint64_t(inactive)}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0; if (inactive) total = n;
        for (int j = 0; j < n && j < 8; j++) { uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j); if (!c) continue;
            uint64_t b = br.call_method(c, "get_isActiveAndEnabled"), p = b ? br.unbox(b) : 0; const bool on = p && mem.read<uint8_t>(p); if (on) act++;
            if (on || (inactive && !dlg && esc_recent_ > 0)) { dlg = c; if (on) break; } }
    }
    if (!dlg) { if (esc_recent_ > 0 && said < 8) { said++; std::fprintf(stderr, "[input] exit dialog: no ExitGameDialogController found (%d instances)\n", total); } return false; }
    uint64_t yes = br.field_object(dlg, "YesButton"); if (!yes) { if (said < 8) { said++; std::fprintf(stderr, "[input] exit dialog: no Yes button\n"); } return false; }
    uint64_t tr = br.call_method(yes, "get_transform"); float r[4]; const char* why = "";
    const bool have = tr && project_rect(br, *machine_, tr, 0, r, &why);
    if (said < 8) { said++; std::fprintf(stderr, "[input] exit dialog found (%d active of %d): Yes at %s (%.2f,%.2f)-(%.2f,%.2f), click at %.2f,%.2f\n", act, total, have ? "found" : why, have ? r[0] : 0, have ? r[1] : 0, have ? r[2] : 0, have ? r[3] : 0, nx, ny); }
    if (!have || nx < r[0] || nx > r[2] || ny < r[1] || ny > r[3]) return false;
    int ok = bool_of(br, *machine_, br.call_method(yes, "TrySubmitFromController"));
    if (ok != 1) { bool f = false; br.call_method(yes, "FireActionClick", {}, &f); ok = f ? 1 : 0; }
    std::fprintf(stderr, "[input] exit dialog: Yes %s\n", ok == 1 ? "pressed" : "was not accepted");
    quit_in_ = 45; return true;   // the game gets a moment to save, then the window closes
}
// Enter (or A on a pad) on the exit dialog: when the focus is on Yes, press it the way the mouse click does (the game's own Submit on it did nothing in this port).
bool Session::exit_dialog_submit() {
    if (esc_recent_ <= 0) return false;
    Il2cppBridge br(*machine_); auto& mem = machine_->mem(); static int said = 0;
    uint64_t obj = br.klass("UnityEngine", "Object"), k = br.klass("Outfit7.TalkingTomGoldRun.Controller.UI.Dialog", "ExitGameDialogController");
    uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find || !k) { esc_recent_ = 0; return false; }
    uint64_t dlg = 0;
    for (int inactive = 0; inactive < 2 && !dlg; inactive++) {
        uint64_t arr = br.invoke(find, 0, {br.type_object(k), uint64_t(inactive)}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0;
        for (int j = 0; j < n && j < 8; j++) { uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j); if (!c) continue;
            uint64_t b = br.call_method(c, "get_isActiveAndEnabled"), p = b ? br.unbox(b) : 0; if ((p && mem.read<uint8_t>(p)) || inactive) { dlg = c; break; } }
    }
    if (!dlg) { esc_recent_ = 0; return false; }   // no exit dialog: stop looking until the next Esc
    uint64_t yes = br.field_object(dlg, "YesButton"); if (!yes) return false;
    auto active_graph = [&]() { uint64_t g = br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveModal"); return g ? g : br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveState"); };
    uint64_t graph = active_graph(), node = graph ? br.call_method(graph, "get_FocusedNode") : 0;
    bool on_yes = node && (node == br.field_object(yes, "controllerNavigationNode") || node == yes || br.field_object(node, "ActionTarget") == yes);
    if (node && !on_yes) {   // the object links did not match: compare where the focused item and the Yes button are on screen
        float a[4], b[4]; const char* why = ""; uint64_t nr = br.field_object(node, "Rect"); if (!nr) nr = br.call_method(node, "get_transform");
        uint64_t yt = br.call_method(yes, "get_transform");
        if (nr && yt && project_rect(br, *machine_, nr, 0, a, &why) && project_rect(br, *machine_, yt, 0, b, &why)) {
            const float cx = (a[0] + a[2]) / 2, cy = (a[1] + a[3]) / 2; on_yes = cx >= b[0] && cx <= b[2] && cy >= b[1] && cy <= b[3];
            if (said < 8) std::fprintf(stderr, "[input] exit dialog: focused item at %.2f,%.2f, Yes at (%.2f,%.2f)-(%.2f,%.2f)\n", cx, cy, b[0], b[1], b[2], b[3]); } }
    if (said < 8) { said++; std::fprintf(stderr, "[input] exit dialog: submit with the focus %s\n", on_yes ? "on Yes" : node ? "elsewhere" : "unknown"); }
    if (!on_yes) return false;
    int ok = bool_of(br, *machine_, br.call_method(yes, "TrySubmitFromController"));
    if (ok != 1) { bool f = false; br.call_method(yes, "FireActionClick", {}, &f); ok = f ? 1 : 0; }
    std::fprintf(stderr, "[input] exit dialog: Yes %s\n", ok == 1 ? "pressed" : "was not accepted");
    quit_in_ = 45; return true;
}
void Session::garage_action() {
    clear_highlight();   // B never brings the outline up
    Il2cppBridge br(*machine_); static int said = 0; const bool say = said < 30;
    uint64_t c = find_active(br, *machine_, "Outfit7.TalkingTomGoldRun.UI.TransportMetaCollection", "TransportMetaCollectionUiController");
    if (!c) {   // not the garage: the character screen has a Select / Equip button for whatever is shown, wherever the focus is
        uint64_t cs = find_active(br, *machine_, "Outfit7.TalkingTomGoldRun.Controller.UI", "CharacterSelectionUiController");
        if (!cs) { if (say) { said++; std::fprintf(stderr, "[input] B: no garage or character screen is open\n"); } return; }
        uint64_t btn = br.field_object(cs, "SelectButton");
        const int on = btn ? bool_of(br, *machine_, br.call_method(btn, "get_isActiveAndEnabled")) : -1, usable = btn ? bool_of(br, *machine_, br.call_method(btn, "get_interactable")) : -1;
        if (on != 1) { if (say) { said++; std::fprintf(stderr, "[input] B: character screen: nothing to equip (already selected, or it must be bought first)\n"); } return; }
        // the game's buttons run their own action on a controller press (not Unity's onClick)
        int ok = bool_of(br, *machine_, br.call_method(btn, "TrySubmitFromController")); const char* how = "controller press";
        if (ok != 1) { bool f = false; br.call_method(btn, "FireActionClick", {}, &f); ok = f ? 1 : 0; how = "click action"; }
        if (say) { said++; std::fprintf(stderr, "[input] B: character screen: select %s via %s (interactable %d)\n", ok == 1 ? "pressed" : "was not accepted", how, usable); }
        return;
    }
    uint64_t buy = br.field_object(c, "buyButton");
    struct Cand { const char* label; uint64_t node; } cands[] = { {"buy", buy ? br.field_object(buy, "controllerNavigationNode") : 0}, {"select", br.field_object(c, "selectNavigationNode")}, {"watch ad", br.field_object(c, "watchAdNavigationNode")} };
    for (auto& k : cands) {
        if (!k.node) continue; if (bool_of(br, *machine_, br.call_method(k.node, "get_IsAvailable")) != 1) continue;
        const int ok = bool_of(br, *machine_, br.call_method(k.node, "TrySubmit")); if (say) { said++; std::fprintf(stderr, "[input] garage action: %s -> %s\n", k.label, ok == 1 ? "pressed" : "the game did not accept it"); }
        if (ok == 1) return;
    }
    if (say) { said++; std::fprintf(stderr, "[input] garage action: nothing to buy, select or watch here\n"); }
}
bool Session::typing() const { return g_text_input.open; }
void Session::type(uint32_t c) {
    auto& in = g_text_input; if (!in.open) return;
    if (c == 13 || c == 27) {
        in.open = false; const char* name = c == 13 ? ".nativeSoftInputClosed()V" : ".nativeSoftInputCanceled()V";
        for (auto& [k, v] : jvm_->natives) if (k.find(name) != std::string::npos) { machine_->call(v, {jvm_->env(), player_}); break; }
        return;
    }
    auto letters = [&] { int n = 0; for (unsigned char b : in.text) n += (b & 0xC0) != 0x80; return n; };
    if (c == 8) { while (!in.text.empty() && (static_cast<unsigned char>(in.text.back()) & 0xC0) == 0x80) in.text.pop_back(); if (!in.text.empty()) in.text.pop_back(); }
    else if (c < 32 || c == 127 || (c >= 0xD800 && c < 0xE000) || c > 0xFFFF || (in.limit > 0 && letters() >= in.limit)) return;
    else if (c < 0x80) in.text += char(c);
    else if (c < 0x800) { in.text += char(0xC0 | c >> 6); in.text += char(0x80 | (c & 63)); }
    else { in.text += char(0xE0 | c >> 12); in.text += char(0x80 | (c >> 6 & 63)); in.text += char(0x80 | (c & 63)); }
    // The field copies what its on-screen keyboard holds, so the text goes there.
    Il2cppBridge br(*machine_); const uint64_t field = find_active(br, *machine_, "UnityEngine.UI", "InputField"), board = field ? br.call_method(field, "get_touchScreenKeyboard") : 0;  if (!board) return;
    const uint64_t p = machine_->heap().alloc(in.text.size() + 1); std::memcpy(machine_->mem().ptr(p, in.text.size() + 1), in.text.c_str(), in.text.size() + 1);
    br.call_method(board, "set_text", {br.call_raw("il2cpp_string_new", {p})}); machine_->heap().free(p);
    // The cursor goes along to the end. Left behind after more than one deleted letter it is outside the text, which the field does not survive.
    for (auto& [k, v] : jvm_->natives) if (k.find(".nativeSetInputSelection(II)V") != std::string::npos) { machine_->call(v, {jvm_->env(), player_, uint64_t(letters()), 0}); break; }
}
void Session::escape() {
    Il2cppBridge br(*machine_); static int said = 0; const bool say = said < 30;
    uint64_t dlg = find_active(br, *machine_, "Outfit7.TalkingTomGoldRun.Controller.UI.Dialog.Preloaded", "SaveMeDialogController");
    if (dlg) {   // the Save Me screen: Esc declines it (ends the run) like pressing its close button
        uint64_t close = br.field_object(dlg, "CloseNavigationNode"); int ok = close ? bool_of(br, *machine_, br.call_method(close, "TrySubmit")) : -1;
        const char* how = "close node";
        if (ok != 1) {   // the node is not available yet or does not run the action: press the dialog's own close button like a click on it would
            uint64_t bg = br.field_object(dlg, "BackgroundCloseButton");
            if (bg) { ok = bool_of(br, *machine_, br.call_method(bg, "TrySubmitFromController")); how = "close button"; if (ok != 1) { bool f = false; br.call_method(bg, "FireActionClick", {}, &f); ok = f ? 1 : 0; how = "close button click"; } }
        }
        if (say) { said++; std::fprintf(stderr, "[input] save me: %s -> %s\n", how, ok == 1 ? "pressed" : "the game did not accept it"); }
        return;   // a declined close is not retried with Back: that froze the game
    }
    if (in_run()) toggle_pause(); else { esc_recent_ = 1800; nav_command(6); }
}
void Session::garage_probe() {
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    uint64_t obj = br.klass("UnityEngine", "Object"), ctl = br.klass("Outfit7.TalkingTomGoldRun.UI.TransportMetaCollection", "TransportMetaCollectionUiController");
    uint64_t find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find || !ctl) { std::fprintf(stderr, "[garage] class not found\n"); return; }
    uint64_t arr = br.invoke(find, 0, {br.type_object(ctl), 0}); int n = arr ? mem.read<int32_t>(arr + 0x18) : 0; std::fprintf(stderr, "[garage] %d garage screens\n", n);
    auto flag = [&](uint64_t o, const char* m) { uint64_t b = br.call_method(o, m); uint64_t p = b ? br.unbox(b) : 0; return p ? int(mem.read<uint8_t>(p)) : -1; };
    auto count = [&](uint64_t list) { if (!list) return -1; uint64_t b = br.call_method(list, "get_Count"); uint64_t p = b ? br.unbox(b) : 0; return p ? int(mem.read<int32_t>(p)) : -1; };
    auto node = [&](const char* label, uint64_t nd) {
        if (!nd) { std::fprintf(stderr, "[garage]   %-22s none\n", label); return; }
        std::fprintf(stderr, "[garage]   %-22s available %d, neighbours up %d down %d left %d right %d\n", label, flag(nd, "get_IsAvailable"), count(br.field_object(nd, "Up")), count(br.field_object(nd, "Down")), count(br.field_object(nd, "Left")), count(br.field_object(nd, "Right"))); };
    for (int j = 0; j < n && j < 2; j++) { uint64_t c = mem.read<uint64_t>(arr + 0x20 + 8 * j);
        std::fprintf(stderr, "[garage] screen %d active %d\n", j, flag(c, "get_isActiveAndEnabled"));
        for (const char* f : {"closeNavigationNode", "selectNavigationNode", "watchAdNavigationNode", "obstacleArenaNavigationNode"}) node(f, br.field_object(c, f));
        uint64_t buy = br.field_object(c, "buyButton"); node("buyButton node", buy ? br.field_object(buy, "controllerNavigationNode") : 0);
        std::fprintf(stderr, "[garage]   buyButton object %s, active %d\n", buy ? "present" : "missing", buy ? flag(buy, "get_isActiveAndEnabled") : -1);
        uint64_t tabs = br.field_object(c, "tabs"); int nt = count(tabs); std::fprintf(stderr, "[garage]   %d tabs\n", nt);
        std::fprintf(stderr, "[garage]   leading rows %d, trailing rows %d\n", count(br.field_object(c, "controllerLeadingRows")), count(br.field_object(c, "controllerTrailingRows"))); }
}
bool Session::toggle_pause() {
    Il2cppBridge br(*machine_);
    const char* ns = "Outfit7.TalkingTomGoldRun.GameState";
    uint64_t mgr = br.call_static(ns, "TtgrGameStateManager", "get_Instance"); if (!mgr) return false;
    uint64_t cur = br.call_method(mgr, "get_CurrentState"); if (!cur) return false;
    std::string cls = br.class_name(cur);
    uint64_t dlg = br.call_method(cur, "get_GamePauseDialogState");
    if (cls != "RunnerState") return false;
    uint64_t gc = br.call_static("Outfit7.TalkingTomGoldRun.Runner", "GameController", "get_Instance");
    uint64_t pb = gc ? br.unbox(br.call_method(gc, "get_Paused")) : 0;
    bool paused = pb && machine_->mem().read<uint8_t>(pb) != 0;
    bool f = false;
    if (paused && dlg) { br.call_method(dlg, "CloseGamePausedDialog", {}, &f); return f; }
    if (!paused) { br.call_method(cur, "OpenGamePauseDialog", {}, &f); return f; }
    return false;
}
}
