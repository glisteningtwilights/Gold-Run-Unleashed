#include "runs.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace gru_launcher {
namespace {
const std::string kThings = "Outfit7.TalkingTomGoldRun.Runner.Placeables", kCurves = "Outfit7.Graphics.Curves", kCode = "Outfit7.TalkingTomGoldRun", kEnd = "ProxyReference", kLine = "LinearCurveReference", kMission = "MissionItemSpawnPoint";
constexpr size_t kPlace = 12, kBase = 28;   // a thing: number of its prefab, group, place, whether it is the boss's

struct Reader {   // numbers and texts one after another; says so when it runs out
    const uint8_t* p; size_t n, at = 0; bool ok = true;
    template <class T> T take() { T v{}; if (at + sizeof v > n) { ok = false; return v; } std::memcpy(&v, p + at, sizeof v); at += sizeof v; return v; }
    std::string text() { const uint32_t k = take<uint32_t>(); if (!ok || k > 200 || at + k > n) { ok = false; return ""; } std::string s(reinterpret_cast<const char*>(p + at), k); at += (size_t(k) + 3) / 4 * 4; return s; }
    uint32_t count(uint32_t most) { const uint32_t k = take<uint32_t>(); if (k > most) ok = false; return ok ? k : 0; }
};
template <class T> void put(Bytes& b, T v) { const auto* p = reinterpret_cast<const uint8_t*>(&v); b.insert(b.end(), p, p + sizeof v); }
void put_text(Bytes& b, const std::string& s) { put(b, uint32_t(s.size())); b.insert(b.end(), s.begin(), s.end()); while (b.size() % 4) b.push_back(0); }
bool ends(const std::string& s, const std::string& with) { return s.size() >= with.size() && s.compare(s.size() - with.size(), with.size(), with) == 0; }

// A piece of the current game: its things are listed at the end, each with a number, the name of its kind and what is known about it.
struct Entry { int64_t number = 0; std::string kind, space; Bytes data; };
struct Piece { Bytes head, middle, rest; std::vector<int64_t> things; std::vector<std::pair<Bytes, int64_t>> lanes; std::vector<Entry> entries; };
bool heading(const uint8_t* p, size_t n, size_t at, Entry& e, size_t& data) { Reader r{p, n, at}; e.number = r.take<int64_t>(); e.kind = r.text(); e.space = r.text(); const std::string code = r.text(); data = r.at; return r.ok && code == kCode && ends(e.kind, "Reference") && e.kind[0] >= 'A' && (e.space == kThings || e.space == kCurves) && e.number >= -2 && e.number < 100000; }
bool read_piece(const uint8_t* p, size_t n, Piece& out) {
    Reader r{p, n, 28}; r.text(); out = {}; if (!r.ok) return false; out.head.assign(p, p + r.at);
    for (uint32_t i = r.count(5000); i--;) out.things.push_back(r.take<int64_t>()); if (!r.ok || out.things.empty()) return false;
    size_t at = 0, data = 0; Entry e; for (size_t i = r.at; i + 40 < n; i += 4) if (heading(p, n, i, e, data)) { at = i; break; } if (!at || at < r.at + 8) return false;
    Reader h{p, n, at - 8}; if (h.take<uint32_t>() != 2) return false; const uint32_t count = h.take<uint32_t>(); if (count > 5000) return false;
    size_t lanes = 0; for (size_t i = r.at; i + 76 <= at && !lanes; i += 4) {   // three lanes, each -1, -1, -1, 1 and the number of its line
        Reader l{p, n, i}; if (l.take<uint32_t>() != 3) continue; bool same = true; for (int k = 0; k < 3; k++) { same = same && l.take<float>() == -1 && l.take<int32_t>() == -1 && l.take<int32_t>() == -1 && l.take<int32_t>() == 1; l.take<int64_t>(); } if (same) lanes = i; }
    if (!lanes) return false; out.middle.assign(p + r.at, p + lanes); for (int k = 0; k < 3; k++) { const size_t s = lanes + 4 + size_t(k) * 24; Reader l{p, n, s + 16}; out.lanes.push_back({Bytes(p + s, p + s + 16), l.take<int64_t>()}); } out.rest.assign(p + lanes + 76, p + at - 8);
    while (at < n && out.entries.size() < count) { if (!heading(p, n, at, e, data)) return false; size_t next = data; Entry x; size_t y; while (next < n && !heading(p, n, next, x, y)) next += 4; next = std::min(next, n); e.data.assign(p + data, p + next); out.entries.push_back(e); at = next; }
    return out.entries.size() == count;
}
bool ordinary(const std::string& kind) { return kind == "Prop" + kEnd || kind == "Obstacle" + kEnd || kind == "Pickup" + kEnd || kind == "DriveInObstacle" + kEnd; }
}  // namespace

