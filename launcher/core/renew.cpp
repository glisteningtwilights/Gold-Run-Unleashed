#include "renew.h"
#include <cstring>
#include <stdexcept>

namespace gru_launcher {
namespace {
// What the objects are made of, one after another: 1 2 4 numbers of so many bytes; a: up to the next multiple of 4; P: a link; (): a list; A C G M: a curve, a value that may be one, colours over time, a colour that may be those;
// r: the start of everything that is drawn; e: some switches, the last of which became a number of its own (whose speed counts: its own); <>: new since then, in hexadecimal.
const char* plan(int type) {
    switch (type) {
        case kSparks: return "4444444eCa4aP441aCCMCCCCCC4<00000000>4<000000000000000000000000>11aC1a4444444444444444444444CPPPPP111aP444111a444444C444C1aCC4a(4C444)a1aCCC1a1aCCC1a1aM1a444CC444444444(P)a441aCCCCCCCCCCC1a1a4C1aC441aCCC11a1aC44(P)a1aCCCC1111a4C1aCCC1a41a4444CCCC1aCCC1aCCC441a1aCCC1a441aM441a444111a(P)aCCC4444444111a1a444444(P)a1a(P444)a1a4P1111CC41a44C44<0000803f0000803f>4411111111aMCM1a44MCCCC44MCCCC";
        case kSparksDrawn: return "r2s444444444444444s11111a(1)a<00000000><0400000000010304>PPPP<0000803f0000803f0000803f0000803f>4";
        case kTrail: return "r44AG4444<0000803f0000803f>41a4<00000000>11<00>";
        case kSkinned: return "r411aP(P)aa(4)aP4444441a";
        case kMotion: return "1aP(P)a411a<00000000>4";
        default: return nullptr;
    }
}
struct Work {
    const uint8_t* p; size_t n, at = 12; Renewed out = {}; bool sorted = false;
    void copy(size_t k) { if (at + k > n) throw std::runtime_error("short"); out.data.insert(out.data.end(), p + at, p + at + k); at += k; }
    void align() { at = (at + 3) / 4 * 4; while (out.data.size() % 4) out.data.push_back(0); }
    uint32_t number() const { uint32_t v; if (at + 4 > n) throw std::runtime_error("short"); std::memcpy(&v, p + at, 4); return v; }
    void put(uint32_t v) { for (int i = 0; i < 4; i++) out.data.push_back(uint8_t(v >> 8 * i)); }
    void curve() { const uint32_t keys = number(); if (keys > 1000) throw std::runtime_error("keys"); copy(4 + keys * 28 + 12); }
    void colours() { if (!out.colours) out.colours = out.data.size(); copy(160); const uint32_t mode = number(); at += 4; out.data.push_back(uint8_t(mode)); out.data.push_back(0xff); copy(2); align(); }
    void run(const char* s, const char* end) {
        for (; s < end; s++) switch (*s) {
            case '1': copy(1); break; case '2': copy(2); break; case '4': copy(4); break; case 'a': align(); break;
            case 'P': out.links.push_back({uint32_t(out.data.size()), uint32_t(at)}); copy(12); break;
            case 'A': curve(); break; case 'C': copy(2); align(); copy(8); curve(); curve(); break;
            case 'G': colours(); break; case 'M': copy(2); align(); copy(32); colours(); colours(); break;
            case 'e': { if (at + 6 > n) throw std::runtime_error("short"); put(0); copy(5); at++; align(); break; }
            case 's': { if (at + 2 > n) throw std::runtime_error("short"); if (!sorted) { out.data.push_back(0); copy(1); at++; sorted = true; } else { const uint8_t own = p[at++]; copy(5); align(); out.data.push_back(own); align(); s += 6; } break; }   // the way of sorting got shorter; which data the corners have moved behind the other switches
            case 'r': copy(4); out.data.push_back(0); copy(5); out.data.push_back(0); out.data.push_back(1); out.data.push_back(1); align(); { static const std::string rest = "442244444444(P)a22PPPa422a"; run(rest.data(), rest.data() + rest.size()); } break;
            case '(': { const char* close = s; while (*close != ')') close++; const uint32_t k = number(); if (k > 10000) throw std::runtime_error("list"); copy(4); for (uint32_t i = 0; i < k; i++) run(s + 1, close); s = close; break; }
            case '<': for (s++; *s != '>'; s += 2) out.data.push_back(uint8_t(std::stoi(std::string(s, 2), nullptr, 16))); break;
            default: throw std::runtime_error("plan"); }
    }
};
}  // namespace

Renewed renew(int type, const uint8_t* object, size_t size) {
    const char* s = plan(type); if (!s) return {};
    try { Work w{object, size}; w.run(s, s + std::strlen(s)); return w.at + 4 > size && w.at <= size + 3 ? w.out : Renewed{}; } catch (const std::runtime_error&) { return {}; }
}

Renewed renew_script(const std::string& kind, const uint8_t* object, size_t size, std::string& kind_now) {
    Renewed o; kind_now = kind; const size_t from = 28; if (size < from + 4) return {};
    auto number = [&](size_t at) { int32_t v = -1; if (at + 4 <= size) std::memcpy(&v, object + at, 4); return v; };
    auto copy = [&](size_t at, size_t n) { n = std::min(n, size - std::min(size, at)); o.data.insert(o.data.end(), object + at, object + at + n); }; auto zeros = [&](size_t n) { o.data.insert(o.data.end(), n * 4, 0); };
    auto text = [&](size_t at, std::string& s) { const int32_t n = number(at); if (n < 0 || n > 200 || at + 4 + size_t(n) > size) return size_t(0); s.assign(object + at + 4, object + at + 4 + n); for (char c : s) if (c < 32 || c > 126) return size_t(0); return at + 4 + size_t(n + 3) / 4 * 4; };
    auto link = [&](size_t at) { o.links.push_back({uint32_t(o.data.size()), uint32_t(at)}); copy(at, 12); };
    if (kind == "AnimationStateMachine") {   // each clip may be kept loaded or not now; the layers forgot where the editor showed them
        kind_now += "Old"; static const uint32_t alone[5] = {1, 0, 0, 1, 1}; struct { int32_t a[4] = {1, 0, 0, 0}; float b[5] = {1, 1, 1, 1, 1}; } layer; const size_t mark = sizeof layer; std::string path, id;
        for (size_t i = from; i < size;) {
            if (i >= 48 && i + 4 <= size) if (const size_t a = text(i, path)) if (const size_t b = text(a, id)) if ((id.size() == 32 && id.find_first_not_of("0123456789abcdef") == std::string::npos) || (id.empty() && path.empty() && !std::memcmp(object + i - 20, alone, 20))) { copy(i, b - i); zeros(1); i = b; continue; }
            if (i + mark <= size && !std::memcmp(object + i, &layer, mark) && o.data.size() > 8) { o.data.resize(o.data.size() - 8); copy(i, mark); i += mark; continue; }
            if (i + 36 == size) { link(i); i += 12; continue; }   // what plays the clips
            copy(i, 4); i += 4; }
        return o; }
    if (kind == "BaseAnimationEvents") { copy(from, size - from); return o; }
    size_t at = from; if (kind == "CartController" || kind == "SurfboardController") {
        std::string where; copy(at, 4); link(32); at = text(44, where); if (!at) return {}; copy(44, at - 44); const int32_t effects = number(at); if (effects < 0 || effects > 9) return {}; copy(at, 4); at += 4; for (int i = 0; i < effects; i++, at += 12) link(at);
        copy(at, 16); at += 16; zeros(3); if (kind == "CartController") zeros(13); }   // besides a model that bends there can be a plain one; what one rides on can have several looks
    else if (kind == "CartParticleSystemController") { copy(at, 4); link(32); at = 44; copy(at, 36); at += 36; }
    else if (kind == "SurfboardParticleSystemController") { copy(at, 4); for (at = 32; at < 92; at += 12) link(at); copy(at, 4); at += 4; }
    else return {};
    if ((size - at) % 12) return {};
    for (; at + 12 <= size; at += 12) link(at);
    return o;
}
}  // namespace gru_launcher
