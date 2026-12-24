#include "older.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace gru_launcher {
namespace {
const std::string kThings = "Outfit7.TalkingTomGoldRun.Runner.Placeables", kCurves = "Outfit7.Graphics.Curves", kCode = "Outfit7.TalkingTomGoldRun";
constexpr size_t kName = 28;   // in a script object
struct Reader {   // numbers and texts one after another; says so when it runs out
    const uint8_t* p; size_t n, at = 0; bool ok = true;
    template <class T> T take() { T v{}; if (at + sizeof v > n) { ok = false; return v; } std::memcpy(&v, p + at, sizeof v); at += sizeof v; return v; }
    std::string text() { const uint32_t k = take<uint32_t>(); if (!ok || k > 300 || at + k > n) { ok = false; return ""; } std::string s(reinterpret_cast<const char*>(p + at), k); at += (size_t(k) + 3) / 4 * 4; return s; }
    void skip(size_t k) { if (k > n - std::min(at, n)) ok = false; else at += k; }
    uint32_t count(uint32_t most) { const uint32_t k = take<uint32_t>(); if (k > most) ok = false; return ok ? k : 0; }
    void copy(Bytes& to, size_t k) { const size_t from = at; skip(k); if (ok) to.insert(to.end(), p + from, p + at); }
    void copy_rest(Bytes& to) { if (at <= n) copy(to, n - at); }
};
template <class T> void put(Bytes& b, T v) { const auto* p = reinterpret_cast<const uint8_t*>(&v); b.insert(b.end(), p, p + sizeof v); }
void put_text(Bytes& b, const std::string& s) { put(b, uint32_t(s.size())); b.insert(b.end(), s.begin(), s.end()); while (b.size() % 4) b.push_back(0); }
bool ends(const std::string& s, const std::string& with) { return s.size() >= with.size() && s.compare(s.size() - with.size(), with.size(), with) == 0; }
void blank(Bytes& b, size_t n) { b.insert(b.end(), n, 0); }

// What stands behind the part that all scripts of things in a run share: r a reference, a a sound (which got a switch at its end), n a number, x a switch that is gone; then the rest as it is.
const std::map<std::string, std::string> kScripts = {{"Obstacle", ""}, {"DuckObstacle", ""}, {"ObstacleWithLights", "raa"}, {"RedCar", "raa"}, {"Ramp", "a"}, {"BananaPeel", "a"}, {"Tunnel", "x"}, {"Pickup", "na"}};
bool scenery(const std::string& kind) { return kind.compare(0, 4, "Prop") == 0 || ends(kind, "Prop"); }
bool thing(Reader& r, const std::string& kind, Bytes& o) {
    const auto more = kScripts.find(kind); if (!scenery(kind) && more == kScripts.end()) return false;
    r.copy(o, kName); if (!r.text().empty()) return false; put(o, uint32_t(0)); r.copy(o, 8);   // which prefab, and how many are kept ready
    r.skip(size_t(r.count(500)) * 12); for (uint32_t i = r.count(500); i--;) { r.text(); r.skip(24); } blank(o, 12); r.copy(o, 12);   // things on it that move and things that come with it (none in what is used here), and later also additions; its size
    if (scenery(kind)) { r.copy_rest(o); while (o.size() % 4) o.push_back(0); return r.ok; }
    for (int i = 0; i < 4; i++) { const uint32_t n = r.count(500); put(o, n); r.copy(o, size_t(n) * 12); } r.copy(o, 4);   // what one runs into, where that is, what is drawn, shadows; for which mission it counts
    for (char c : more->second) if (c == 'r') r.copy(o, 12); else if (c == 'n') r.copy(o, 4); else if (c == 'x') r.skip(4); else { r.copy(o, 40); blank(o, 4); }
    r.copy_rest(o); while (o.size() % 4) o.push_back(0); return r.ok;
}

struct File {
    const Bytes& bytes; std::map<int64_t, const UnityObject*> by; const std::map<int64_t, std::string>& classes;
    Reader read(int64_t id) const { const auto o = by.find(id); return o == by.end() ? Reader{nullptr, 0} : Reader{bytes.data() + o->second->start, o->second->size}; }
    std::string kind(int64_t id) const { const auto c = classes.find(id); return c == classes.end() ? "" : c->second; }
    static int64_t here(Reader& r) { const int32_t where = r.take<int32_t>(); const int64_t id = r.take<int64_t>(); if (where || !id) r.ok = false; return id; }   // a reference within the file
    bool place(int64_t id, Bytes& o, Reader& r) const { r = read(id); r.skip(kName); r.text(); r.copy(o, 24); put(o, int32_t(0)); return r.ok; }   // which prefab, its group and where; whether it is the boss's
    // One thing in a piece, which was an object of its own.
    bool entry(int64_t id, Bytes& o) const {
        std::string k = kind(id); if (!ends(k, "Proxy")) return false; put_text(o, k + "Reference"); put_text(o, kThings); put_text(o, kCode); k.resize(k.size() - 5);
        Reader r{nullptr, 0}; if (!place(id, o, r)) return false;
        if (k == "DriveInObstacle" || k == "SpawnPoint" || k == "BoatObstacle" || k == "MovingObstacle" || k == "TimedTriggeredObstacle") { const uint32_t n = r.count(1000); put(o, n); for (uint32_t i = 0; i < n; i++) { Reader x{nullptr, 0}; if (!place(here(r), o, x)) return false; } }
        else if (k != "Prop" && k != "Obstacle" && k != "Pickup" && k != "MissionItemSpawnPoint" && k != "BananaPeel" && k != "Hole" && k != "Checkpoint" && k != "RunnerTrigger" && k != "SpeedBooster" && k != "HoleFace" && k != "PlaceableObject" && k != "PropShark" && k != "PropShip") return false;
        r.copy_rest(o); while (o.size() % 4) o.push_back(0); return r.ok; }
    bool piece(int64_t id, Bytes& o, bool sound = false) const {   // sound: whether it says what one hears there
        Reader r = read(id); r.copy(o, kName); put_text(o, r.text()); std::vector<int64_t> things, lines; for (uint32_t i = r.count(5000); i--;) things.push_back(here(r)); if (sound) r.skip(44);
        put(o, uint32_t(things.size())); for (size_t i = 0; i < things.size(); i++) put(o, int32_t(i)); blank(o, 12); put(o, 1.0f); put(o, 1.0f); blank(o, 24);   // a sound when one enters it: none
        const uint32_t lanes = r.count(9); put(o, lanes); for (uint32_t k = 0; k < lanes; k++) { r.copy(o, 12); const uint32_t n = r.count(9); put(o, n); for (uint32_t i = 0; i < n; i++) { put(o, int32_t(things.size() + lines.size())); lines.push_back(here(r)); } }
        const uint32_t gaps = r.count(100); put(o, gaps); for (uint32_t k = 0; k < gaps; k++) { const uint32_t n = r.count(5000); put(o, n); r.copy(o, size_t(n) * 8); } const uint32_t next = r.count(1000); put(o, next); r.copy(o, size_t(next) * 12);
        put(o, int32_t(1)); for (int64_t t : things) if (!entry(t, o)) return false;
        for (int64_t l : lines) { Reader x = read(l); if (kind(l) != "LinearCurve") return false; x.skip(kName); x.text(); put_text(o, "LinearCurveReference"); put_text(o, kCurves); put_text(o, kCode); x.copy(o, 24); if (!x.ok) return false; }
        put_text(o, "Terminus"); put_text(o, "UnityEngine.DMAT"); put_text(o, "FAKE_ASM"); return r.ok && !things.empty(); }
};
}  // namespace

