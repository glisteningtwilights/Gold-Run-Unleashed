// Audio output: the game's AAudio calls are served by the runtime; finished PCM goes to an AudioSink (a real device on Windows, nothing in tests).
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>

namespace gru {
class Machine;

struct AudioSink {
    virtual ~AudioSink() = default;
    virtual void write(const void* pcm, size_t frames, int channels, bool is_float, int sample_rate) = 0;
};

void set_audio_sink(std::shared_ptr<AudioSink> sink);
void install_aaudio_shims(Machine& M);
// Runs the game's audio callbacks for the virtual time that has passed since the last call; call this once per rendered frame.
void audio_pump(Machine& M, int64_t now_ns);
}  // namespace gru
