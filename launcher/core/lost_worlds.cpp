#include "lost_worlds.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <nlohmann/json.hpp>

namespace gru_launcher {
using nlohmann::json;
namespace {
const std::string kMain = "resources.assets", kPools = "PrefabPoolsConfig", kThings = "Outfit7.TalkingTomGoldRun.Runner.Placeables", kCode = "Outfit7.TalkingTomGoldRun";
enum Kind { kObject = 1, kPlace = 4, kPaint = 21, kDrawn = 23, kPicture = 28, kShown = 33, kModel = 43, kScript = 114, kClass = 115 };   // Unity's numbers
constexpr size_t kName = 28, kNumber = 32;                               // in a script object: its name, or what comes after an empty one

std::string small(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
bool starts(const std::string& s, const std::string& with) { return s.compare(0, with.size(), with) == 0; }
bool ends(const std::string& s, const std::string& with) { return s.size() >= with.size() && s.compare(s.size() - with.size(), with.size(), with) == 0; }
bool has(const std::string& s, const char* what) { return s.find(what) != std::string::npos; }
std::string last_part(const std::string& s) { const size_t p = s.find_last_of('/'); return p == std::string::npos ? s : s.substr(p + 1); }
std::string after_first(const std::string& s) { const size_t p = s.find('_'); return p == std::string::npos ? s : s.substr(p + 1); }

struct Reader {   // numbers and texts one after another; says so when it runs out
    const uint8_t* p; size_t n, at = 0; bool ok = true;
    template <class T> T take() { T v{}; if (at + sizeof v > n) { ok = false; return v; } std::memcpy(&v, p + at, sizeof v); at += sizeof v; return v; }
    std::string text() { const uint32_t k = take<uint32_t>(); if (!ok || k > 300 || at + k > n) { ok = false; return ""; } std::string s(reinterpret_cast<const char*>(p + at), k); at += (size_t(k) + 3) / 4 * 4; return s; }
    void skip(size_t k) { if (k > n - std::min(at, n)) ok = false; else at += k; }
    uint32_t count(uint32_t most) { const uint32_t k = take<uint32_t>(); if (k > most) ok = false; return ok ? k : 0; }
    Bytes rest() const { return at <= n ? Bytes(p + at, p + n) : Bytes(); }
};
template <class T> void put(Bytes& b, T v) { const auto* p = reinterpret_cast<const uint8_t*>(&v); b.insert(b.end(), p, p + sizeof v); }
template <class T> void set(Bytes& b, size_t at, T v) { if (at + sizeof v <= b.size()) std::memcpy(b.data() + at, &v, sizeof v); }
template <class T> T get(const Bytes& b, size_t at) { T v{}; if (at + sizeof v <= b.size()) std::memcpy(&v, b.data() + at, sizeof v); return v; }
void put_text(Bytes& b, const std::string& s) { put(b, uint32_t(s.size())); b.insert(b.end(), s.begin(), s.end()); while (b.size() % 4) b.push_back(0); }
void put_bytes(Bytes& b, const Bytes& x) { b.insert(b.end(), x.begin(), x.end()); }
void put_ref(Bytes& b, int64_t id) { put(b, int32_t(0)); put(b, id); }
std::string name_of(const GameFiles::At& o) { if (!o) return ""; Reader r{o.p(), o.size(), o.o->type == kScript ? kName : 0}; return r.text(); }
Bytes renamed(const Bytes& o, size_t at, const std::string& name) { Reader r{o.data(), o.size(), at}; r.text(); Bytes b(o.begin(), o.begin() + std::ptrdiff_t(at)); put_text(b, name); put_bytes(b, r.rest()); return b; }

// A prefab with everything on it.
struct Node { std::string path; GameFiles::At thing, place; std::vector<GameFiles::At> parts; };
std::vector<Node> tree(GameFiles& files, const GameFiles::At& root) {
    std::vector<Node> out; std::function<void(const GameFiles::At&, const std::string&, int)> walk = [&](const GameFiles::At& thing, const std::string& path, int deep) {
        if (!thing || thing.o->type != kObject || deep > 40) return; Node n; n.path = path; n.thing = thing; Reader r{thing.p(), thing.size()};
        for (uint32_t i = r.count(100); i--;) { const size_t at = r.at; r.skip(12); auto c = files.follow(thing, at); if (!c) continue; if (c.o->type == kPlace) n.place = c; else n.parts.push_back(c); } const auto place = n.place; out.push_back(std::move(n)); if (!place) return;
        Reader p{place.p(), place.size(), 52}; std::map<std::string, int> seen;   // whose, turned, moved, sized; then what is in it
        for (uint32_t i = p.count(5000); i--;) { const size_t at = p.at; p.skip(12); const auto child = files.follow(place, at); if (!child) continue; const auto c = files.follow(child, 0); if (!c) continue; Reader g{c.p(), c.size()}; g.skip(size_t(g.count(100)) * 12 + 4); const std::string name = small(g.text()); const int k = seen[name]++; walk(c, path + "/" + name + (k ? "#" + std::to_string(k) : ""), deep + 1); } };
    walk(root, "", 0); return out;
}
std::multiset<std::string> kinds(GameFiles& files, const Node& n) { std::multiset<std::string> o; for (auto& c : n.parts) o.insert(c.o->type == kScript ? files.script(c) : "#" + std::to_string(c.o->type)); return o; }
bool box(GameFiles& files, const GameFiles::At& c) { return c.o->type == kScript && c.size() == 60 && has(files.script(c), "Collider"); }
Bytes box_of(const GameFiles::At& c) { return Bytes(c.p() + kNumber, c.p() + c.size()); }
float difference(const std::vector<Bytes>& a, const std::vector<Bytes>& b) {   // of boxes, in metres
    if (a.size() != b.size()) return 99; float d = 0; for (size_t i = 0; i < a.size(); i++) for (size_t at = 0; at + 4 <= std::min(a[i].size(), b[i].size()); at += 4) { float x, y; std::memcpy(&x, a[i].data() + at, 4); std::memcpy(&y, b[i].data() + at, 4); if (const float q = std::abs(x - y); std::isfinite(q)) d = std::max(d, q); } return d; }

// The names of a material's numbers and colours, with where their values are and how long those are.
std::map<std::string, std::pair<size_t, size_t>> numbers_in(const Bytes& b) {
    std::vector<std::pair<std::string, size_t>> all; Reader r{b.data(), b.size()}; r.text(); std::vector<size_t> from;
    for (size_t i = r.at; i + 8 <= b.size(); i += 4) { const uint32_t k = get<uint32_t>(b, i); if (k < 3 || k > 60 || i + 4 + k > b.size()) continue; const std::string s(reinterpret_cast<const char*>(b.data() + i + 4), k); if (!std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; })) continue; from.push_back(i); i += (k + 3) / 4 * 4; all.push_back({s, i + 4}); }
    std::map<std::string, std::pair<size_t, size_t>> out; for (size_t i = 0; i + 1 < all.size(); i++) if (all[i].first[0] == '_') out[all[i].first] = {all[i].second, from[i + 1] - all[i].second}; if (!all.empty() && all.back().first[0] == '_') out[all.back().first] = {all.back().second, std::min<size_t>(16, b.size() - all.back().second)};   // the last one is a colour
     return out;
}
std::string shader_name(const GameFiles::At& s) {   // the first text in it with a folder, such as "Runner/Env"
    if (s && s.o->type == 48) for (size_t i = 0; i + 8 <= s.size(); i += 4) { Reader r{s.p(), s.size(), i}; const std::string n = r.text(); if (r.ok && n.size() > 5 && n.find('/') != std::string::npos && std::isalpha(static_cast<unsigned char>(n[0])) && std::all_of(n.begin(), n.end(), [](unsigned char c) { return std::isalnum(c) || c == '/' || c == ' ' || c == '_' || c == '-'; })) return n; } return ""; }
int64_t picture_of(const Bytes& paint) { const auto n = numbers_in(paint); const auto i = n.find("_MainTex"); return i == n.end() ? 0 : get<int64_t>(paint, i->second.first + 4); }

// In a world's settings: a colour, three distances (four in 2020), how the ground bends (twice in 2020) and four more numbers; then the backdrops.
bool air_in(const uint8_t* p, size_t n, bool now, size_t& at, std::vector<float>& air) {
    const size_t count = now ? 15 : 20; for (size_t i = 32; i + 4 * count + 4 <= n; i += 4) {
        float q[20]; std::memcpy(q, p + i, 4 * count); const float* bend = q + (now ? 7 : 8); uint32_t backdrops; std::memcpy(&backdrops, p + i + 4 * count, 4);
        if (q[3] != 1 || !std::all_of(q, q + 3, [](float x) { return x >= 0 && x <= 1; }) || q[0] + q[1] < 0.1f || q[4] < 1.5f || q[4] >= q[5] || !std::all_of(q + 4, q + (now ? 7 : 8), [](float x) { return x >= 1.5f && x <= 1000; }) || !backdrops || backdrops > 8 || std::abs(bend[0]) > 200 || std::abs(bend[1]) > 200) continue;
        if (std::any_of(bend, static_cast<const float*>(q + count), [](float x) { return !std::isfinite(x) || (x != 0 && (std::abs(x) < 1e-6f || std::abs(x) > 1e4f)); })) continue;
        at = i; if (now) air.assign(q, q + 15); else { air.assign(q, q + 6); air.push_back(q[7]); air.insert(air.end(), q + 8, q + 12); air.insert(air.end(), q + 16, q + 20); } return true; }
    return false;
}
}  // namespace

