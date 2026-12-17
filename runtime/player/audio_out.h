// Plays the game's audio on the computer's default output device (miniaudio: WASAPI on Windows).
#pragma once
#include "gru/audio.h"
#include <memory>
#include <vector>
#include <cstdint>

namespace gru {
std::shared_ptr<AudioSink> make_device_sink();   // null if no output device could be opened
void play_clip(const std::vector<uint8_t>& mp3);   // plays a short mp3 once on its own device (the launch sound)
void stop_clip();
}
