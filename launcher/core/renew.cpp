#include "renew.h"
#include <cstring>
#include <stdexcept>

namespace gru_launcher {
namespace {
// What the objects are made of, one after another: 1 2 4 numbers of so many bytes; a: up to the next multiple of 4; P: a link; (): a list; A C G M: a curve, a value that may be one, colours over time, a colour that may be those;
// r: the start of everything that is drawn; e: some switches, the last of which became a number of its own (whose speed counts: its own); <>: new since then, in hexadecimal.
// Only in what is from 2021: U: the switches of s without the way of sorting. Only in what is from before 2020: 6: six links that became a list; T: the same with five numbers behind them that stand in front now; X: a number that can be a curve now; L: something new that is off.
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
// Particles of 2018 and 2019 are the same but for a few places.
std::string plan_of(int type, int engine) {
    const char* s = plan(type); std::string p = s ? s : ""; if (engine >= 2021 && type == kSparksDrawn) return engine >= 2022 ? "r21144444444444444411111a1a(1)a1a(1)aPPPP44444" : "r211444444444444444U(1)a<00000000><0400000000010304>PPPP44444"; if (engine >= 2022 && type == kTrail) return "r44AG44444441a44111";
    if (type != kSparks || engine == 2020 || p.empty()) return p; auto swap = [&](const std::string& now, const std::string& then) { const size_t i = p.find(now); if (i == std::string::npos) p.clear(); else p.replace(i, now.size(), then); };
    if (engine >= 2021) { swap("4444444e", "4444444411111a"); swap("4<00000000>4<000000000000000000000000>11a", engine >= 2022 ? "44444411a" : "4<00000000>444411a"); if (engine >= 2022) swap("<0000803f0000803f>", "44"); return p; }
    swap("4C1aC441aCCC11a1aC44(P)", engine == 2018 ? "4CL1aCCC11a1aX44(P)" : "4CL1aCCC11a1aC44(P)"); swap("111a(P)aCCC4444444111a1a444444(P)a1a(P444)", "111a6CCC4444444111a1aT1a(P444)"); return p;
}
struct Work {
    const uint8_t* p; size_t n, at = 12; int engine = 2020; Renewed out = {}; bool sorted = false;
    void copy(size_t k) { if (at + k > n) throw std::runtime_error("short"); out.data.insert(out.data.end(), p + at, p + at + k); at += k; }
    void align() { at = (at + 3) / 4 * 4; while (out.data.size() % 4) out.data.push_back(0); }
    uint32_t number() const { uint32_t v; if (at + 4 > n) throw std::runtime_error("short"); std::memcpy(&v, p + at, 4); return v; }
    void put(uint32_t v) { for (int i = 0; i < 4; i++) out.data.push_back(uint8_t(v >> 8 * i)); }
    void curve() { const uint32_t keys = number(); if (keys > 1000) throw std::runtime_error("keys"); copy(4 + keys * 28 + 12); }
    void number_as_curve(float v) { uint32_t x; std::memcpy(&x, &v, 4); put(0); put(x); put(x); for (int i = 0; i < 2; i++) for (uint32_t k : {0u, 2u, 2u, 4u}) put(k); }
    void list(const std::vector<size_t>& from) { put(uint32_t(from.size())); for (size_t i : from) { out.links.push_back({uint32_t(out.data.size()), uint32_t(i)}); out.data.insert(out.data.end(), p + i, p + i + 12); } }
    std::vector<size_t> six() { std::vector<size_t> found; for (int i = 0; i < 6; i++, at += 12) { int64_t id; if (at + 12 > n) throw std::runtime_error("short"); std::memcpy(&id, p + at + 4, 8); if (id) found.push_back(at); } return found; }
    void colours() { if (!out.colours) out.colours = out.data.size(); copy(160); if (engine >= 2022) { copy(4); return; } const uint32_t mode = number(); at += 4; out.data.push_back(uint8_t(mode)); out.data.push_back(0xff); copy(2); align(); }
    void run(const char* s, const char* end) {
        for (; s < end; s++) switch (*s) {
            case '1': copy(1); break; case '2': copy(2); break; case '4': copy(4); break; case 'a': align(); break;
            case 'P': out.links.push_back({uint32_t(out.data.size()), uint32_t(at)}); copy(12); break;
            case 'A': curve(); break; case 'C': copy(2); align(); copy(8); curve(); curve(); break;
            case 'G': colours(); break; case 'M': copy(2); align(); copy(32); colours(); colours(); break;
            case '6': list(six()); break; case 'T': { const auto links = six(); copy(16); put(0); copy(4); list(links); break; }
            case 'X': { float v; const uint32_t x = number(); std::memcpy(&v, &x, 4); at += 4; number_as_curve(v); break; } case 'L': put(0); number_as_curve(1); put(0); put(0x3f800000); break;
            case 'e': { if (at + 6 > n) throw std::runtime_error("short"); put(0); copy(5); at++; align(); break; }
            case 's': { if (at + 2 > n) throw std::runtime_error("short"); if (!sorted) { out.data.push_back(0); copy(1); at++; sorted = true; } else { const uint8_t own = p[at++]; if (engine >= 2020) copy(5); else { copy(3); out.data.push_back(0); out.data.push_back(1); } align(); out.data.push_back(own); align(); s += 6; } break; }   // the way of sorting got shorter; which data the corners have moved behind the other switches
            case 'U': { if (at + 1 > n) throw std::runtime_error("short"); const uint8_t own = p[at++]; copy(5); align(); out.data.push_back(own); align(); break; }
            case 'r': if (engine >= 2021) copy(10); else { copy(4); out.data.push_back(0); copy(5); } out.data.push_back(0); out.data.push_back(1); out.data.push_back(1); align(); { static const std::string rest = "442244444444(P)a22PPPa422a"; run(rest.data(), rest.data() + rest.size()); } break;
            case '(': { const char* close = s; while (*close != ')') close++; const uint32_t k = number(); if (k > 10000) throw std::runtime_error("list"); copy(4); for (uint32_t i = 0; i < k; i++) run(s + 1, close); s = close; break; }
            case '<': for (s++; *s != '>'; s += 2) out.data.push_back(uint8_t(std::stoi(std::string(s, 2), nullptr, 16))); break;
            default: throw std::runtime_error("plan"); }
    }
};
}  // namespace

Renewed renew(int type, const uint8_t* object, size_t size, int engine) {
    const std::string s = plan_of(type, engine); if (s.empty()) return {};
    try { Work w{object, size}; w.engine = engine; w.run(s.data(), s.data() + s.size()); return w.at + 4 > size && w.at <= size + 3 ? w.out : Renewed{}; } catch (const std::runtime_error&) { return {}; }
}

Renewed renew_script(const std::string& kind, const uint8_t* object, size_t size, std::string& kind_now) {
    Renewed o; kind_now = kind; const size_t from = 28; if (size < from + 4) return {};
    auto number = [&](size_t at) { int32_t v = -1; if (at + 4 <= size) std::memcpy(&v, object + at, 4); return v; };
    auto copy = [&](size_t at, size_t n) { n = std::min(n, size - std::min(size, at)); o.data.insert(o.data.end(), object + at, object + at + n); }; auto zeros = [&](size_t n) { o.data.insert(o.data.end(), n * 4, 0); };
    auto text = [&](size_t at, std::string& s) { const int32_t n = number(at); if (n < 0 || n > 200 || at + 4 + size_t(n) > size) return size_t(0); s.assign(object + at + 4, object + at + 4 + n); for (char c : s) if (c < 32 || c > 126) return size_t(0); return at + 4 + size_t(n + 3) / 4 * 4; };
    auto link = [&](size_t at) { o.links.push_back({uint32_t(o.data.size()), uint32_t(at)}); copy(at, 12); };
    if (kind == "AnimationStateMachine") {   // each clip may be kept loaded or not now; the layers forgot where the editor showed them
        kind_now += "Old"; static const uint32_t alone[5] = {1, 0, 0, 1, 1}; struct { int32_t a[4] = {1, 0, 0, 0}; float b[5] = {1, 1, 1, 1, 1}; } layer; const size_t mark = sizeof layer; std::string path, id;
        bool had = false; for (size_t i = 48; i + 28 <= size; i += 4) had |= !std::memcmp(object + i - 20, alone, 20) && !number(i) && !number(i + 4) && !number(i + 8) && !number(i + 12) && number(i + 16) > 0 && number(i + 16) < 20;   // early in 2019 a clip had that already: seen from one that is empty, behind which stand an empty list and a curve
        for (size_t i = from; i < size;) {
            if (i >= 48 && i + 4 <= size) if (const size_t a = text(i, path)) if (const size_t b = text(a, id)) if ((id.size() == 32 && id.find_first_not_of("0123456789abcdef") == std::string::npos) || (id.empty() && path.empty() && !std::memcmp(object + i - 20, alone, 20))) { copy(i, b - i); zeros(1); i = had ? b + 4 : b; continue; }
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
