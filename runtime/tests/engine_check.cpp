// Dev check: loads libil2cpp, libmain and libunity from a directory, runs init functions and both JNI_OnLoad calls,
// then lists the native methods the engine registered.
#include "gru/jni.h"
#include "gru/gles.h"
#include "gru/android_java.h"
#include <chrono>
#include <cstdio>
#include <thread>
#include <cstdlib>
int main(int argc, char** argv) {
    if (argc < 3) { std::puts("usage: gru_engine_check <dir with arm64 libs> <host Data dir>"); return 2; }
    gru::Machine m; std::string err, dir = argv[1]; m.data_dir = argv[2]; m.trace = std::getenv("GRU_TRACE") != nullptr; m.trace_shims = m.trace && std::string(std::getenv("GRU_TRACE")) == "2"; if (const char* ap = std::getenv("GRU_APK")) m.apk_path = ap;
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
    if (std::getenv("GRU_RUN_FRAMES")) {
        jvm.java_calls.clear();
        if (auto f = nat(P, ".nativeFocusChanged(Z)V")) m.call(f, {jvm.env(), player, 1});
        if (auto f = nat(P, ".nativeRecreateGfxState(ILandroid/view/Surface;)V")) m.call(f, {jvm.env(), player, 0, jvm.new_instance("android/view/Surface")});
        if (auto f = nat(P, ".nativeResume()V")) m.call(f, {jvm.env(), player});
        for (int i = 0; i < 3; i++) if (auto f = nat(P, ".nativeRender()Z")) std::printf("nativeRender -> %llu\n", (unsigned long long)m.call(f, {jvm.env(), player}));
        std::puts("Java calls after frames:");
        for (auto& [k, c] : jvm.java_calls) std::printf("  %s x%d%s\n", k.c_str(), c, jvm.unimplemented_java.count(k) ? "  (no implementation yet)" : "");
    }
    for (auto& [n, c] : m.unimplemented) std::printf("  unimplemented libc: %s x%d\n", n.c_str(), c);
}
