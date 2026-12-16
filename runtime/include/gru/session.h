// One running copy of the game: loads the player's own ARM64 libraries, brings the engine up, and then steps it one frame at a time.
#pragma once
#include "gru/android_java.h"
#include "gru/jni.h"
#include "gru/machine.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gru {

struct SessionOptions {
    std::string lib_dir;    // folder with libil2cpp.so, libmain.so, libunity.so (extracted from the player's APK)
    std::string data_dir;   // the game's bin/Data folder (extracted from the player's APK)
    std::string user_dir;   // where saves and caches live; created if missing
    std::string apk_path;   // the player's APK, for resources the engine reads from it
    int width = 540, height = 960;
    std::function<void(const std::string& status, double fraction)> on_step;   // start-up progress, 0..1
};

class Session {
public:
    Session();
    ~Session();
    bool start(const SessionOptions& opt, std::string& error);
    void frame();                                                           // audio, then one engine frame
    void touch(int action, int pointer_id, float x, float y);               // kActionDown / kActionMove / kActionUp
    void set_focus(bool focused);
    Machine& machine() { return *machine_; }
    Jvm& jvm() { return *jvm_; }
private:
    uint64_t native(const char* name_and_sig) const;
    std::unique_ptr<Machine> machine_;
    std::unique_ptr<Jvm> jvm_;
    uint64_t player_ = 0, render_ = 0, inject_ = 0, focus_ = 0;
    std::vector<TouchPointer> down_; int64_t down_ns_ = 0;
};

}  // namespace gru