namespace {
// How much stands behind the part that everything one can run into shares. The game reads past the end if there is less.
const std::map<std::string, size_t> kBehind = {{"Obstacle", 0}, {"DuckObstacle", 0}, {"ObstacleWithLights", 104}, {"RedCar", 104}, {"Girder", 160}, {"Ramp", 44}, {"JumpRamp", 44}, {"CorkscrewRamp", 56}, {"HalfPipe", 52}, {"FullPipe", 8}, {"Hole", 16}, {"LavaHole", 16}, {"BananaPeel", 44}, {"Tunnel", 16}, {"RunnerTrigger", 48}, {"SpeedBooster", 48}, {"WaterStream", 44},
    {"RollingObstacle", 60}, {"RollingSnowball", 60}, {"Bird", 56}, {"FishFlockObstacle", 52}, {"PressurePlate", 84}, {"AudioTrigger", 60}, {"TruckPlaneObstacle", 56}, {"TruckPlaneBomb", 204}};
bool shared(Reader& r) { r.skip(kName); r.text(); r.skip(8); r.skip(size_t(r.count(500)) * 12); for (uint32_t i = r.count(500); i--;) { r.text(); r.skip(24); } r.skip(size_t(r.count(500)) * 12); r.skip(12); for (int i = 0; i < 4; i++) r.skip(size_t(r.count(500)) * 12); r.skip(4); return r.ok; }
// 2018 and 2019: nearly everything is as in 2023 already.
Older from_2018(const Bytes& file, const UnityFile& f, const ClassOf& class_of) {
    Older o; o.bytes = file; o.f = f; std::map<int64_t, const UnityObject*> by; for (auto& x : f.objects) by[x.id] = &x; std::map<std::pair<int32_t, int64_t>, std::string> names;
    for (auto& x : f.objects) if (x.type == 114) { Reader r{file.data() + x.start, x.size, 16}; const int32_t where = r.take<int32_t>(); const int64_t id = r.take<int64_t>(); if (!r.ok || where < 0 || size_t(where) > f.others.size()) continue; auto n = names.find({where, id}); if (n == names.end()) n = names.emplace(std::make_pair(where, id), class_of(where ? f.others[size_t(where) - 1] : "", id)).first; o.classes[x.id] = n->second; }
    const File all{file, std::move(by), o.classes};
    for (size_t i = 0; i < f.objects.size(); i++) {
        const UnityObject& x = f.objects[i]; Reader r{file.data() + x.start, x.size}; Bytes b; bool good = false; const auto kind = o.classes.find(x.id);
        if (x.type == 23 || x.type == 96 || x.type == 137 || x.type == 199) { r.copy(b, 20); blank(b, 4); r.copy_rest(b); good = r.ok; }   // anything drawn: two switches more
        else if (x.type == 21) { r.copy_rest(b); while (b.size() % 4) b.push_back(0); blank(b, 4); good = r.ok; }                          // one empty list more
        else if (kind != o.classes.end() && kind->second == "LevelBlockWithLane") good = all.piece(x.id, b, true);
        else if (kind != o.classes.end() && kind->second == "WorldConfig") { r.copy(b, kName); for (int k = 0; k < 2; k++) put_text(b, r.text());   // without the text and the picture that once announced it, which the first ones of 2019 did not have either
            Reader music = r; music.skip(4); const auto next = o.classes.find(music.take<int64_t>()); if (next == o.classes.end() || next->second != "WorldMusicData") { r.text(); r.skip(12); } r.copy_rest(b); good = r.ok; }
        else if (const auto behind = kind == o.classes.end() ? kBehind.end() : kBehind.find(kind->second); behind != kBehind.end()) {
            Reader a = r; const bool ok = shared(a); const size_t rest = ok ? (x.size - a.at + 3) / 4 * 4 : 0;
            if (ok && kind->second == "Girder" && rest == 56) { r.copy(b, a.at); blank(b, 12); for (int k = 0; k < 2; k++) { blank(b, 12); put(b, 1.0f); put(b, 1.0f); blank(b, 24); } put(b, 6.0f); r.copy_rest(b); while (b.size() % 4) b.push_back(0); good = r.ok; }   // in 2019 they had no lights and no horn, and no sound when one passes them
            else if (ok && kind->second == "CorkscrewRamp" && rest == 44) { r.copy(b, a.at); put(b, 14.0f); put(b, 24.0f); put(b, 7.0f); r.copy_rest(b); while (b.size() % 4) b.push_back(0); good = r.ok; }   // its shape was not written down
            else if (!ok || rest != behind->second) o.odd.insert(x.id); }
        if (!good) continue; UnityObject& y = o.f.objects[i]; while (o.bytes.size() % 16) o.bytes.push_back(0); y.start = o.bytes.size(); y.size = uint32_t(b.size()); o.bytes.insert(o.bytes.end(), b.begin(), b.end()); }
    return o;
}
// 2025: laid out as today, which is further than everything else goes, so this goes back: things say first how they look for events and what is drawn, and a world's stages can have an air of their own.
struct Newer {
    const PrefabAt& prefab_at;
    static void list(Reader& r, Bytes& o, size_t each) { const uint32_t n = r.count(5000); put(o, n); r.copy(o, size_t(n) * each); }
    static bool thing(Reader& r, const std::string& kind, Bytes& o) {
        const bool scenery_ = scenery(kind); if (!scenery_ && !kBehind.count(kind)) return false; r.copy(o, kName); if (!r.text().empty()) return false; put(o, uint32_t(0)); r.copy(o, 4); put(o, uint32_t(1));
        for (uint32_t i = r.count(50); i--;) { r.skip(4); r.text(); r.text(); r.skip(16); for (int k = 0; k < 2; k++) r.skip(size_t(r.count(500)) * 12); } Bytes drawn; list(r, drawn, 12); list(r, drawn, 12);   // what it looks like for events; its models and shadows
        list(r, o, 12); { const uint32_t n = r.count(500); put(o, n); for (uint32_t i = 0; i < n; i++) { put_text(o, r.text()); r.copy(o, 24); } } list(r, o, 12); r.copy(o, 12); r.skip(4); if (scenery_) r.copy(o, 4); list(r, o, 12); list(r, o, 12); o.insert(o.end(), drawn.begin(), drawn.end()); if (!scenery_) { r.copy(o, 4); r.skip(36); }   // how far the camera rises, and the look for the summer
        r.copy_rest(o); while (o.size() % 4) o.push_back(0); return r.ok; }
    static void stage(Reader& r, Bytes& o) { r.copy(o, 32); r.skip(32); for (uint32_t n = r.count(20); n--;) { r.text(); r.text(); r.skip(8); } }
    static void stages(Reader& r, Bytes& o) { const uint32_t n = r.count(200); put(o, n); for (uint32_t i = 0; i < n && r.ok; i++) stage(r, o); }
    bool world(Reader& r, Bytes& o) const {
        r.copy(o, kName); put_text(o, r.text()); put_text(o, r.text()); r.copy(o, 12); r.skip(4); r.copy(o, 4); Bytes gone; stages(r, o); stages(r, o); list(r, o, 12); stage(r, o); stages(r, o); stages(r, o); stage(r, o); stage(r, o); stages(r, gone);
        r.copy(o, 16); r.at -= 16; r.copy(o, 16); r.copy(o, 8); r.at -= 4; r.copy(o, 8); r.copy(o, 16); r.at -= 16; r.copy(o, 32);   // the air: some numbers stood there twice, the second time for slow phones
        const uint32_t n = r.count(20); put(o, n); for (uint32_t i = 0; i < n && r.ok; i++) { const int64_t id = prefab_at ? prefab_at(r.text()) : 0; r.text(); if (!id) return false; put(o, int32_t(0)); put(o, id); r.copy(o, 8); put(o, uint32_t(1)); }
        r.copy(o, 16); put(o, 5.0f); r.copy(o, 72); stages(r, o); for (int k = 0; k < 2; k++) r.skip(size_t(r.count(100)) * 4); for (uint32_t k = r.count(100); k--;) { stage(r, gone); r.skip(size_t(r.count(500)) * 12); } r.text(); r.text(); r.skip(4);
        r.copy(o, 16 + 24 + 4 + 12); r.skip(12); r.copy(o, 4 + 16 + 4 + 12); { const uint32_t bots = r.count(500); put(o, bots); for (uint32_t i = 0; i < bots; i++) { put_text(o, r.text()); put_text(o, r.text()); } } r.copy(o, 4); r.at -= 4; r.copy(o, 4 + 4 + 36); return r.ok; }
};
// 2024: a summer look for the city had been added to everything.
Older from_2021(const Bytes& file, const UnityFile& f, const ClassOf& class_of, const PrefabAt& prefab_at) {
    Older o; o.bytes = file; o.f = f; std::map<int64_t, const UnityObject*> by; for (auto& x : f.objects) by[x.id] = &x; std::map<std::pair<int32_t, int64_t>, std::string> names;
    for (auto& x : f.objects) if (x.type == 114) { Reader r{file.data() + x.start, x.size, 16}; const int32_t where = r.take<int32_t>(); const int64_t id = r.take<int64_t>(); if (!r.ok || where < 0 || size_t(where) > f.others.size()) continue; auto n = names.find({where, id}); if (n == names.end()) n = names.emplace(std::make_pair(where, id), class_of(where ? f.others[size_t(where) - 1] : "", id)).first; o.classes[x.id] = n->second; }
    for (size_t i = 0; i < f.objects.size(); i++) {
        const UnityObject& x = f.objects[i]; Reader r{file.data() + x.start, x.size}; Bytes b; bool good = false; const auto kind = o.classes.find(x.id);
        if (x.type == 21) { put_text(b, r.text()); r.copy(b, 12); for (int k = 0; k < 2; k++) for (uint32_t n = r.count(200); n--;) r.text(); put_text(b, ""); r.copy_rest(b); good = r.ok; }   // its switches are two lists of texts now
        else if (f.engine > 2021) { if (kind == o.classes.end()) continue; good = kind->second == "WorldConfig" ? Newer{prefab_at}.world(r, b) : Newer::thing(r, kind->second, b); }
        else if (kind != o.classes.end() && kBehind.count(kind->second)) { good = shared(r); const size_t from = r.at; r.skip(24); if (!r.ok || !good) continue; b.assign(file.begin() + std::ptrdiff_t(x.start), file.begin() + std::ptrdiff_t(x.start + from)); r.copy_rest(b); while (b.size() % 4) b.push_back(0); if (b.size() - from != kBehind.at(kind->second)) o.odd.insert(x.id); }   // two things that stood there in summer
        else if (kind != o.classes.end() && kind->second == "WorldConfig") {
            size_t shape = 0, speed = 0; auto number = [&](size_t at) { int32_t v = -1; if (at + 4 <= x.size) std::memcpy(&v, file.data() + x.start + at, 4); return v; }; auto real = [&](size_t at) { float v = 0; if (at + 4 <= x.size) std::memcpy(&v, file.data() + x.start + at, 4); return v; };
            for (size_t at = kName; at + 12 <= x.size && !shape; at += 4) { int64_t id; std::memcpy(&id, file.data() + x.start + at + 4, 8); if (const auto c = number(at) ? o.classes.end() : o.classes.find(id); c != o.classes.end() && c->second == "ExtrudeMeshData") shape = at + 12; }
            for (size_t at = x.size / 4 * 4 - 40; at > shape + 24 && !speed; at -= 4) { bool fits = real(at) >= 5 && real(at) <= 100 && number(at + 20) >= 0 && number(at + 20) <= 5; for (size_t k = 1; k < 5; k++) fits = fits && (number(at + 4 * k) == 0 || number(at + 4 * k) == 1); for (size_t k = 6; k < 9; k++) fits = fits && (number(at + 4 * k) == 0 || (std::abs(real(at + 4 * k)) > 1e-4f && std::abs(real(at + 4 * k)) < 100)); if (fits) speed = at; }
            if (!shape || !speed) continue; r.copy(b, shape); put(b, 5.0f); r.copy(b, speed - 12 - shape); r.skip(12); r.copy_rest(b); good = r.ok; }   // how softly the camera follows had gone, and there was a second road
        if (!good) continue; UnityObject& y = o.f.objects[i]; while (o.bytes.size() % 16) o.bytes.push_back(0); y.start = o.bytes.size(); y.size = uint32_t(b.size()); o.bytes.insert(o.bytes.end(), b.begin(), b.end()); }
    return o;
}
}  // namespace

