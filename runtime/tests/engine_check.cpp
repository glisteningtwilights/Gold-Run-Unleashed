// Dev check: loads libil2cpp, libmain and libunity from a directory, runs init functions and both JNI_OnLoad calls,
// then lists the native methods the engine registered.
#include "gru/audio.h"
#include "gru/jni.h"
#include "gru/gles.h"
#include "gru/android_java.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <vector>
#include <cstdlib>
int main(int argc, char** argv) {
    if (argc < 3) { std::puts("usage: gru_engine_check <dir with arm64 libs> <host Data dir>"); return 2; }
    gru::Machine m; std::string err, dir = argv[1]; m.data_dir = argv[2]; m.user_dir = std::getenv("GRU_USER") ? std::getenv("GRU_USER") : "/tmp/gru-user"; { std::error_code ec; for (const char* d : {"/files", "/cache", "/obb"}) std::filesystem::create_directories(m.user_dir + d, ec); } m.trace = std::getenv("GRU_TRACE") != nullptr; m.trace_shims = m.trace && std::string(std::getenv("GRU_TRACE")) == "2"; if (const char* ap = std::getenv("GRU_APK")) m.apk_path = ap;
    if (const char* w = std::getenv("GRU_WATCHDOG")) { int secs = std::atoi(w); std::thread([&m, secs] { for (;;) { std::this_thread::sleep_for(std::chrono::seconds(secs)); m.request_dump(); } }).detach(); }
    const std::pair<const char*, uint64_t> libs[] = {{"libil2cpp.so", 0x10000000}, {"libmain.so", 0x1C000000}, {"libunity.so", 0x20000000}};
    for (auto& [n, base] : libs) if (!m.load_library(dir + "/" + n, base, err)) { std::printf("load %s failed: %s\n", n, err.c_str()); return 1; }
    gru::install_graphics(m, 540, 960);
    gru::Jvm jvm(m);
    gru::install_android_java(jvm, m.data_dir);
    for (auto& [n, base] : libs) { auto* img = m.image(n); int c = 0; for (uint64_t fn : img->init_array) { m.call(fn, {0, 0, 0}); c++; } std::printf("%s: %d init functions\n", n, c); }
    for (const char* n : {"libmain.so", "libunity.so"}) {
        uint64_t f = m.image(n)->exports.count("JNI_OnLoad") ? m.image(n)->exports.at("JNI_OnLoad") : 0;
        if (f) std::printf("%s JNI_OnLoad -> 0x%llx\n", n, (unsigned long long)m.call(f, {jvm.java_vm(), 0}));
    }
    std::printf("registered natives: %zu\n", jvm.natives.size());
    for (auto& [k, v] : jvm.natives) std::printf("  %s @0x%llx\n", k.c_str(), (unsigned long long)v);
    auto init = jvm.natives.find("com/unity3d/player/UnityPlayer.initJni(Landroid/content/Context;I)V");
    if (init != jvm.natives.end()) {
        m.call(init->second, {jvm.env(), jvm.new_instance("com/unity3d/player/UnityPlayer"), jvm.new_instance("android/app/Activity"), 0});
        std::puts("initJni returned; Java calls made:");
        for (auto& [k, c] : jvm.java_calls) std::printf("  %s x%d%s\n", k.c_str(), c, jvm.unimplemented_java.count(k) ? "  (no implementation yet)" : "");
    }
    auto nat = [&](const char* cls, const char* sig) { auto it = jvm.natives.find(std::string("com/unity3d/player/") + cls + sig); return it == jvm.natives.end() ? 0ull : it->second; };
    const char* P = "UnityPlayerForActivityOrService";
    uint64_t player = jvm.new_instance("com/unity3d/player/UnityPlayerForActivityOrService");

    int present_count = 0; int shot_at = std::getenv("GRU_SHOT_AT") ? std::atoi(std::getenv("GRU_SHOT_AT")) : 0; const char* shot_path = std::getenv("GRU_SHOT");
    gru::g_on_present = [&](int w, int h) {
        present_count++;
        int every = std::getenv("GRU_SHOT_EVERY") ? std::atoi(std::getenv("GRU_SHOT_EVERY")) : 0;
        if (shot_path && ((every > 0 && present_count % every == 0) || present_count == shot_at)) {
            using ReadPixels = void (*)(int, int, int, int, unsigned, unsigned, void*);
            auto rp = reinterpret_cast<ReadPixels>(gru::gl_host().proc("glReadPixels")); if (!rp) return;
            std::vector<unsigned char> px(size_t(w) * h * 4); rp(0, 0, w, h, 0x1908, 0x1401, px.data());
            char name[512]; std::snprintf(name, sizeof name, "%s.%d.ppm", shot_path, present_count); FILE* f = std::fopen(name, "wb"); std::fprintf(f, "P6\n%d %d\n255\n", w, h);
            for (int y = h - 1; y >= 0; y--) for (int x = 0; x < w; x++) std::fwrite(&px[(size_t(y) * w + x) * 4], 1, 3, f);
            std::fclose(f); std::fprintf(stderr, "[gru] saved %s\n", name);
        } };
    int render_calls = std::getenv("GRU_RENDERS") ? std::atoi(std::getenv("GRU_RENDERS")) : 3;
    if (std::getenv("GRU_RUN_FRAMES")) {
        jvm.java_calls.clear();
        if (auto f = nat(P, ".nativeFocusChanged(Z)V")) m.call(f, {jvm.env(), player, 1});
        if (auto f = nat(P, ".nativeRecreateGfxState(ILandroid/view/Surface;)V")) m.call(f, {jvm.env(), player, 0, jvm.new_instance("android/view/Surface")});
        if (auto f = nat(P, ".nativeResume()V")) m.call(f, {jvm.env(), player});
        // GRU_TAP=<render>:<x>:<y> taps the screen (down at that render call, up four renders later); several taps can be separated by commas
        struct Tap { int at; float x, y; }; std::vector<Tap> taps;
        if (const char* t = std::getenv("GRU_TAP")) { std::string spec = t; size_t p0 = 0; while (p0 < spec.size()) { size_t p1 = spec.find(',', p0); if (p1 == std::string::npos) p1 = spec.size(); Tap tp{}; if (std::sscanf(spec.substr(p0, p1 - p0).c_str(), "%d:%f:%f", &tp.at, &tp.x, &tp.y) == 3) taps.push_back(tp); p0 = p1 + 1; } }
        auto inject = [&](int action, float x, float y) { auto it = jvm.natives.find("com/unity3d/player/UnityPlayer.nativeInjectEvent(Landroid/view/InputEvent;)Z"); if (it == jvm.natives.end()) return;
            int64_t now = gru::Machine::now_ns(); auto ev = gru::new_motion_event(jvm, action, {{0, x, y}}, now, now); auto r = m.call(it->second, {jvm.env(), player, ev}); std::fprintf(stderr, "[gru] touch %s at %.0f,%.0f -> %llu\n", action == gru::kActionDown ? "down" : action == gru::kActionMove ? "move" : "up", x, y, (unsigned long long)r); };
        for (int i = 0; i < render_calls; i++) if (auto f = nat(P, ".nativeRender()Z")) {
            for (auto& tp : taps) { static const int hold = std::getenv("GRU_TAP_HOLD") ? std::atoi(std::getenv("GRU_TAP_HOLD")) : 4; if (i == tp.at) inject(gru::kActionDown, tp.x, tp.y); if (i > tp.at && i < tp.at + hold) inject(gru::kActionMove, tp.x + (i - tp.at) % 2, tp.y); if (i == tp.at + hold) inject(gru::kActionUp, tp.x, tp.y); } gru::audio_pump(m, gru::Machine::now_ns()); auto r = m.call(f, {jvm.env(), player}); if (i < 5 || i % 50 == 0) std::fprintf(stderr, "nativeRender #%d -> %llu (presents so far: %d)\n", i, (unsigned long long)r, present_count); }
        std::puts("Java calls after frames:");
        for (auto& [k, c] : jvm.java_calls) std::printf("  %s x%d%s\n", k.c_str(), c, jvm.unimplemented_java.count(k) ? "  (no implementation yet)" : "");
    }
    for (auto& [n, c] : m.unimplemented) std::printf("  unimplemented libc: %s x%d\n", n.c_str(), c);
}
