// AAudio stand-in: FMOD (the game's audio engine) opens an output stream and pulls PCM through a data callback.
// The callback is run on the guest side from audio_pump(), once per frame, for the virtual time that has elapsed.
#include <cstdio>
#include "gru/audio.h"
#include "gru/machine.h"
#include <cstring>
#include <map>
#include <vector>

namespace gru {
namespace {
enum { kOk = 0, kOpen = 2, kStarted = 4, kStopped = 10, kClosed = 12 };
struct Config { int rate = 48000, channels = 2, format = 1, frames = 0, perf = 10; uint64_t data_cb = 0, data_user = 0; };
struct Stream { Config c; int state = kOpen; uint64_t handle = 0, buffer = 0; int64_t last_ns = -1; double owed = 0; };

std::map<uint64_t, Config> g_builders;
std::map<uint64_t, Stream> g_streams;
uint64_t g_next = 0x7A000000;
int g_thread = -1;
std::shared_ptr<AudioSink> g_sink;

Stream* stream(uint64_t h) { auto it = g_streams.find(h); return it == g_streams.end() ? nullptr : &it->second; }
int bytes_per_sample(int format) { return format == 2 ? 4 : 2; }   // AAUDIO_FORMAT_PCM_FLOAT = 2, PCM_I16 = 1
}  // namespace

void set_audio_sink(std::shared_ptr<AudioSink> sink) { g_sink = std::move(sink); }

void install_aaudio_shims(Machine& M) {
    auto S = [&M](const char* name, Machine::Shim fn) { M.add_shim(name, std::move(fn)); };
    S("AAudio_createStreamBuilder", [](Machine& m, const uint64_t* a) { uint64_t h = g_next += 16; g_builders[h] = Config{}; m.mem().write<uint64_t>(a[0], h); return uint64_t(kOk); });
    S("AAudioStreamBuilder_delete", [](Machine&, const uint64_t* a) { g_builders.erase(a[0]); return uint64_t(kOk); });
    auto setter = [&](const char* name, void (*fn)(Config&, uint64_t)) {
        S(name, [fn](Machine&, const uint64_t* a) { auto it = g_builders.find(a[0]); if (it != g_builders.end()) fn(it->second, a[1]); return uint64_t(0); }); };
    setter("AAudioStreamBuilder_setSampleRate", [](Config& c, uint64_t v) { if (int32_t(v) > 0) c.rate = int32_t(v); });
    setter("AAudioStreamBuilder_setChannelCount", [](Config& c, uint64_t v) { if (int32_t(v) > 0) c.channels = int32_t(v); });
    setter("AAudioStreamBuilder_setFormat", [](Config& c, uint64_t v) { if (int32_t(v) == 1 || int32_t(v) == 2) c.format = int32_t(v); });
    setter("AAudioStreamBuilder_setFramesPerDataCallback", [](Config& c, uint64_t v) { if (int32_t(v) > 0) c.frames = int32_t(v); });
    setter("AAudioStreamBuilder_setPerformanceMode", [](Config& c, uint64_t v) { c.perf = int32_t(v); });
    for (const char* n : {"AAudioStreamBuilder_setSharingMode", "AAudioStreamBuilder_setSessionId", "AAudioStreamBuilder_setDirection", "AAudioStreamBuilder_setDeviceId", "AAudioStreamBuilder_setBufferCapacityInFrames"})
        S(n, [](Machine&, const uint64_t*) { return uint64_t(0); });
    S("AAudioStreamBuilder_setErrorCallback", [](Machine&, const uint64_t*) { return uint64_t(0); });
    S("AAudioStreamBuilder_setDataCallback", [](Machine&, const uint64_t* a) { auto it = g_builders.find(a[0]); if (it != g_builders.end()) { it->second.data_cb = a[1]; it->second.data_user = a[2]; } return uint64_t(0); });
    S("AAudioStreamBuilder_openStream", [](Machine& m, const uint64_t* a) {
        auto it = g_builders.find(a[0]); if (it == g_builders.end()) return uint64_t(uint32_t(-899));   // AAUDIO_ERROR_NULL
        Stream s; s.c = it->second; if (!s.c.frames) s.c.frames = 480; s.handle = g_next += 16; s.buffer = m.alloc(size_t(s.c.frames) * s.c.channels * bytes_per_sample(s.c.format) + 64);
        std::fprintf(stderr, "[audio] stream: %d Hz, %d channels, %s, %d frames per callback\n", s.c.rate, s.c.channels, s.c.format == 2 ? "float" : "16-bit", s.c.frames);
        g_streams[s.handle] = s; m.mem().write<uint64_t>(a[1], s.handle); return uint64_t(kOk); });
    S("AAudioStream_close", [](Machine&, const uint64_t* a) { g_streams.erase(a[0]); return uint64_t(kOk); });
    S("AAudioStream_requestStart", [](Machine&, const uint64_t* a) { if (auto* s = stream(a[0])) { s->state = kStarted; s->last_ns = -1; s->owed = 0; } return uint64_t(kOk); });
    for (const char* n : {"AAudioStream_requestStop", "AAudioStream_requestPause", "AAudioStream_requestFlush"})
        S(n, [](Machine&, const uint64_t* a) { if (auto* s = stream(a[0])) s->state = kStopped; return uint64_t(kOk); });
    S("AAudioStream_getState", [](Machine&, const uint64_t* a) { auto* s = stream(a[0]); return uint64_t(s ? s->state : kClosed); });
    S("AAudioStream_waitForStateChange", [](Machine& m, const uint64_t* a) { auto* s = stream(a[0]); if (a[2]) m.mem().write<int32_t>(a[2], s ? s->state : kClosed); return uint64_t(kOk); });
    auto getter = [&](const char* name, int (*fn)(const Stream&)) { S(name, [fn](Machine&, const uint64_t* a) { auto* s = stream(a[0]); return uint64_t(uint32_t(s ? fn(*s) : 0)); }); };
    getter("AAudioStream_getSampleRate", [](const Stream& s) { return s.c.rate; });
    getter("AAudioStream_getChannelCount", [](const Stream& s) { return s.c.channels; });
    getter("AAudioStream_getFormat", [](const Stream& s) { return s.c.format; });
    getter("AAudioStream_getFramesPerDataCallback", [](const Stream& s) { return s.c.frames; });
    getter("AAudioStream_getFramesPerBurst", [](const Stream& s) { return s.c.frames; });
    getter("AAudioStream_getBufferSizeInFrames", [](const Stream& s) { return s.c.frames * 2; });
    getter("AAudioStream_getBufferCapacityInFrames", [](const Stream& s) { return s.c.frames * 4; });
    getter("AAudioStream_setBufferSizeInFrames", [](const Stream& s) { return s.c.frames * 2; });
    getter("AAudioStream_getDeviceId", [](const Stream&) { return 1; });
    getter("AAudioStream_getSessionId", [](const Stream&) { return 1; });
    getter("AAudioStream_getXRunCount", [](const Stream&) { return 0; });
    getter("AAudioStream_isMMapUsed", [](const Stream&) { return 0; });
}

void audio_pump(Machine& M, int64_t now_ns) {
    for (auto& [h, s] : g_streams) {
        if (s.state != kStarted || !s.c.data_cb) continue;
        if (s.last_ns < 0) { s.last_ns = now_ns; continue; }
        s.owed += double(now_ns - s.last_ns) * 1e-9 * s.c.rate; s.last_ns = now_ns;
        if (g_thread < 0) g_thread = M.create_parked_thread();
        for (int guard = 0; s.owed >= s.c.frames && guard < 64; guard++, s.owed -= s.c.frames) {
            M.call_on_thread(g_thread, s.c.data_cb, {s.handle, s.c.data_user, s.buffer, uint64_t(s.c.frames)});
            if (g_sink) {
                std::vector<uint8_t> pcm(size_t(s.c.frames) * s.c.channels * bytes_per_sample(s.c.format));
                if (auto p = M.mem().ptr(s.buffer, pcm.size())) std::memcpy(pcm.data(), p, pcm.size()); g_sink->write(pcm.data(), s.c.frames, s.c.channels, s.c.format == 2, s.c.rate);
            }
        }
        if (s.owed > s.c.frames * 64) s.owed = 0;
    }
}
}  // namespace gru
