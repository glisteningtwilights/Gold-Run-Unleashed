#include "audio_out.h"
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include <miniaudio.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace gru {
namespace {
// Plays what the game produces. The device is opened with the game's own sample rate and channel count (the system converts for the
// speakers), and playback waits for a small head start so the gaps between frames do not turn into crackling.
class DeviceSink final : public AudioSink {
public:
    ~DeviceSink() override { close(); }
    void write(const void* pcm, size_t frames, int channels, bool is_float, int rate) override {
        if (rate <= 0 || channels <= 0) return;
        if (!open_ || rate != rate_ || channels != channels_) { close(); if (failed_ == rate * 100 + channels || !open(rate, channels)) { failed_ = rate * 100 + channels; return; } }
        std::lock_guard<std::mutex> lock(mu_);
        size_t n = frames * size_t(channels), old = queue_.size();
        if (old > size_t(rate_) * channels_ / 2) return;   // more than half a second waiting: drop rather than fall further behind
        queue_.resize(old + n);
        if (is_float) std::memcpy(&queue_[old], pcm, n * 4);
        else { auto* s = static_cast<const int16_t*>(pcm); for (size_t i = 0; i < n; i++) queue_[old + i] = s[i] / 32768.0f; }
    }
private:
    bool open(int rate, int channels) {
        ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32; cfg.playback.channels = ma_uint32(channels); cfg.sampleRate = ma_uint32(rate);
        cfg.dataCallback = [](ma_device* d, void* out, const void*, ma_uint32 frames) { static_cast<DeviceSink*>(d->pUserData)->fill(static_cast<float*>(out), frames); };
        cfg.pUserData = this; rate_ = rate; channels_ = channels; playing_ = false; queue_.clear();
        if (ma_device_init(nullptr, &cfg, &dev_) != MA_SUCCESS) { std::fprintf(stderr, "[audio] could not open the sound device\n"); return false; }
        open_ = true; if (ma_device_start(&dev_) != MA_SUCCESS) { close(); return false; }
        std::fprintf(stderr, "[audio] sound device open at %d Hz, %d channels\n", rate, channels); return true;
    }
    void close() { if (open_) { ma_device_uninit(&dev_); open_ = false; } }
    void fill(float* out, ma_uint32 frames) {
        std::lock_guard<std::mutex> lock(mu_);
        size_t want = size_t(frames) * channels_, head_start = size_t(rate_) * channels_ * 15 / 100;
        if (!playing_) { if (queue_.size() < head_start) { std::fill(out, out + want, 0.0f); return; } playing_ = true; }
        size_t have = std::min(want, queue_.size());
        std::memcpy(out, queue_.data(), have * 4); std::fill(out + have, out + want, 0.0f);
        queue_.erase(queue_.begin(), queue_.begin() + ptrdiff_t(have));
        if (have < want) playing_ = false;   // ran dry: wait for a new head start
    }
    ma_device dev_{}; bool open_ = false; int rate_ = 0, channels_ = 0, failed_ = 0; bool playing_ = false; std::mutex mu_; std::vector<float> queue_;
};
}  // namespace

std::shared_ptr<AudioSink> make_device_sink() {
    return std::make_shared<DeviceSink>();   // opens when the game starts its audio stream
}
}  // namespace gru
