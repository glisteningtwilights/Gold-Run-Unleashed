// Plays the game's audio on the computer's default output device (miniaudio: WASAPI on Windows).
#pragma once
#include "gru/audio.h"
#include <memory>

namespace gru {
std::shared_ptr<AudioSink> make_device_sink();   // null if no output device could be opened
}
