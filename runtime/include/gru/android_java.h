#pragma once
#include "gru/jni.h"

namespace gru {

// Registers the stand-ins for the Android/Unity Java classes the engine calls into.
void install_android_java(Jvm& jvm, const std::string& data_dir);

}  // namespace gru