Older bring_up_to_date(const Bytes& file, const UnityFile& f, const ClassOf& class_of, const PrefabAt& prefab_at) {
    if (f.engine == 2018 || f.engine == 2019) return from_2018(file, f, class_of); if (f.engine == 2021 || f.engine == 2022) return from_2021(file, f, class_of, prefab_at);
    Older o; o.bytes = file; o.f = f; o.f.old = false; std::map<int64_t, const UnityObject*> by; for (auto& x : f.objects) by[x.id] = &x;
    for (auto& x : f.objects) if (x.type == 114) { Reader r{file.data() + x.start, x.size, 16}; const int32_t where = r.take<int32_t>(); const int64_t id = r.take<int64_t>(); if (r.ok && where >= 0 && size_t(where) <= f.others.size()) o.classes[x.id] = class_of(where ? f.others[size_t(where) - 1] : "", id); }
    const File all{file, std::move(by), o.classes};
    for (size_t i = 0; i < f.objects.size(); i++) {
        const UnityObject& x = f.objects[i]; Reader r{file.data() + x.start, x.size}; Bytes b; int type = x.type; bool good = false;
        if (type == 1 && !f.old) continue;                                 // since 5.5 it has been the same
        if (type == 23 && !f.old) { r.copy(b, 15); b.push_back(1); r.copy(b, 3); blank(b, 1); r.at = 20; blank(b, 4); put(b, uint32_t(1)); put(b, uint32_t(0)); r.copy_rest(b); good = r.ok; }   // 5.6: some switches more
        else if (type == 21 && !f.old) { r.copy_rest(b); while (b.size() % 4) b.push_back(0); blank(b, 4); good = r.ok; }   // and one empty list
        else if (type == 48 && !f.old) continue;
        else if (type == 1) { const uint32_t n = r.count(200); put(b, n); for (uint32_t k = 0; k < n; k++) { r.skip(4); r.copy(b, 12); } r.copy_rest(b); good = r.ok; }   // its parts no longer say of what kind they are
        else if (type == 23) { r.copy(b, 12); put(b, int32_t(1)); blank(b, 72 - b.size()); r.at = 56; r.copy_rest(b); good = r.ok; }   // only what is drawn with: that stands further back
        else if (type == 21) { put_text(b, r.text()); r.copy(b, 12); put_text(b, r.text()); r.copy(b, 4); blank(b, 4); r.copy_rest(b); good = r.ok; }   // two switches more
        else if (type == 48) { const std::string all_of(file.begin() + std::ptrdiff_t(x.start), file.begin() + std::ptrdiff_t(x.start + x.size)); const size_t at = all_of.find("Shader \""), end = at == std::string::npos ? at : all_of.find('"', at + 8); if (end != std::string::npos) { put_text(b, all_of.substr(at + 8, end - at - 8)); good = true; } }   // the text it was made from
        else if (type == 64 || type == 65) {   // what one runs into, which became a script of the game's own; -1 for a shape that is not a box
            r.copy(b, 12); put(b, int32_t(1)); blank(b, 16); if (type == 65) { r.at = 24; put(b, int32_t(r.take<uint8_t>())); r.at = 40; r.copy(b, 12); r.at = 28; r.copy(b, 12); } else { put(b, int32_t(-1)); blank(b, 24); }
            good = r.ok; type = 114; o.classes[x.id] = "O7BoxCollider"; if (good) o.known.insert(x.id); }
        else if (type == 114) { const std::string& kind = o.classes[x.id]; good = kind == "LevelBlockWithLane" ? all.piece(x.id, b) : thing(r, kind, b); if (good) o.known.insert(x.id); }
        if (!good) continue; UnityObject& y = o.f.objects[i]; while (o.bytes.size() % 16) o.bytes.push_back(0); y.start = o.bytes.size(); y.size = uint32_t(b.size()); y.type = type; o.bytes.insert(o.bytes.end(), b.begin(), b.end()); }
    return o;
}

std::vector<size_t> prefab_numbers(const Bytes& piece) {
    std::vector<size_t> out; Reader r{piece.data(), piece.size()}; r.text(); r.skip(size_t(r.count(5000)) * 8);
    for (size_t i = r.at; i + 40 < piece.size(); i += 4) {
        Reader h{piece.data(), piece.size(), i}; const std::string kind = h.text(); if (!h.ok || !ends(kind, "ProxyReference")) continue; const std::string space = h.text(); if (h.text() != kCode || space != kThings) continue; const size_t data = h.at; out.push_back(data); i = data;
        const bool box = kind == "SpawnPointProxyReference"; if (!box && kind.compare(0, 7, "DriveIn") != 0 && kind.compare(0, 14, "TimedTriggered") != 0) continue;
        h.at = data + 28; for (uint32_t k = h.count(1000); k--;) { out.push_back(h.at); h.skip(28); } if (!box) continue; h.skip(12); for (uint32_t k = h.count(1000); k--;) { out.push_back(h.at); h.skip(12); } if (!h.ok) return {}; }
    return out;
}
}  // namespace gru_launcher