const std::vector<LostKind>& lost_kinds() { static const std::vector<LostKind> v = {{"CandyWorld", "candyworld", "Candy", "candyland", "SantaWorld", "santavillage"}}; return v; }

const GameFiles::One* GameFiles::open(const std::string& file) {
    if (auto i = have_.find(file); i != have_.end()) return i->second.bytes ? &i->second : nullptr; One& o = have_[file];
    try { const Bytes& b = get_(file); if (b.empty()) return nullptr; o.f = read_unity_file(b.data(), b.size()); for (auto& x : o.f.objects) o.by[x.id] = &x; o.bytes = &b; return &o; } catch (const std::exception&) { return nullptr; }
}
GameFiles::At GameFiles::at(const std::string& file, int64_t id) { At a; a.file = file; a.in = id ? open(file) : nullptr; if (a.in) if (auto o = a.in->by.find(id); o != a.in->by.end()) a.o = o->second; return a; }
GameFiles::At GameFiles::follow(const At& from, size_t offset) {
    if (!from || offset + 12 > from.size()) return {}; int32_t where; int64_t id; std::memcpy(&where, from.p() + offset, 4); std::memcpy(&id, from.p() + offset + 4, 8);
    if (where < 0 || size_t(where) > from.in->f.others.size() || id <= 0) return {}; return at(where ? last_part(from.in->f.others[size_t(where) - 1]) : from.file, id);
}
std::string GameFiles::script(const At& o) { const At s = follow(o, 16); return s && s.o->type == kClass ? name_of(s) : ""; }

