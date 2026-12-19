#include "gru/session.h"
#include "gru/prof.h"
#include <algorithm>
#include "gru/audio.h"
#include "gru/gles.h"
#include "gru/vk.h"
#include "gru/il2cpp_bridge.h"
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
    auto step = [&](const char* text, double f) { std::fprintf(stderr, "step: %s\n", text); if (opt.on_step) opt.on_step(text, f); };
    machine_ = std::make_unique<Machine>();
    Machine& m = *machine_; m.start_preemption();
    m.data_dir = opt.data_dir; m.user_dir = opt.user_dir; m.cache_dir = opt.cache_dir.empty() ? opt.user_dir + "/cache" : opt.cache_dir; m.apk_path = opt.apk_path;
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
    set_display_size(opt.width, opt.height); set_native_size(opt.width, opt.height);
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
    set_display_size(width, height); set_native_size(width, height); set_surface_size(width, height); set_vulkan_window_size(width, height);
    std::fprintf(stderr, "[gru] window resized to %dx%d\n", width, height);
    if (recreate_) machine_->call(recreate_, {jvm_->env(), player_, 0, jvm_->new_instance("android/view/Surface")});
    if (wide_) widescreen(true);   // the cameras work their shape out again for the new window
}

void Session::set_focus(bool focused) { if (focus_) machine_->call(focus_, {jvm_->env(), player_, uint64_t(focused)}); }

void Session::frame() {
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
        if (n % 300 == 0) { std::fprintf(stderr, "[prof] last 300 frames, per frame: %.1f ms total = graphics calls %.1f + other runtime calls %.1f + game code %.1f; new instructions translated %lld\n", ms(sum_took) / 300, ms(sum_gl) / 300, ms(sum_other) / 300, ms(sum_took - sum_gl - sum_other) / 300, static_cast<long long>(sum_reads)); sum_took = sum_gl = sum_other = sum_reads = 0; }
    } else if (took > 80000000 && logged < 300) { logged++; std::fprintf(stderr, "[hitch] frame %ld took %lld ms\n", n, static_cast<long long>(took / 1000000)); }   // a stall on the first frame of a screen is what makes it look wrong
}

void Session::print_java_calls(const char* filter) {
    for (auto& [k, c] : jvm_->java_calls) if (!filter || k.find(filter) != std::string::npos) std::fprintf(stderr, "[javacalls] %s x%d%s\n", k.c_str(), c, jvm_->unimplemented_java.count(k) ? "  (no implementation)" : "");
}

void Session::key(int keycode, bool down, int repeat, int unicode, bool gamepad) {
    if (!inject_) return; int64_t now = Machine::now_ns(); if (down && !repeat) key_down_ns_ = now;
    auto ev = new_key_event(*jvm_, down ? kKeyDown : kKeyUp, keycode, 0, 0, repeat, unicode, key_down_ns_, now, gamepad);
    machine_->call(inject_, {jvm_->env(), player_, ev});
}

void Session::mouse(int action, float x, float y, int buttons, int action_button, float vscroll, float hscroll) {
    if (!inject_) return; int64_t now = Machine::now_ns(); if (action == kActionDown) mouse_down_ns_ = now;
    auto ev = new_mouse_event(*jvm_, action, x, y, buttons, action_button, vscroll, hscroll, mouse_down_ns_, now);
    machine_->call(inject_, {jvm_->env(), player_, ev});
}

