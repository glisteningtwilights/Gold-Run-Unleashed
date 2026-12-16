#pragma once
#include "gru/jni.h"

namespace gru {

// Size of the screen the engine sees (set before the session starts).
void set_display_size(int width, int height);

// Registers the stand-ins for the Android/Unity Java classes the engine calls into.
void install_android_java(Jvm& jvm, const std::string& data_dir);

// Touch input: builds a Java MotionEvent stand-in the engine can read through JNI (pass it to UnityPlayer.nativeInjectEvent).
struct TouchPointer { int id; float x, y; };
constexpr int kActionDown = 0, kActionUp = 1, kActionMove = 2, kActionCancel = 3, kActionPointerDown = 5, kActionPointerUp = 6;
uint64_t new_motion_event(Jvm& jvm, int action, const std::vector<TouchPointer>& pointers, int64_t down_time_ns, int64_t event_time_ns);

}  // namespace gru
