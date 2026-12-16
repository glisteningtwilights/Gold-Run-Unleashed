#include "audio_out.h"
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include <miniaudio.h>
#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

namespace gru {
namespace {
class DeviceSink final : public AudioSink {
public:
    ~DeviceSink() override { if (open_) ma_device_uninit(&dev_); }
    bool open(int rate, int channels) {
        ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32; cfg.playback.channels = channels; cfg.sampleRate = rate;
        cfg.dataCallback = [](ma_device* d, void* out, const void*, ma_uint32 frames) { static_cast<DeviceSink*>(d->pUserData)->fill(static_cast<float*>(out), frames); };
        cfg.pUserData = this; rate_ = rate; channels_ = channels;
        if (ma_device_init(nullptr, &cfg, &dev_) != MA_SUCCESS) return false;
        open_ = true; return ma_device_start(&dev_) == MA_SUCCESS;
    }
    void write(const void* pcm, size_t frames, int channels, bool is_float, int) override {
        if (channels != channels_) return;
        std::lock_guard<std::mutex> lock(mu_);
        size_t n = frames * channels, old = queue_.size();
        if (old > size_t(rate_) * channels_ / 5) return;   // more than 200 ms queued: drop rather than fall further behind
        queue_.resize(old + n);
        if (is_float) std::memcpy(&queue_[old], pcm, n * 4);
        else { auto* s = static_cast<const int16_t*>(pcm); for (size_t i = 0; i < n; i++) queue_[old + i] = s[i] / 32768.0f; }
    }
private:
    void fill(float* out, ma_uint32 frames) {
        std::lock_guard<std::mutex> lock(mu_);
        size_t want = size_t(frames) * channels_, have = std::min(want, queue_.size());
        std::memcpy(out, queue_.data(), have * 4); std::fill(out + have, out + want, 0.0f);
        queue_.erase(queue_.begin(), queue_.begin() + have);
    }
    ma_device dev_{}; bool open_ = false; int rate_ = 48000, channels_ = 2; std::mutex mu_; std::vector<float> queue_;
};
}  // namespace

std::shared_ptr<AudioSink> make_device_sink() {
    auto s = std::make_shared<DeviceSink>();
    if (!s->open(48000, 2)) return nullptr;
    return s;
}
}  // namespace gru