// ---- pieces of runs ----
Bytes piece_from_2020(const uint8_t* object, size_t size, Follows& follows) {
    follows.clear();
    Reader r{object, size, kName}; const std::string name = r.text(); std::vector<int32_t> things; for (uint32_t i = r.count(5000); i--;) things.push_back(r.take<int32_t>()); if (!r.ok || things.empty()) return {};
    struct Head { std::string kind, space; size_t data = 0; }; auto head = [&](size_t at, Head& h) { Reader x{object, size, at}; h.kind = x.text(); h.space = x.text(); const std::string code = x.text(); h.data = x.at; return x.ok && !h.kind.empty() && std::all_of(h.kind.begin(), h.kind.end(), [](unsigned char c) { return std::isalnum(c); }) && ((code == kCode && ends(h.kind, "Reference")) || h.kind == "Terminus"); };
    const size_t from = r.at; size_t at = from; Head h; for (;; at += 4) { if (at + 12 > size) return {}; Reader x{object, size, at}; if (x.take<int32_t>() == 1 && head(at + 4, h)) break; }   // the list of what is in it, in its first version
    // Before it: a sound, some switches, three lanes (each -1, -1, -1, 1 and the number of its line), gaps and what may follow.
    size_t lanes = 0; uint32_t count = 0; for (size_t i = from; i + 24 <= at && !lanes; i += 4) { Reader l{object, size, i}; count = l.take<uint32_t>(); if (count && count < 9 && l.take<float>() == -1 && l.take<int32_t>() == -1 && l.take<int32_t>() == -1 && l.take<int32_t>() == 1) lanes = i; } if (!lanes || lanes + 4 + count * 20 > at) return {};
    Bytes o; put_text(o, name); put(o, uint32_t(things.size())); for (int32_t t : things) put(o, int64_t(t)); put_ref(o, 0); if (lanes < from + 12) return {}; o.insert(o.end(), object + from + 12, object + lanes);   // without a sound of its own
    put(o, -1.0f); put(o, uint32_t(0));                                  // new since then: how often players fail there, and whether it is only for beginners
    put(o, count); for (uint32_t k = 0; k < count; k++) { Reader l{object, size, lanes + 4 + k * 20}; o.insert(o.end(), object + l.at, object + l.at + 16); l.skip(16); put(o, int64_t(l.take<int32_t>())); }
    Reader e{object, at, lanes + 4 + count * 20}; for (uint32_t i = e.count(100); i--;) e.skip(size_t(e.count(5000)) * 8); for (uint32_t i = e.count(1000); i--;) { if (e.take<int32_t>()) return {}; follows.push_back({uint32_t(o.size() + e.at - 4 - (lanes + 4 + count * 20)), e.take<int64_t>()}); } if (!e.ok) return {};   // gaps, each with its places; then what may follow
    o.insert(o.end(), object + lanes + 4 + count * 20, object + at); for (int i = 0; i < 3; i++) put(o, uint32_t(0));   // and a rule for the other runners
    Bytes list; uint32_t entries = 0; for (at += 4;;) {
        if (!head(at, h)) return {}; if (h.kind == "Terminus") break; size_t next = h.data; Head x; while (next + 12 <= size && !head(next, x)) next += 4; if (next + 12 > size) return {};
        put(list, int64_t(entries++)); put_text(list, h.kind); put_text(list, h.space); put_text(list, kCode); list.insert(list.end(), object + h.data, object + next); if (has(h.kind, "AnimateableObstacle")) return {}; at = next; }   // those have more in them now
    put(o, uint32_t(2)); put(o, entries); put_bytes(o, list); return o;
}
namespace {
std::set<int32_t> used_in(const Bytes& piece) {   // the numbers of the prefabs in a converted piece
    std::set<int32_t> out; Reader r{piece.data(), piece.size()}; r.text(); r.skip(size_t(r.count(5000)) * 8);
    for (size_t i = r.at; i + 40 < piece.size(); i += 4) { Reader h{piece.data(), piece.size(), i}; const std::string kind = h.text(); if (!h.ok || !ends(kind, "ProxyReference")) continue; const std::string space = h.text(); if (h.text() != kCode || space != kThings) continue; const size_t data = h.at; out.insert(h.take<int32_t>()); i = data;
        if (starts(kind, "DriveIn") || starts(kind, "TimedTriggered")) { h.at = data + 28; for (uint32_t k = h.count(1000); k--;) { const int32_t id = h.take<int32_t>(); if (h.ok) out.insert(id); h.skip(24); } } }
    return out;
}
}  // namespace
bool read_stage(const uint8_t* p, size_t n, bool now, const std::function<std::string(int64_t)>& piece, NewStage& out) {
    Reader r{p, n, kName}; out = {}; out.name = r.text(); for (int k = 0; k < 8; k++) {   // eight lists, each for another moment of the run
        NewStage::Picks l; for (uint32_t i = r.count(1000); i--;) { NewStage::Pick x; if (r.take<int32_t>()) return false; const int64_t id = r.take<int64_t>(); if (id) { x.piece = piece(id); if (x.piece.empty()) return false; } x.on = r.take<int32_t>(); x.weight = r.take<int32_t>(); if (now) r.take<int32_t>(); l.list.push_back(x); } l.kind = r.take<int32_t>(); if (!r.ok) return false; out.picks.push_back(l); }
    out.rest = r.rest(); return r.ok;
}
Bytes write_stage(const NewStage& s, const std::function<int64_t(const std::string&)>& piece) {
    Bytes o; put_text(o, s.name); for (auto& l : s.picks) { put(o, uint32_t(l.list.size())); for (auto& x : l.list) { const int64_t id = x.piece.empty() ? 0 : piece(x.piece); if (!id && !x.piece.empty()) return {}; put_ref(o, id); put(o, x.on); put(o, x.weight); put(o, x.weight); } put(o, l.kind); } put_bytes(o, s.rest); return o;   // the weight for beginners is always the same one
}