bool read_old_piece(const Bytes& file, const UnityFile& f, const std::map<int64_t, const UnityObject*>& by, const UnityObject& piece, const ScriptName& script, const PrefabIds& ids, RunPiece& out) {
    auto kind_of = [&](const UnityObject& o) { Reader r{file.data() + o.start, o.size, 16}; const int32_t where = r.take<int32_t>(); const int64_t id = r.take<int64_t>(); return where < 0 || size_t(where) > f.others.size() ? std::string() : script(where ? f.others[size_t(where) - 1] : "", id); };
    if (kind_of(piece) != "LevelBlockWithLane") return false;
    std::function<bool(int64_t, Placed&, int)> thing = [&](int64_t id, Placed& t, int deep) {
        const auto o = by.find(id); if (o == by.end() || deep > 3) return false; std::string kind = kind_of(*o->second); if (!ends(kind, "Proxy")) return false; kind.resize(kind.size() - 5); if (kind == "DriveInObstacle") kind = "DriveIn"; if (kind != "Prop" && kind != "Obstacle" && kind != "Pickup" && kind != "DriveIn" && kind != kMission) return false;
        Reader r{file.data() + o->second->start, o->second->size, 28}; r.text(); const auto name = ids.find(r.take<int32_t>()); if (name == ids.end()) return false; t.kind = kind; t.prefab = name->second; t.group = r.take<int64_t>(); t.x = r.take<float>(); t.y = r.take<float>(); t.z = r.take<float>();
        if (kind == "Pickup") t.number = r.take<float>(); else if (kind == "DriveIn") { for (uint32_t i = r.count(1000); i--;) { if (r.take<int32_t>()) return false; Placed part; if (!thing(r.take<int64_t>(), part, deep + 1)) return false; t.parts.push_back(part); } t.last = r.take<int32_t>(); t.number = r.take<float>(); }
        return r.ok; };
    Reader r{file.data() + piece.start, piece.size, 28}; out = {}; out.name = r.text();
    for (uint32_t i = r.count(5000); i--;) { if (r.take<int32_t>()) return false; Placed t; if (!thing(r.take<int64_t>(), t, 0)) return false; out.things.push_back(t); }
    if (r.take<uint32_t>() != 3) return false; for (int k = 0; k < 3; k++) { r.at += 16; if (r.take<int32_t>()) return false; const auto line = by.find(r.take<int64_t>()); if (line == by.end() || line->second->size < 60) return false; Reader l{file.data() + line->second->start, line->second->size, line->second->size - 24}; for (int i = 0; i < 6; i++) out.lanes.push_back(l.take<float>()); }
    return r.ok && !out.things.empty();
}

std::set<int32_t> prefabs_in_piece(const uint8_t* object, size_t size) {
    std::set<int32_t> out; Piece p; if (!read_piece(object, size, p)) return out;
    for (auto& e : p.entries) if (e.space == kThings && e.data.size() >= kBase) { Reader r{e.data.data(), e.data.size()}; out.insert(r.take<int32_t>()); if (e.kind == "DriveInObstacle" + kEnd) { r.at = kBase; for (uint32_t i = r.count(1000); i--;) { out.insert(r.take<int32_t>()); r.at += kBase - 4; } } }
    return out;
}

