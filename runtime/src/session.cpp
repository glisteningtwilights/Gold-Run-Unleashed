#include "gru/session.h"
#include "gru/audio.h"
#include "gru/gles.h"
#include <cstdio>
#include <filesystem>

namespace gru {

Session::Session() = default;
Session::~Session() = default;

uint64_t Session::native(const char* tail) const {
    auto it = jvm_->natives.find(std::string("com/unity3d/player/") + tail);
    return it == jvm_->natives.end() ? 0 : it->second;
}

bool Session::start(const SessionOptions& opt, std::string& err) {
    auto step = [&](const char* text, double f) { std::fprintf(stderr, "step: %s\n", text); if (opt.on_step) opt.on_step(text, f); };
    machine_ = std::make_unique<Machine>();
    Machine& m = *machine_;
    m.data_dir = opt.data_dir; m.user_dir = opt.user_dir; m.apk_path = opt.apk_path;
    { std::error_code ec; for (const char* d : {"/files", "/cache", "/obb"}) std::filesystem::create_directories(opt.user_dir + d, ec); }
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
    if (auto f = pn(".nativeRecreateGfxState(ILandroid/view/Surface;)V")) m.call(f, {jvm_->env(), player_, 0, jvm_->new_instance("android/view/Surface")});
    if (auto f = pn(".nativeResume()V")) m.call(f, {jvm_->env(), player_});
    return true;
}

void Session::set_focus(bool focused) { if (focus_) machine_->call(focus_, {jvm_->env(), player_, uint64_t(focused)}); }

void Session::frame() {
    audio_pump(*machine_, Machine::now_ns());
    machine_->call(render_, {jvm_->env(), player_});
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