// ---- out of the older version ----
bool find_lost_world(const LostKind& kind, GameFiles& old, const std::string& settings, const std::set<std::string>& parts, const FindBytes& other, const NowGame& now, const Report& tell, LostWorld& w) {
    using At = GameFiles::At; auto say = [&](const std::string& s) { if (tell) tell("  " + std::string(kind.name) + ": " + s); }; auto no = [&](const std::string& s) { say(s); return false; };
    w = {}; w.name = kind.world; w.key = kind.id; w.like = kind.like; const auto* home = old.open(settings); const auto* game = now.files.open(kMain); if (!home || !game) return no("its settings cannot be read");
    auto named = [](GameFiles& files, const std::string& file, int type, const std::string& name) { At a; if (const auto* in = files.open(file)) for (auto& o : in->f.objects) if (o.type == type) { At x{file, in, &o}; if (name_of(x) == name) return x; } return a; };
    const At mine = named(old, settings, kScript, w.name), like = named(now.files, kMain, kScript, w.like); if (!mine || !like) return no("its settings are not there");
    // The stretches of its runs and the pieces they are made of.
    auto stages_of = [](GameFiles& files, const At& world) { std::map<std::string, At> out; for (size_t i = kNumber; i + 12 <= world.size(); i += 4) if (const At a = files.follow(world, i); a && a.o->type == kScript && files.script(a) == "LevelBlockEntry") out[name_of(a)] = a; return out; };
    const auto stages = stages_of(old, mine), wanted = stages_of(now.files, like); std::map<std::string, At> pieces;
    for (auto& [n, a] : stages) { NewStage s; if (!read_stage(a.p(), a.size(), false, [&](int64_t id) { const At p = old.at(a.file, id); const std::string name = p ? name_of(p) : ""; if (!name.empty()) pieces[name] = p; return name; }, s)) return no(n + " cannot be read"); w.stages.push_back(s); }
    for (auto& [n, a] : wanted) if (std::none_of(stages.begin(), stages.end(), [&](auto& s) { return after_first(s.first) == after_first(n); })) return no("it has nothing like " + n);
    std::set<int32_t> used; std::set<std::string> done; for (bool more = true; more;) { more = false; for (auto& [n, a] : std::map<std::string, At>(pieces)) if (done.insert(n).second) {   // and those that are only named by others
        NewPiece p; p.name = n; Follows follows; p.data = piece_from_2020(a.p(), a.size(), follows); if (p.data.empty()) return no(n + " cannot be read"); const auto in = used_in(p.data); used.insert(in.begin(), in.end()); more = true;
        for (auto& [where, id] : follows) { const At f = old.at(a.file, id); const std::string next = f ? name_of(f) : ""; if (id && next.empty()) return no(n + " cannot be read"); p.follows.push_back({where, next}); if (f) pieces.emplace(next, f); } w.pieces.push_back(std::move(p)); } }

    // Its prefabs: those in the pieces that the current game does not have, and the backdrops.
    std::map<std::string, At> shared; std::map<std::string, std::map<int64_t, const std::vector<Part>*>> outer; std::map<std::string, Prefabs> prefabs_in; for (auto& f : parts) if (const auto* in = old.open(f)) { auto& list = prefabs_in[f] = prefabs(*in->bytes, in->f, [&](const std::string& n) { return has(n, kind.tag) || now.prefabs.count(n); }); for (auto& [n, p] : list) { outer[f][p[0].object] = &p; if (now.prefabs.count(n)) shared.emplace(n, old.at(f, p[0].object)); } }
    std::map<int32_t, At> roots; for (auto& [f, list] : outer) { const auto* in = old.open(f); for (auto& o : in->f.objects) if (o.type == kScript && o.size > 36) { At a{f, in, &o}; const Bytes start(a.p(), a.p() + 36); if (get<uint32_t>(start, kName)) continue; if (const int32_t id = get<int32_t>(start, kNumber); used.count(id) && !get<int32_t>(start, 0)) if (auto g = list.find(get<int64_t>(start, 4)); g != list.end()) roots.emplace(id, a); } }
    std::set<int32_t> known; for (auto& o : game->f.objects) if (o.type == kScript && o.size > 36) { At a{kMain, game, &o}; const Bytes start(a.p(), a.p() + 36); if (!get<uint32_t>(start, kName)) known.insert(get<int32_t>(start, kNumber)); }
    for (int32_t id : used) if (!known.count(id) && !roots.count(id)) return no("something in its runs is not in either version (" + std::to_string(id) + ")");
    size_t at = 0; if (!air_in(mine.p(), mine.size(), false, at, w.air)) return no("its fog cannot be read");
    std::vector<std::pair<At, int32_t>> want; for (auto& [id, a] : roots) if (!known.count(id)) want.push_back({old.follow(a, 0), id});
    { Reader r{mine.p(), mine.size(), at + 80}; for (uint32_t i = r.count(8); i--;) { const At g = old.follow(mine, r.at); r.skip(12); Backdrop b; b.follows = r.take<float>(); b.off = r.take<float>(); r.skip(4); if (!g || !outer[g.file].count(g.o->id)) return no("a backdrop cannot be read"); Reader t{g.p(), g.size()}; t.skip(size_t(t.count(100)) * 12 + 4); b.prefab = t.text(); w.backdrops.push_back(b); want.push_back({g, 0}); } }

    // For each the one of the current game that has the same parts, best of the same name, else what one runs into has to be alike.
    std::map<std::string, std::multiset<std::string>> now_kinds; for (auto& [n, p] : now.prefabs) if (const auto t = tree(now.files, now.files.at(kMain, p[0].object)); !t.empty()) now_kinds[n] = kinds(now.files, t[0]);
    const auto pool = now.pools.find(w.like); const std::string tag = kind.tag, like_tag = kind.like_tag;
    auto bare = [](std::string s, const std::string& t) { for (const std::string& x : {t + "_", "_" + t, t}) if (const size_t p = s.find(x); p != std::string::npos) { s.erase(p, x.size()); break; } return s; };
    std::map<std::string, std::string> paints;                            // new material -> the one it is made after
    for (auto& [root, id] : want) {
        const auto before = tree(old, root); const auto& before_parts = *outer[root.file].at(root.o->id); std::map<int64_t, const Part*> then; for (auto& p : before_parts) then[p.object] = &p; NewPrefab o; o.id = id; { Reader t{root.p(), root.size()}; t.skip(size_t(t.count(100)) * 12 + 4); o.name = t.text(); } const std::string base = bare(small(o.name), tag); const auto want_kinds = kinds(old, before[0]);
        auto boxes = [&](GameFiles& files, const Node& n) { std::vector<Bytes> b; for (auto& c : n.parts) if (box(files, c)) b.push_back(box_of(c)); return b; };
        auto alike = [&](const Node& a, const Node& b) { for (auto& x : a.parts) if (x.o->type == kScript && !box(old, x)) for (auto& y : b.parts) if (y.o->type == kScript && old.script(x) == old.script(y)) { const Bytes p = x.bytes(), q = y.bytes(); size_t same = 0; for (size_t i = kNumber; i + 4 <= std::min(p.size(), q.size()); i += 4) same += get<uint32_t>(p, i) == get<uint32_t>(q, i); return double(same) * 4 / double(std::max(p.size(), q.size()) - kNumber); } return 0.0; };   // how much their settings had in common in the older version
        double best = id ? -99 : 20; for (auto& [n, k] : now_kinds) if (k == want_kinds) {
            const std::string b = bare(n, like_tag); double points = b == base ? 100 : ends(n, "_" + base) ? 60 : 0; if (pool != now.pools.end() && pool->second.count(n)) points += 20; if (!points && !id) continue;
            const auto t = tree(now.files, now.files.at(kMain, now.prefabs.at(n)[0].object)); if (!boxes(old, before[0]).empty()) points += 50 - 50 * std::min(1.0f, difference(boxes(old, before[0]), boxes(now.files, t[0]))); for (auto& x : before) for (auto& y : t) points += x.path == y.path ? 4 : 0; if (auto twin = shared.find(n); id && twin != shared.end()) points += 30 * alike(before[0], tree(old, twin->second)[0]); points -= double(std::max(t.size(), before.size()) - std::min(t.size(), before.size()));
            if (points > best) { best = points; o.like = n; } }
        if (o.like.empty()) return no("nothing in the current game works like " + o.name);
        for (auto& c : before[0].parts) if (c.o->type == kScript && !box(old, c) && id) o.stock = std::max(o.stock, get<int32_t>(c.bytes(), 36));   // how many of it there were
        const auto after = tree(now.files, now.files.at(kMain, now.prefabs.at(o.like)[0].object)); std::map<int64_t, const Part*> today; for (auto& p : now.prefabs.at(o.like)) today[p.object] = &p;
        // Which part becomes which: by their names, else by what they are painted with, else the only ones left.
        auto old_paint = [&](const Node& n) { const Part& p = *then.at(n.thing.o->id); return p.material.id ? old.at(p.material.file.empty() ? n.thing.file : last_part(p.material.file), p.material.id) : At(); }; auto now_paint = [&](const Node& n) { return now.files.at(kMain, today.at(n.thing.o->id)->material.id); }; auto model = [&](const Part* p) { return p->mesh.id != 0; };
        std::vector<int> pair(after.size(), -1); std::set<size_t> taken; auto join = [&](size_t a, size_t b) { pair[a] = int(b); taken.insert(b); };
        for (int round = 0; round < 3; round++) for (size_t a = 0; a < after.size(); a++) if (pair[a] < 0) { const bool drawn = model(today.at(after[a].thing.o->id)); std::vector<size_t> fit; for (size_t b = 0; b < before.size(); b++) if (!taken.count(b) && (b == 0) == (a == 0) && drawn == model(then.at(before[b].thing.o->id))) {
                if (round == 0 ? after[a].path == before[b].path : round == 1 ? drawn && now_paint(after[a]) && old_paint(before[b]) && bare(small(name_of(now_paint(after[a]))), like_tag) == bare(small(name_of(old_paint(before[b]))), tag) : kinds(now.files, after[a]) == kinds(old, before[b])) fit.push_back(b); }
            if (round == 2 && fit.size() != 1) continue; if (!fit.empty()) join(a, fit[0]); }
        for (size_t b = 0; b < before.size(); b++) if (!taken.count(b) && model(then.at(before[b].thing.o->id))) say(o.name + ": there is no place for " + before[b].path);
        for (size_t a = 0; a < after.size(); a++) {
            NewPart p; p.path = after[a].path; if (pair[a] < 0) { p.on = !model(today.at(after[a].thing.o->id)); o.parts.push_back(p); continue; } const Node& b = before[size_t(pair[a])]; const Part& q = *then.at(b.thing.o->id); p.on = q.on; p.boxes = boxes(old, b); if (p.boxes.size() != boxes(now.files, after[a]).size()) p.boxes.clear(); if (b.place) p.place.assign(b.place.p() + 12, b.place.p() + 52);
            if (q.mesh.id) {
                if (const At m = old.at(q.mesh.file.empty() ? b.thing.file : last_part(q.mesh.file), q.mesh.id); m) p.mesh = convert_mesh(m.p(), m.size(), other); if (p.mesh.empty()) return no("a model of " + o.name + b.path + " cannot be read");
                if (const At m = old_paint(b)) { p.paint = name_of(m); if (!now.materials.count(p.paint)) paints.emplace(p.paint, name_of(now_paint(after[a]))); } }
            o.parts.push_back(std::move(p)); }
        say(o.name + " is made after " + o.like + " (" + std::to_string(int(best)) + ")"); w.prefabs.push_back(std::move(o)); }

    // The road, what is painted in a way of its own, the way in and the music.
    auto road_of = [&](GameFiles& files, const At& world) { for (size_t i = kNumber; i + 12 <= world.size(); i += 4) if (const At a = files.follow(world, i); a && a.o->type == kPaint && (has(name_of(a), "oad") || has(name_of(a), "loor"))) return a; return At(); };
    const At road = road_of(old, mine), now_road = road_of(now.files, like); if (!road || !now_road) return no("its road cannot be read"); w.road = name_of(road); if (!now.materials.count(w.road)) paints.emplace(w.road, name_of(now_road));
    std::map<std::string, At> old_paints; for (auto& f : parts) if (const auto* in = old.open(f)) for (auto& o : in->f.objects) if (o.type == kPaint) if (At a{f, in, &o}; paints.count(name_of(a))) old_paints.emplace(name_of(a), a); old_paints.emplace(w.road, road);
    std::map<int64_t, std::string> shaders; auto paints_with = [&](GameFiles& files, const At& m) -> const std::string& { Reader r{m.p(), m.size()}; r.text(); const At x = files.follow(m, r.at); static const std::string none; if (!x) return none; if (&files != &now.files) return shaders[-1] = shader_name(x); auto [i, fresh] = shaders.emplace(x.o->id, ""); if (fresh) i->second = shader_name(x); return i->second; };
    for (auto& [n, after] : paints) { const auto a = old_paints.find(n); if (a == old_paints.end() || !now.materials.count(after)) return no("a material cannot be read: " + n);
        if (const std::string shader = paints_with(old, a->second); paints_with(now.files, now.files.at(kMain, now.materials.at(after))) != shader) { bool found = false; for (auto& [m, id] : now.materials) if (!found && paints_with(now.files, now.files.at(kMain, id)) == shader) { after = m; found = true; } if (!found) return no("the current game cannot paint " + n + " (" + shader + ")"); } say(n + " is made after " + after);
        NewPaint p{n, after, "", {}}; const Bytes b = a->second.bytes();
        for (auto& [k, v] : numbers_in(b)) if (v.second == 4 || v.second == 16) p.numbers[k] = Bytes(b.begin() + std::ptrdiff_t(v.first), b.begin() + std::ptrdiff_t(v.first + v.second)); else if (k == "_MainTex") if (const At t = old.follow(a->second, v.first); t && t.o->type == kPicture) { p.texture = name_of(t); Texture x; if (std::none_of(w.textures.begin(), w.textures.end(), [&](const Texture& y) { return y.name == p.texture; })) { if (!read_texture(t.p(), t.size(), other, x)) return no("a picture cannot be read: " + p.texture); w.textures.push_back(std::move(x)); } }
        w.paints.push_back(std::move(p)); }
    for (size_t i = mine.size() / 4 * 4; i >= kNumber + 12; i -= 4) if (const At a = old.follow(mine, i - 12); a && a.o->type == kModel && has(small(name_of(a)), "entrance")) { w.entrance = convert_mesh(a.p(), a.size(), other); break; } if (w.entrance.empty()) return no("its entrance cannot be read");
    for (size_t i = kNumber; i + 12 <= mine.size() && w.music.empty(); i += 4) if (const At a = old.follow(mine, i); a && a.o->type == kScript && old.script(a) == "WorldMusicData") for (Reader r{a.p(), a.size(), kName}; r.ok;) { if (w.music.empty()) r.text(); const At e = old.follow(a, r.at); r.skip(12); if (!r.ok) break; const std::string n = e ? name_of(e) : ""; w.music.push_back(n); if (e && !named(now.files, kMain, kScript, n)) w.events[n] = music_paths(e.p(), e.size()); }
    say(std::to_string(w.pieces.size()) + " pieces, " + std::to_string(w.prefabs.size()) + " prefabs, " + std::to_string(w.paints.size()) + " materials, " + std::to_string(w.events.size()) + " pieces of music"); return true;
}