Bytes lay_out(const Bytes& now, const RunPiece& old, const std::map<std::string, int32_t>& ids, const std::function<float(const std::string&)>& length) {
    Piece p; if (!read_piece(now.data(), now.size(), p) || old.lanes.size() != 18) return {}; bool known = true; std::vector<Placed> things = old.things; std::vector<Entry> entries;
    std::set<int32_t> helpers; for (auto& [n, id] : ids) if (n.compare(0, 7, "powerup") == 0) helpers.insert(id);
    for (Entry& e : p.entries) if (int32_t id = 0; e.space == kThings && e.data.size() >= kBase && (std::memcpy(&id, e.data.data(), 4), !ordinary(e.kind) || helpers.count(id))) {   // comes along; the nearest bar of gold makes room for it
        if (e.kind == kMission + kEnd && std::any_of(old.things.begin(), old.things.end(), [](const Placed& t) { return t.kind == kMission; })) continue;   // the old one has its own
        float at[3]; std::memcpy(at, e.data.data() + kPlace, 12); size_t best = things.size(); float least = 1e9f;
        for (size_t i = 0; i < things.size(); i++) if (things[i].kind == "Pickup") if (const float far = std::abs(things[i].z - at[2]) + std::abs(things[i].x - at[0]) * 0.1f; far < least) { least = far; best = i; }
        if (best < things.size()) { at[0] = things[best].x; at[1] = things[best].y; at[2] = things[best].z; things.erase(things.begin() + std::ptrdiff_t(best)); }
        else {   // or a free place on the road
            auto free = [&](float x, float z) { return z > 4 && z < old.lanes[5] - 4 && std::none_of(things.begin(), things.end(), [&](const Placed& t) { return t.kind == "Obstacle" && std::abs(t.x - x) < 0.7f && z > t.z - 5 && z < t.z + length(t.prefab) + 1.5f; }); };
            bool found = false; for (float step = 0; step < old.lanes[5] && !found; step += 1) for (const float z : {at[2] - step, at[2] + step}) for (const float x : {at[0], 0.0f, -1.25f, 1.25f}) if (!found && free(x, z)) { found = true; at[0] = x; at[2] = z; }
            if (!found) continue; at[1] = 0; }
        std::memcpy(e.data.data() + kPlace, at, 12); entries.push_back(e); }
    auto base = [&](Bytes& b, const Placed& t) { const auto id = ids.find(t.prefab); if (id == ids.end()) { known = false; return; } put(b, id->second); put(b, t.group); put(b, t.x); put(b, t.y); put(b, t.z); put(b, uint32_t(0)); };
    for (const Placed& t : things) {
        Entry e; e.space = kThings; e.kind = (t.kind == "DriveIn" ? "DriveInObstacle" : t.kind) + kEnd; base(e.data, t); if (t.kind == "Prop") put(e.data, uint32_t(0)); else if (t.kind == "Pickup") put(e.data, t.number);
        else if (t.kind == "DriveIn") { put(e.data, uint32_t(t.parts.size())); for (auto& part : t.parts) base(e.data, part); put(e.data, uint32_t(t.last)); put(e.data, t.number); for (float q : {0.f, 0.f, 0.f, 1.f}) put(e.data, q); put(e.data, uint32_t(0)); put(e.data, 0.f); }   // speed; not turned; not from the side
        entries.push_back(std::move(e)); }
    if (!known) return {};
    // Nearest first: the game puts them on the road in this order as the player comes closer, and stops at the first one that is still too far away. Anything out of order would hold up all that follows.
    auto far = [](const Entry& e) { float z; std::memcpy(&z, e.data.data() + kPlace + 8, 4); return z; }; std::stable_sort(entries.begin(), entries.end(), [&](const Entry& a, const Entry& b) { return far(a) < far(b); });
    const size_t count = entries.size(); for (size_t k = 0; k < 3; k++) { Entry e; e.space = kCurves; e.kind = kLine; for (size_t i = 0; i < 6; i++) put(e.data, old.lanes[k * 6 + i]); entries.push_back(std::move(e)); }
    Bytes o = p.head; put(o, uint32_t(count)); for (size_t i = 0; i < count; i++) put(o, int64_t(i)); o.insert(o.end(), p.middle.begin(), p.middle.end());
    put(o, uint32_t(3)); for (size_t k = 0; k < 3; k++) { o.insert(o.end(), p.lanes[k].first.begin(), p.lanes[k].first.end()); put(o, int64_t(count + k)); } o.insert(o.end(), p.rest.begin(), p.rest.end());
    put(o, uint32_t(2)); put(o, uint32_t(entries.size())); for (size_t i = 0; i < entries.size(); i++) { put(o, int64_t(i)); put_text(o, entries[i].kind); put_text(o, entries[i].space); put_text(o, kCode); o.insert(o.end(), entries[i].data.begin(), entries[i].data.end()); }
    return o;
}
}  // namespace gru_launcher