void Session::touch(int action, int id, float x, float y) {
    if (!inject_) return;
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
    uint64_t v = machine_->alloc(8); machine_->mem().write<uint64_t>(v, uint64_t(action[direction]));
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
    { uint64_t off = machine_->alloc(8); machine_->mem().write<uint64_t>(off, 1); br.call_static("Outfit7.Input", "ControllerNavigationCursorHelper", "set_DisabledCursor", {off}); }   // no cursor: the focused item is highlighted instead
    uint64_t v = machine_->alloc(8); machine_->mem().write<uint64_t>(v, uint64_t(command));
    bool found = false; br.call_method(router, "HandleCommand", {v}, &found);
    if (say) std::fprintf(stderr, "[input] menu %s -> %s\n", names[command], found ? "sent to the game's router" : "HandleCommand not found");
    if (found) highlight_focused();
    return found;
}
// What is drawn for the focused item: the image of its button when it has one, else the focus node's own rectangle (tabs, missions and close buttons have no GameActionButton).
static uint64_t visual_transform(Il2cppBridge& br, uint64_t btn, std::string* what = nullptr) {
    bool found = false; uint64_t tg = br.call_method(btn, "get_targetGraphic", {}, &found); if (!found) tg = br.call_method(btn, "get_TargetGraphic", {}, &found);
    if (tg) { uint64_t tr = br.call_method(tg, "get_transform"); if (tr) { if (what) *what = "target graphic " + br.class_name(tg); return tr; } }
    if (what) *what = "the button itself"; return br.call_method(btn, "get_transform");
}
static uint64_t pick_transform(Il2cppBridge& br, uint64_t node, std::string* what) {
    uint64_t target = br.field_object(node, "ActionTarget");
    uint64_t btn = target ? br.field_object(target, "ButtonPlus") : 0; if (!btn && target) btn = br.field_object(target, "Button");
    if (btn) return visual_transform(br, btn, what);
    uint64_t rect = br.field_object(node, "Rect"); if (rect) { if (what) *what = "node rect"; return rect; }
    if (what) *what = "node"; return br.call_method(node, "get_transform");
}
static constexpr float kHlScale = 1.2f;
// Where an item sits on screen: its rectangle's corners projected through the main camera, as 0..1 from the top left.
static bool project_rect(Il2cppBridge& br, Machine& m, uint64_t tr, float out[4]) {
    auto& mem = m.mem();
    auto vec3 = [&](uint64_t o, float* v) { uint64_t p = o ? br.unbox(o) : 0; if (!p) return false; for (int i = 0; i < 3; i++) v[i] = mem.read<float>(p + 4 * i); return true; };
    uint64_t cam = br.call_static("UnityEngine", "Camera", "get_main"); if (!cam) return false;
    float pos[3], rt[3], up[3], ls[3]; if (!vec3(br.call_method(tr, "get_position"), pos) || !vec3(br.call_method(tr, "get_right"), rt) || !vec3(br.call_method(tr, "get_up"), up) || !vec3(br.call_method(tr, "get_lossyScale"), ls)) return false;
    uint64_t rc = br.call_method(tr, "get_rect"), rp = rc ? br.unbox(rc) : 0; if (!rp) return false;
    const float rx = mem.read<float>(rp), ry = mem.read<float>(rp + 4), rw = mem.read<float>(rp + 8), rh = mem.read<float>(rp + 12);
    uint64_t pwb = br.call_method(cam, "get_pixelWidth"), phb = br.call_method(cam, "get_pixelHeight"); uint64_t pwp = pwb ? br.unbox(pwb) : 0, php = phb ? br.unbox(phb) : 0; if (!pwp || !php) return false;
    const float pw = float(mem.read<int32_t>(pwp)), ph = float(mem.read<int32_t>(php)); if (pw < 1 || ph < 1) return false;
    float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
    for (int c = 0; c < 4; c++) {
        const float lx = rx + (c & 1 ? rw : 0), ly = ry + (c & 2 ? rh : 0); uint64_t v = m.alloc(16);
        for (int i = 0; i < 3; i++) mem.write<float>(v + 4 * i, pos[i] + rt[i] * lx * ls[0] + up[i] * ly * ls[1]);
        float sp[3]; if (!vec3(br.call_method(cam, "WorldToScreenPoint", {v}), sp) || sp[2] <= 0) return false;
        minx = std::min(minx, sp[0]); maxx = std::max(maxx, sp[0]); miny = std::min(miny, sp[1]); maxy = std::max(maxy, sp[1]);
    }
    out[0] = minx / pw; out[1] = 1.f - maxy / ph; out[2] = maxx / pw; out[3] = 1.f - miny / ph; return true;
}
void Session::outline_off() {
    gru::set_vulkan_outline(0, 0, 0, 0, false);
    if (ol_handle_) { Il2cppBridge br(*machine_); br.call_raw("il2cpp_gchandle_free", {ol_handle_}); ol_handle_ = 0; }
}
bool Session::outline_update() {
    if (!ol_handle_) return false;
    Il2cppBridge br(*machine_); uint64_t tr = br.call_raw("il2cpp_gchandle_get_target", {ol_handle_}); float r[4];
    if (!tr || !project_rect(br, *machine_, tr, r)) { gru::set_vulkan_outline(0, 0, 0, 0, false); return false; }
    static int said = 0; if (said < 12) { said++; std::fprintf(stderr, "[input] outline: x %.3f..%.3f, y %.3f..%.3f of the screen\n", r[0], r[2], r[1], r[3]); }
    gru::set_vulkan_outline(r[0], r[1], r[2], r[3], true); return true;
}
static int instance_id(Il2cppBridge& br, Machine& m, uint64_t obj) { uint64_t b = br.call_method(obj, "GetInstanceID"), p = b ? br.unbox(b) : 0; return p ? m.mem().read<int32_t>(p) : 0; }
void Session::clear_highlight() {
    Il2cppBridge br(*machine_);
    for (auto& e : hl_) {
        uint64_t tr = br.call_raw("il2cpp_gchandle_get_target", {e.handle});
        if (tr) { uint64_t v = machine_->alloc(16); for (int i = 0; i < 3; i++) machine_->mem().write<float>(v + 4 * i, e.base[i]); br.call_method(tr, "set_localScale", {v}); }
        br.call_raw("il2cpp_gchandle_free", {e.handle});
    }
    hl_.clear();
}
void Session::highlight_tick() {
    static unsigned ot = 0; if (ol_handle_ && ++ot % 2 == 0) outline_update();
    if (hl_.empty()) { static unsigned f = 0; if (hl_node_ && ++f % 3 == 0) highlight_focused(); return; }
    static unsigned n = 0; if (++n % 3 == 0) { highlight_focused(); if (hl_.empty()) return; }   // also follows focus the game moves by itself
    Il2cppBridge br(*machine_); auto& mem = machine_->mem(); auto& e = hl_.back();
    uint64_t tr = br.call_raw("il2cpp_gchandle_get_target", {e.handle}); if (!tr) return;
    uint64_t sc = br.call_method(tr, "get_localScale"); uint64_t sp = sc ? br.unbox(sc) : 0; if (!sp) return;
    bool same = true; for (int i = 0; i < 3; i++) if (std::fabs(mem.read<float>(sp + 4 * i) - e.base[i] * kHlScale) > 0.002f) same = false;
    if (same) return;
    static int said = 0; if (said < 6) { said++; std::fprintf(stderr, "[input] highlight: the game changed the scale to %.3f (wanted %.3f), putting it back\n", mem.read<float>(sp), e.base[0] * kHlScale); }
    uint64_t v = machine_->alloc(16); for (int i = 0; i < 3; i++) mem.write<float>(v + 4 * i, e.base[i] * kHlScale);
    br.call_method(tr, "set_localScale", {v});
}
void Session::highlight_focused() {
    // The game's focus cursor is switched off, so the focused item is drawn a little larger.
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    uint64_t graph = br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveModal"); if (!graph) graph = br.call_static("Outfit7.Input", "ControllerNavigationGraph", "get_ActiveState");
    uint64_t node = graph ? br.call_method(graph, "get_FocusedNode") : 0;
    static int logged = 0; const bool say = logged < 120;
    if (!node) { clear_highlight(); hl_node_ = 0; outline_off(); if (say) { logged++; std::fprintf(stderr, "[input] highlight: nothing is focused\n"); } return; }
    const int nid = instance_id(br, *machine_, node);
    if (nid && nid == hl_node_) return;   // same item as before: nothing to do
    clear_highlight(); outline_off(); hl_node_ = nid;
    std::string what; uint64_t tr = pick_transform(br, node, &what);
    { uint64_t par = tr ? br.call_method(tr, "get_parent") : 0, pn = par ? br.call_method(par, "get_name") : 0;
      if (pn) { auto& m = machine_->mem(); int n = m.read<int32_t>(pn + 0x10); std::string r; for (int k = 0; k < n && k < 40; k++) r += char(m.read<uint16_t>(pn + 0x14 + 2 * k) & 0x7f);
        if (r == "WorldColliders") { if (say) { logged++; std::fprintf(stderr, "[input] highlight: focused item is a 3D touch collider (%s), the renderer outlines it\n", what.c_str()); } ol_handle_ = uint32_t(br.call_raw("il2cpp_gchandle_new", {tr, 0})); outline_update(); return; } } }
    uint64_t sc = tr ? br.call_method(tr, "get_localScale") : 0; uint64_t sp = sc ? br.unbox(sc) : 0;
    if (!sp) { if (say) { logged++; std::fprintf(stderr, "[input] highlight: %s has nothing to enlarge\n", br.class_name(node).c_str()); } return; }
    HlEntry e{}; e.id = instance_id(br, *machine_, tr);
    for (int i = 0; i < 3; i++) e.base[i] = mem.read<float>(sp + 4 * i);
    for (auto& old : hl_known_) if (old.id == e.id && e.id) for (int i = 0; i < 3; i++) e.base[i] = old.base[i];   // already enlarged once: keep the true original size
    bool known = false; for (auto& old : hl_known_) if (old.id == e.id) known = true; if (!known) hl_known_.push_back(e);
    uint64_t v = machine_->alloc(16); for (int i = 0; i < 3; i++) mem.write<float>(v + 4 * i, e.base[i] * kHlScale);
    br.call_method(tr, "set_localScale", {v});
    e.handle = uint32_t(br.call_raw("il2cpp_gchandle_new", {tr, 0})); hl_.push_back(e);
    if (say) {
        logged++;
        auto str = [&](uint64_t o) { std::string r; if (!o) return std::string("-"); int n = mem.read<int32_t>(o + 0x10); for (int k = 0; k < n && k < 40; k++) { uint16_t c = mem.read<uint16_t>(o + 0x14 + 2 * k); r += c < 128 ? char(c) : '?'; } return r; };
        uint64_t par = br.call_method(tr, "get_parent"); uint64_t rc = br.call_method(tr, "get_rect"), rp = rc ? br.unbox(rc) : 0;
        std::fprintf(stderr, "[input] highlight: %s enlarged via %s '%s' (parent '%s'), size %.0fx%.0f\n", br.class_name(node).c_str(), what.c_str(), str(br.call_method(tr, "get_name")).c_str(), str(par ? br.call_method(par, "get_name") : 0).c_str(), rp ? mem.read<float>(rp + 8) : -1.f, rp ? mem.read<float>(rp + 12) : -1.f);
    }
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