// ---- into the current game ----
bool add_lost_world(const LostWorld& w, const NowGame& now, Changes& changes, const Report& tell) {
    using At = GameFiles::At; auto no = [&](const std::string& s) { if (tell) tell("  " + w.name + ": " + s); return false; }; GameFiles& files = now.files; const auto* game = files.open(kMain); if (!game) return no("the current game cannot be read");
    int64_t next = 0; for (auto& o : game->f.objects) next = std::max(next, o.id); for (auto& f : changes.fresh) next = std::max(next, f.id);
    auto add = [&](int64_t like, Bytes b) { changes.fresh.push_back({++next, like, std::move(b), {}}); return next; };
    std::map<std::string, At> scripts; int64_t any_model = 0; for (auto& o : game->f.objects) { if (o.type == kScript && o.size > kNumber) { const At a{kMain, game, &o}; if (const std::string n = name_of(a); n.size() > 3) scripts.emplace(n, a); } else if (o.type == kModel && !any_model) any_model = o.id; }
    auto script = [&](const std::string& n) { const auto i = scripts.find(n); return i == scripts.end() ? At() : i->second; }; const At like = script(w.like), like_pools = script(w.like + kPools); if (!like || !like_pools) return no("the current game has no " + w.like);
    auto start = [](const At& a) { return Bytes(a.p(), a.p() + kName); };

    std::map<std::string, int64_t> pictures, paints; for (auto& p : w.paints) {
        const At from = files.at(kMain, now.materials.count(p.like) ? now.materials.at(p.like) : 0); if (!from) return no("the current game has no " + p.like); Bytes b = renamed(from.bytes(), 0, p.name);
        for (auto& [k, v] : numbers_in(b)) if (auto n = p.numbers.find(k); n != p.numbers.end() && n->second.size() == v.second) std::copy(n->second.begin(), n->second.end(), b.begin() + std::ptrdiff_t(v.first));
        if (!p.texture.empty()) if (auto t = std::find_if(w.textures.begin(), w.textures.end(), [&](const Texture& x) { return x.name == p.texture; }); t != w.textures.end()) if (const At picture = files.at(kMain, picture_of(b))) {
            if (!pictures.count(t->name)) { pictures[t->name] = add(picture.o->id, renamed(picture.bytes(), 0, t->name)); changes.fresh.back().picture = *t; } const auto n = numbers_in(b); set(b, n.at("_MainTex").first, int32_t(0)); set(b, n.at("_MainTex").first + 4, pictures[t->name]); }
        paints[p.name] = add(from.o->id, std::move(b)); }
    auto paint = [&](const std::string& n) { if (auto i = paints.find(n); i != paints.end()) return i->second; const auto i = now.materials.find(n); return i == now.materials.end() ? int64_t(0) : i->second; };

    std::map<Bytes, int64_t> models; struct Made { int64_t thing = 0, part = 0; }; std::map<std::string, Made> made;
    for (auto& p : w.prefabs) {   // a copy of everything in the one it is made after, with links among those changed to the copies
        const auto from = now.prefabs.find(p.like); if (from == now.prefabs.end()) return no("the current game has no " + p.like); const auto nodes = tree(files, files.at(kMain, from->second[0].object)); std::map<int64_t, int64_t> copy; std::vector<At> all; std::map<int64_t, const NewPart*> part; std::map<int64_t, const Part*> seen; for (auto& x : from->second) seen[x.object] = &x;
        for (auto& n : nodes) { const auto q = std::find_if(p.parts.begin(), p.parts.end(), [&](const NewPart& x) { return x.path == n.path; }); std::vector<At> own = n.parts; own.push_back(n.thing); if (n.place) own.push_back(n.place); for (auto& a : own) { all.push_back(a); copy[a.o->id] = ++next; part[a.o->id] = q == p.parts.end() ? nullptr : &*q; } }
        Made m; m.thing = copy.at(nodes[0].thing.o->id); std::map<const NewPart*, size_t> boxes;
        for (auto& a : all) {
            Bytes b = a.bytes(); for (size_t i = 0; i + 12 <= b.size(); i += 4) if (!get<int32_t>(b, i)) if (auto c = copy.find(get<int64_t>(b, i + 4)); c != copy.end()) { set(b, i + 4, c->second); i += 8; }
            const NewPart* q = part.at(a.o->id); const bool root = a.o->id == nodes[0].thing.o->id; const Part* was = nullptr; if (a.o->type != kObject) if (auto s = seen.find(get<int64_t>(a.bytes(), 4)); s != seen.end()) was = s->second;
            if (a.o->type == kObject) { Reader r{b.data(), b.size()}; r.skip(size_t(r.count(100)) * 12 + 4); if (root) b = renamed(b, r.at, p.name); if (q) { Reader g{b.data(), b.size(), r.at}; g.text(); if (g.at + 2 < b.size()) b[g.at + 2] = q->on; } }
            else if (a.o->type == kPlace) { if (q && q->place.size() == 40) std::copy(q->place.begin(), q->place.end(), b.begin() + 12); }
            else if (a.o->type == kShown) { if (q && !q->mesh.empty()) { auto k = models.find(q->mesh); if (k == models.end()) k = models.emplace(q->mesh, add(any_model, q->mesh)).first; set(b, 12, int32_t(0)); set(b, 16, k->second); } }
            else if (a.o->type == kDrawn) { if (q && !q->paint.empty() && was && was->painted > a.o->start) { const int64_t id = paint(q->paint); if (!id) return no("the current game has no " + q->paint); const size_t at = size_t(was->painted - a.o->start); set(b, at - 4, int32_t(0)); set(b, at, id); } }
            else if (a.o->type == kScript) {
                if (box(files, a)) { if (q && boxes[q] < q->boxes.size()) { const Bytes& x = q->boxes[boxes[q]++]; if (kNumber + x.size() == b.size()) std::copy(x.begin(), x.end(), b.begin() + kNumber); } }
                else if (p.id && was && was->object == nodes[0].thing.o->id && !get<uint32_t>(b, kName) && !m.part) { set(b, kNumber, p.id); m.part = copy.at(a.o->id); } }
            changes.fresh.push_back({copy.at(a.o->id), a.o->id, std::move(b), {}}); }
        if (p.id && !m.part) return no(p.name + " cannot be made"); made[p.name] = m; }

    // Its runs. A script object is one of the current game's from its start up to its name.
    std::map<std::string, int64_t> pieces, stages; At a_piece, a_stage; std::map<std::string, At> like_stages;
    for (size_t i = kNumber; i + 12 <= like.size(); i += 4) if (const At a = files.follow(like, i); a && a.o->type == kScript && files.script(a) == "LevelBlockEntry") { a_stage = a; like_stages[name_of(a)] = a; }
    if (a_stage) { NewStage s; read_stage(a_stage.p(), a_stage.size(), true, [&](int64_t id) { const At p = files.at(kMain, id); if (p && !a_piece) a_piece = p; return p ? name_of(p) : ""; }, s); } if (!a_piece) return no("the runs of " + w.like + " cannot be read");
    for (auto& p : w.pieces) pieces[p.name] = ++next;
    for (auto& p : w.pieces) { Bytes o = start(a_piece); put_bytes(o, p.data); for (auto& [where, n] : p.follows) { set(o, kName + where, int32_t(0)); set(o, kName + where + 4, n.empty() || !pieces.count(n) ? int64_t(0) : pieces[n]); } changes.fresh.push_back({pieces[p.name], a_piece.o->id, std::move(o), {}}); }
    for (auto& s : w.stages) { const Bytes b = write_stage(s, [&](const std::string& n) { const auto i = pieces.find(n); return i == pieces.end() ? int64_t(0) : i->second; }); if (b.empty()) return no(s.name + " cannot be made"); Bytes o = start(a_stage); put_bytes(o, b); stages[after_first(s.name)] = add(a_stage.o->id, std::move(o)); }

    // The list of what has to be ready in it: what all worlds share, and its own.
    { Reader r{like_pools.p(), like_pools.size(), kName}; r.text(); std::vector<int32_t> ids; for (uint32_t i = r.count(5000); i--;) ids.push_back(r.take<int32_t>()); std::vector<std::pair<int64_t, int32_t>> what; for (uint32_t i = r.count(5000); i--;) { r.skip(4); const int64_t id = r.take<int64_t>(); what.push_back({id, r.take<int32_t>()}); } std::vector<std::string> names; for (uint32_t i = r.count(5000); i--;) names.push_back(r.text());
        if (!r.ok || ids.size() != what.size() || names.size() != ids.size()) return no("the scenery list of " + w.like + " cannot be read"); std::map<int64_t, int> used; for (auto& [n, a] : scripts) if (ends(n, kPools) && has(n, "World")) for (size_t i = kNumber; i + 12 <= a.size(); i += 4) used[get<int64_t>(Bytes(a.p() + i, a.p() + i + 12), 4)]++;
        struct Line { int32_t id; int64_t part; int32_t stock; std::string name; }; std::vector<Line> lines; std::set<int32_t> have; for (size_t i = 0; i < ids.size(); i++) if (used[what[i].first] > 1) { lines.push_back({ids[i], what[i].first, what[i].second, names[i]}); have.insert(ids[i]); }
        for (auto& p : w.prefabs) if (p.id) { lines.push_back({p.id, made[p.name].part, std::max(p.stock, 3), p.name}); have.insert(p.id); }
        std::set<int32_t> need; for (auto& p : w.pieces) { const auto in = used_in(p.data); need.insert(in.begin(), in.end()); } for (auto& o : game->f.objects) if (o.type == kScript && o.size > 36) { const At a{kMain, game, &o}; const Bytes s(a.p(), a.p() + 36); if (get<uint32_t>(s, kName) || !need.count(get<int32_t>(s, kNumber)) || have.count(get<int32_t>(s, kNumber))) continue; const At g = files.follow(a, 0); if (!g) continue; Reader t{g.p(), g.size()}; t.skip(size_t(t.count(100)) * 12 + 4); lines.push_back({get<int32_t>(s, kNumber), o.id, 5, t.text()}); have.insert(lines.back().id); }
        for (int32_t id : need) if (!have.count(id)) return no("something in its runs is not there (" + std::to_string(id) + ")");
        Bytes o = start(like_pools); put_text(o, w.name + kPools); put(o, uint32_t(lines.size())); for (auto& l : lines) put(o, l.id); put(o, uint32_t(lines.size())); for (auto& l : lines) { put_ref(o, l.part); put(o, l.stock); } put(o, uint32_t(lines.size())); for (auto& l : lines) put_text(o, l.name); put_bytes(o, r.rest());
        changes.paths["Prefabs/Pooling/" + w.name + kPools] = add(like_pools.o->id, std::move(o)); }

    // Its music: the list, and events like those of the other world that play its own recordings.
    std::map<int64_t, int64_t> links; At like_music; for (size_t i = kNumber; i + 12 <= like.size() && !like_music; i += 4) if (const At a = files.follow(like, i); a && a.o->type == kScript && files.script(a) == "WorldMusicData") like_music = a;
    if (like_music) { Reader r{like_music.p(), like_music.size(), kName}; r.text(); Bytes o = start(like_music); put_text(o, w.name + "Music"); for (size_t i = 0; r.at + 12 <= like_music.size(); i++) { const At e = files.follow(like_music, r.at); r.skip(12); int64_t id = e ? e.o->id : 0; const std::string n = i < w.music.size() ? w.music[i] : "";
            if (const At there = script(n)) id = there.o->id; else if (auto v = w.events.find(n); v != w.events.end() && e && !v->second.empty()) { const Bytes b = with_music(e.p(), e.size(), v->second); if (!b.empty()) id = add(e.o->id, renamed(b, kName, n)); } put_ref(o, id); }
        put_bytes(o, r.rest()); links[like_music.o->id] = add(like_music.o->id, std::move(o)); }

    // The settings themselves.
    for (auto& [n, a] : like_stages) { const auto s = stages.find(after_first(n)); if (s == stages.end()) return no("there is nothing like " + n); links[a.o->id] = s->second; }
    const At plain = script("DefaultWorldController"); const int64_t entrance = add(any_model, w.entrance); size_t at = 0; std::vector<float> air; if (!plain || w.air.size() != 15 || !air_in(like.p(), like.size(), true, at, air)) return no("the settings of " + w.like + " cannot be read");
    Bytes last(like.p() + at, like.p() + like.size()), first(like.p(), like.p() + at); Reader r{last.data(), last.size(), 60}; const uint32_t backdrops = r.count(8); for (uint32_t i = 0; i < backdrops; i++) { r.text(); r.text(); r.skip(8); } if (!r.ok) return no("the backdrops of " + w.like + " cannot be read"); Bytes tail = r.rest();
    for (Bytes* b : {&first, &tail}) for (size_t i = b == &first ? kNumber : 0; i + 12 <= b->size(); i += 4) { if (get<int32_t>(*b, i)) continue; const int64_t id = get<int64_t>(*b, i + 4); if (auto l = links.find(id); l != links.end()) { set(*b, i + 4, l->second); i += 8; continue; } const At a = files.at(kMain, id > 200 ? id : 0); if (!a || b == &first) continue;
            const std::string n = a.o->type == kPaint || a.o->type == kModel || a.o->type == kScript ? name_of(a) : ""; if (a.o->type == kPaint && (has(n, "oad") || has(n, "loor"))) { set(*b, i + 4, paint(w.road)); i += 8; } else if (a.o->type == kScript && ends(n, "WorldController")) { set(*b, i + 4, plain.o->id); i += 8; } else if (a.o->type == kObject && i > b->size() / 2 && !w.backdrops.empty()) { set(*b, i + 4, made[w.backdrops[0].prefab].thing); i += 8; } else if (a.o->type == kModel && has(n, "metro")) { set(*b, i + 4, entrance); i += 8; } }
    { Bytes o(first.begin(), first.begin() + kName); Reader n{first.data(), first.size(), kName}; n.text(); n.text(); put_text(o, w.name); put_text(o, w.key); put_bytes(o, n.rest()); first = std::move(o); }
    { const std::string was = "Prefabs/Pooling/" + w.like + kPools; bool done = false; for (size_t i = 0; i + 4 + was.size() <= tail.size() && !done; i += 4) if (get<uint32_t>(tail, i) == was.size() && std::equal(was.begin(), was.end(), tail.begin() + std::ptrdiff_t(i + 4))) { tail = renamed(tail, i, "Prefabs/Pooling/" + w.name + kPools); done = true; } if (!done) return no("the settings of " + w.like + " have no scenery list"); }
    Bytes o = first; for (float x : w.air) put(o, x); put(o, uint32_t(w.backdrops.size())); const std::string mark(32, '0'); for (auto& b : w.backdrops) { const std::string path = "Prefabs/Horizons/" + w.name + "/" + b.prefab; put_text(o, path); put_text(o, mark); put(o, b.follows); put(o, b.off); if (!made[b.prefab].thing) return no("the backdrop " + b.prefab + " is missing"); changes.paths[path] = made[b.prefab].thing; } put_bytes(o, tail);
    const int64_t world = add(like.o->id, std::move(o));

    // And the game's list of side worlds.
    At all; for (auto& o : game->f.objects) if (o.type == kScript && o.size > 200) if (const At a{kMain, game, &o}; files.script(a) == "UniverseConfig") all = a; if (!all) return no("the game's list of worlds was not found"); Bytes u = changes.objects.count(all.o->id) ? changes.objects[all.o->id] : all.bytes();
    for (size_t i = kNumber; i + 16 <= u.size(); i += 4) { const uint32_t n = get<uint32_t>(u, i); if (!n || n > 20 || i + 4 + n * 12 > u.size()) continue; bool worlds = true, mine = false; for (uint32_t k = 0; k < n; k++) { const int64_t id = get<int64_t>(u, i + 8 + k * 12); worlds = worlds && !get<int32_t>(u, i + 4 + k * 12) && (std::any_of(changes.fresh.begin(), changes.fresh.end(), [&](auto& f) { return f.id == id; }) || (files.at(kMain, id) && files.script(files.at(kMain, id)) == "WorldConfig")); mine = mine || id == like.o->id; }
        if (!worlds || !mine) continue; set(u, i, n + 1); Bytes ref; put_ref(ref, world); u.insert(u.begin() + std::ptrdiff_t(i + 4 + n * 12), ref.begin(), ref.end()); changes.objects[all.o->id] = std::move(u); return true; }
    return no("the game's list of side worlds was not found");
}

// ---- kept in a file ----
Bytes pack(const LostWorld& w) {
    auto bin = [](const Bytes& b) { return json::binary(b); }; json p = json::array(), m = json::array(), t = json::array(), r = json::array(), s = json::array(), b = json::array();
    for (auto& x : w.prefabs) { json parts = json::array(); for (auto& y : x.parts) { json boxes = json::array(); for (auto& z : y.boxes) boxes.push_back(bin(z)); parts.push_back({{"path", y.path}, {"mesh", bin(y.mesh)}, {"place", bin(y.place)}, {"paint", y.paint}, {"boxes", boxes}, {"on", y.on}}); } p.push_back({{"name", x.name}, {"like", x.like}, {"id", x.id}, {"stock", x.stock}, {"parts", parts}}); }
    for (auto& x : w.paints) { json n = json::object(); for (auto& [k, v] : x.numbers) n[k] = bin(v); m.push_back({{"name", x.name}, {"like", x.like}, {"texture", x.texture}, {"numbers", n}}); } for (auto& x : w.textures) t.push_back({{"name", x.name}, {"width", x.width}, {"height", x.height}, {"format", x.format}, {"mips", x.mips}, {"data", bin(x.data)}}); for (auto& x : w.pieces) r.push_back({{"name", x.name}, {"data", bin(x.data)}, {"follows", x.follows}});
    for (auto& x : w.stages) { json l = json::array(); for (auto& k : x.picks) { json e = json::array(); for (auto& z : k.list) e.push_back(json::array({z.piece, z.on, z.weight})); l.push_back({{"kind", k.kind}, {"list", e}}); } s.push_back({{"name", x.name}, {"picks", l}, {"rest", bin(x.rest)}}); } for (auto& x : w.backdrops) b.push_back({{"prefab", x.prefab}, {"follows", x.follows}, {"off", x.off}});
    return json::to_cbor(json{{"name", w.name}, {"key", w.key}, {"like", w.like}, {"air", w.air}, {"backdrops", b}, {"road", w.road}, {"entrance", bin(w.entrance)}, {"prefabs", p}, {"paints", m}, {"textures", t}, {"pieces", r}, {"stages", s}, {"music", w.music}, {"events", w.events}});
}
bool unpack(const Bytes& data, LostWorld& w) {
    try {
        const json j = json::from_cbor(data); auto bin = [](const json& x) { return Bytes(x.get_binary()); }; w = {}; w.name = j.at("name"); w.key = j.at("key"); w.like = j.at("like"); w.air = j.at("air").get<std::vector<float>>(); w.road = j.at("road"); w.entrance = bin(j.at("entrance")); w.music = j.at("music").get<std::vector<std::string>>(); w.events = j.at("events").get<std::map<std::string, std::vector<std::string>>>();
        for (auto& x : j.at("backdrops")) w.backdrops.push_back({x.at("prefab"), x.at("follows"), x.at("off")}); for (auto& x : j.at("pieces")) w.pieces.push_back({x.at("name"), bin(x.at("data")), x.at("follows").get<std::vector<std::pair<uint32_t, std::string>>>()}); for (auto& x : j.at("textures")) w.textures.push_back({x.at("name"), x.at("width"), x.at("height"), x.at("format"), x.at("mips"), bin(x.at("data"))});
        for (auto& x : j.at("paints")) { NewPaint p{x.at("name"), x.at("like"), x.at("texture"), {}}; for (auto& [k, v] : x.at("numbers").items()) p.numbers[k] = bin(v); w.paints.push_back(std::move(p)); }
        for (auto& x : j.at("prefabs")) { NewPrefab p; p.name = x.at("name"); p.like = x.at("like"); p.id = x.at("id"); p.stock = x.at("stock"); for (auto& y : x.at("parts")) { NewPart q; q.path = y.at("path"); q.mesh = bin(y.at("mesh")); q.place = bin(y.at("place")); q.paint = y.at("paint"); q.on = y.at("on"); for (auto& z : y.at("boxes")) q.boxes.push_back(bin(z)); p.parts.push_back(std::move(q)); } w.prefabs.push_back(std::move(p)); }
        for (auto& x : j.at("stages")) { NewStage s; s.name = x.at("name"); s.rest = bin(x.at("rest")); for (auto& k : x.at("picks")) { NewStage::Picks l; l.kind = k.at("kind"); for (auto& z : k.at("list")) l.list.push_back({z.at(0), z.at(1), z.at(2)}); s.picks.push_back(std::move(l)); } w.stages.push_back(std::move(s)); }
        return true;
    } catch (const std::exception&) { return false; }
}
}  // namespace gru_launcher
