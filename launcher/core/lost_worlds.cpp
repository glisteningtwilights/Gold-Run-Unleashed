#include "lost_worlds.h"
#include "renew.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <nlohmann/json.hpp>

namespace gru_launcher {
using nlohmann::json;
namespace {
const std::string kMain = "resources.assets", kPools = "PrefabPoolsConfig", kThings = "Outfit7.TalkingTomGoldRun.Runner.Placeables", kPainted = "VertexColorEnv", kCode = "Outfit7.TalkingTomGoldRun";
enum Kind { kObject = 1, kPlace = 4, kPaint = 21, kDrawn = 23, kPicture = 28, kShown = 33, kModel = 43, kScript = 114, kClass = 115, kMixer = 243 };   // Unity's numbers
const std::map<std::string, std::string> kRenamed = {{"Outfit7/Runner/VeniceRoad", "Outfit7/Runner/EnvWithTexture"}};   // shaders that do the same under another name today; the player makes the canals flow (old_worlds.cpp)
// Scripts that something in a run can have besides its main one, which are the same today. What is in them: a number (4), a link (P), a list of links (L).
const std::map<std::string, std::string> kBesides = {{"DestructiblePlaceable", ""}, {"VfxToggleAddOn", "L"}, {"RotatingPartsAddOn", "4444L"}, {"PassByAudioAddOn", "P444P444"}};
// Shaders that are gone, most of them for moving water. The game has one that lays up to two pictures over each other and moves them by itself, so it can do nearly the same: which picture, how often it fits (0: as it was), how fast it moves (across: twentieths of a second), its colour, and its mask.
// Water was shown fully or not at all, with a limit for the picture; the picture gets clearer instead (from, to; 0: as it is). order: when it is drawn; light: it only adds light; bends: like the road does further away.
struct Water { const char* shader; const char* picture; float fits[2], moves[2]; const char *colour, *mask; float from, to; bool both_sides; int order; bool light, bends; };
constexpr Water kWater[] = {{"Outfit7/FX/WaterTrail", "_node_2792", {3, 1}, {-60, 0}, "_Color", "", 0.17f, 0.32f, true, -1, false, false}, {"Outfit7/FX/WaterSewer", "_Texture2D", {2.5f, 0.05f}, {0, 0.5f}, "_Tint", "_Mask", 0.12f, 0.3f, false, -1, false, false},
    {"Sprites/Default", "", {1, 1}, {0, 0}, "", "", 0, 0, false, -1, false, false}, {"Outfit7/Runner/SpaceRoad", "_MainTex", {0, 0}, {0, 0}, "", "", 0, 0, false, 4000, true, true}};   // the third one only shows the colours of what is painted with it, foam in Venice
const char *kFlowing = "TransportSelectionShadow_MAT", *kBending = "FX_CarnivalRibbon_MAT";   // the game's materials that use that shader for nothing else
const char* kOneColour = "Outfit7/FX/Fish School";                       // everything in its colour; what is painted with it gets that colour itself, and the usual paint
const std::set<std::string> kControllers = {"SpaceWorldController", "UnderwaterWorldController", "WindLanesWorldController"};   // the game still has these, but no world uses them
const Water* water(const std::string& shader) { for (auto& w : kWater) if (shader == w.shader) return &w; return nullptr; }
const std::string kEngine = "unity default resources";                    // the engine's own file, with a ball and the like: the same in every version
const std::map<std::string, std::string> kMoved = {{"hank2_over_bananapeel", "bananapeel"}};   // prefabs that are still there under another name
const std::map<std::string, std::string> kStandIn = {{"surf-slideMetal.Audio", "SnowBoard-RampLoop.Audio"}, {"surf-metalStart.Audio", "SnowBoard-PipeStart.Audio"}};   // sounds of sliding over boats: those of the snowboard, unless another version has the real ones
constexpr const char* kCityRuns[] = {"Tom1_", "Boss_", "Race_", "TimeTrial_"};   // the starts of the names of what runs in the city are made of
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
size_t room_in(const Bytes& b) {   // where a thing of the runs says how much room it takes up: the first three numbers that are not whole ones. 0: nowhere
    for (size_t i = kNumber + 4; i + 12 <= b.size(); i += 4) { int good = 0; for (size_t k = 0; k < 3; k++) { const float x = get<float>(b, i + 4 * k); good += x > 0.001f && x < 2000; } if (good == 3) return i; if (get<float>(b, i) > 0.001f && get<float>(b, i) < 2000) return 0; }
    return 0; }
Bytes box_of(const GameFiles::At& c) { return Bytes(c.p() + kNumber, c.p() + c.size()); }
float difference(const std::vector<Bytes>& a, const std::vector<Bytes>& b) {   // of boxes, in metres
    if (a.size() != b.size()) return 99; float d = 0; for (size_t i = 0; i < a.size(); i++) for (size_t at = 0; at + 4 <= std::min(a[i].size(), b[i].size()); at += 4) { float x, y; std::memcpy(&x, a[i].data() + at, 4); std::memcpy(&y, b[i].data() + at, 4); if (const float q = std::abs(x - y); std::isfinite(q)) d = std::max(d, q); } return d; }

// The names of a material's numbers and colours, with where their values are and how long those are.
std::map<std::string, std::pair<size_t, size_t>> numbers_in(const Bytes& b) {
    std::vector<std::pair<std::string, size_t>> all; Reader r{b.data(), b.size()}; r.text(); std::vector<size_t> from;
    for (size_t i = r.at; i + 8 <= b.size(); i += 4) { const uint32_t k = get<uint32_t>(b, i); if (k < 3 || k > 60 || i + 4 + k > b.size()) continue; const std::string s(reinterpret_cast<const char*>(b.data() + i + 4), k); if (!std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; })) continue; from.push_back(i); i += (k + 3) / 4 * 4; all.push_back({s, i + 4}); }
    std::map<std::string, std::pair<size_t, size_t>> out; auto exact = [](size_t k) -> size_t { return k >= 28 && k <= 36 ? 28 : k >= 16 && k <= 20 ? 16 : k <= 12 ? 4 : k; };   // the last of its sort has the number of the next sort behind it
    for (size_t i = 0; i + 1 < all.size(); i++) if (all[i].first[0] == '_') out[all[i].first] = {all[i].second, exact(from[i + 1] - all[i].second)}; if (!all.empty() && all.back().first[0] == '_') out[all.back().first] = {all.back().second, exact(b.size() - all.back().second)};
     return out;
}
std::string shader_name(const GameFiles::At& s) {   // the first text in it with a folder, such as "Runner/Env"
    if (s && s.o->type == 48) for (size_t i = 0; i + 8 <= s.size(); i += 4) { Reader r{s.p(), s.size(), i}; const std::string n = r.text(); if (r.ok && n.size() > 5 && n.find('/') != std::string::npos && std::isalpha(static_cast<unsigned char>(n[0])) && std::all_of(n.begin(), n.end(), [](unsigned char c) { return std::isalnum(c) || c == '/' || c == ' ' || c == '_' || c == '-'; })) return n; } return ""; }
// A floor of which one side was painted and the other was forgotten and is black: nobody saw it on a phone, but a wide window shows it. It gets the colour of its mirror image.
void paint_forgotten(Bytes& mesh) {
    Shape s; if (!read_shape(mesh, s)) return; auto black = [&](uint32_t i) { return !(s.colours[i] & 0xffffff); }; auto near = [](float a, float b) { return std::abs(a - b) < 0.02f; }; std::vector<uint32_t> forgotten, painted;
    for (size_t i = 0; i + 2 < s.corners.size(); i += 3) { const uint32_t* c = &s.corners[i]; float a[3], b[3], x[3]; for (int k = 0; k < 3; k++) { a[k] = s.places[c[1] * 3 + size_t(k)] - s.places[c[0] * 3 + size_t(k)]; b[k] = s.places[c[2] * 3 + size_t(k)] - s.places[c[0] * 3 + size_t(k)]; }
        for (int k = 0; k < 3; k++) x[k] = a[(k + 1) % 3] * b[(k + 2) % 3] - a[(k + 2) % 3] * b[(k + 1) % 3]; if (x[0] * x[0] + x[1] * x[1] + x[2] * x[2] < 0.36f) continue;   // only what is larger than 0.3 square metres
        if (black(c[0]) && black(c[1]) && black(c[2])) forgotten.insert(forgotten.end(), c, c + 3); else if (!black(c[0]) && !black(c[1]) && !black(c[2])) painted.insert(painted.end(), c, c + 3); }
    bool any = false; for (size_t i = 0; i < forgotten.size(); i += 3) { uint32_t colour[3]; int found = 0; for (size_t k = 0; k < 3; k++) { const float* p = &s.places[forgotten[i + k] * 3]; for (uint32_t j : painted) if (const float* q = &s.places[j * 3]; near(p[0], -q[0]) && near(p[1], q[1]) && near(p[2], q[2])) { colour[k] = s.colours[j]; found++; break; } }
        if (found == 3) for (size_t k = 0; k < 3; k++) { s.colours[forgotten[i + k]] = colour[k]; any = true; } }
    if (any) mesh = make_mesh(Reader{mesh.data(), mesh.size()}.text(), s);
}
// Where the number is that says when a material is drawn; 0 if it cannot be told.
size_t order_in(const Bytes& b, bool now) { Reader r{b.data(), b.size()}; r.text(); r.skip(12); if (now) { for (int i = 0; i < 2; i++) for (uint32_t n = r.count(100); n--;) r.text(); } else r.text(); r.skip(8); const int32_t v = get<int32_t>(b, r.at); return r.ok && v >= -1 && v <= 5000 ? r.at : 0; }
GameFiles::At road_of(GameFiles& files, const GameFiles::At& world, size_t& at) {   // the last material, and from which speed it is a fast stretch
    for (size_t i = world.size() / 4 * 4 - 16; i > kNumber; i -= 4) { float speed; std::memcpy(&speed, world.p() + i + 12, 4); if (!(speed >= 5 && speed <= 100)) continue; if (const auto a = files.follow(world, i); a && a.o->type == kPaint) { at = i; return a; } } return {};
}

// In a world's settings: a colour, three distances (four in 2020), how the ground bends (twice in 2020) and four more numbers; then the backdrops.
bool air_in(const uint8_t* p, size_t n, bool now, size_t& at, std::vector<float>& air) {
    const size_t count = now ? 15 : 20; for (size_t i = 32; i + 4 * count + 4 <= n; i += 4) {
        float q[20]; std::memcpy(q, p + i, 4 * count); const float* bend = q + (now ? 7 : 8); uint32_t backdrops; std::memcpy(&backdrops, p + i + 4 * count, 4);
        if (q[3] != 1 || !std::all_of(q, q + 3, [](float x) { return x >= 0 && x <= 1; }) || q[0] + q[1] < 0.1f || q[4] < 1.5f || q[4] >= q[5] || !std::all_of(q + 4, q + (now ? 7 : 8), [](float x) { return x >= 1.5f && x <= 1000; }) || !backdrops || backdrops > 8 || std::abs(bend[0]) > 200 || std::abs(bend[1]) > 200) continue;
        if (std::any_of(bend, static_cast<const float*>(q + count), [](float x) { uint32_t whole; std::memcpy(&whole, &x, 4); return whole != 1 && (!std::isfinite(x) || (x != 0 && (std::abs(x) < 1e-6f || std::abs(x) > 1e4f))); })) continue;   // one of them is a switch
        at = i; if (now) air.assign(q, q + 15); else { air.assign(q, q + 6); air.push_back(q[7]); air.insert(air.end(), q + 8, q + 12); air.insert(air.end(), q + 16, q + 20); } return true; }
    return false;
}
}  // namespace

const std::vector<Ride>& rides() { static const std::vector<Ride> v = {{11, 2, 8, "Surfboard", "OlympicWorld", "surfboard", true}, {16, -1, 3, "Cart", "AncientWorld", "mine cart", true},
    {11, 0, 7, "", "OlympicWorld", "snowboard", true}, {11, 1, 2, "", "SantaWorld", "skateboard", true}, {14, -1, 6, "", "SantaWorld", "wingsuit", true}, {18, -1, 5, "", "SantaWorld", "swimming gear", true}, {20, -1, 4, "", "SantaWorld", "spacesuit", true}}; return v; }

std::map<std::string, std::pair<int32_t, int64_t>> resource_paths(const Bytes& b, const UnityFile& f) {
    std::map<std::string, std::pair<int32_t, int64_t>> out; for (auto& o : f.objects) if (o.type == 147) { uint64_t at = o.start + 4; for (uint32_t n = get<uint32_t>(b, o.start); n--;) { if (at + 4 > b.size()) break; const uint32_t k = get<uint32_t>(b, at); if (at + 4 + k > b.size()) break; const std::string path(reinterpret_cast<const char*>(b.data() + at + 4), k); at += 4 + (k + 3) / 4 * 4; if (at + 12 > b.size()) break; out[path] = {get<int32_t>(b, at), get<int64_t>(b, at + 4)}; at += 12; } } return out;
}
const GameFiles::One* GameFiles::open(const std::string& file) {
    if (auto i = have_.find(file); i != have_.end()) return i->second.bytes ? &i->second : nullptr; One& o = have_[file];
    try { const Bytes& b = get_(file); if (b.empty()) return nullptr; o.f = read_unity_file(b.data(), b.size()); o.bytes = &b;
        if (o.f.engine == 5 || o.f.engine == 2018 || o.f.engine == 2019 || o.f.engine == 2021 || o.f.engine == 2022) { o.old = o.f.engine == 5; o.older = bring_up_to_date(b, o.f, [&](const std::string& in, int64_t id) { return class_in(in.empty() ? file : last_part(in), id); },
            [&, paths = std::map<std::string, std::pair<int32_t, int64_t>>(), list = UnityFile()](const std::string& path) mutable { if (paths.empty()) { const Bytes& m = get_("globalgamemanagers"); list = read_unity_file(m.data(), m.size()); paths = resource_paths(m, list); } const auto x = paths.find(small(path)); if (x == paths.end() || x->second.first < 1 || size_t(x->second.first) > list.others.size() || last_part(list.others[size_t(x->second.first) - 1]) != file) return int64_t(0); return x->second.second; }); o.f = o.older.f; o.bytes = &o.older.bytes; }
        for (auto& x : o.f.objects) o.by[x.id] = &x; return &o; } catch (const std::exception&) { o.bytes = nullptr; return nullptr; }
}
std::string GameFiles::class_in(const std::string& file, int64_t id) {
    auto i = names_.find(file); if (i == names_.end()) { i = names_.emplace(file, std::map<int64_t, std::string>()).first; try { const Bytes& b = get_(file); if (!b.empty()) for (auto& x : read_unity_file(b.data(), b.size()).objects) if (x.type == kClass) { Reader r{b.data() + x.start, x.size}; i->second[x.id] = r.text(); } } catch (const std::exception&) {} }
    const auto n = i->second.find(id); return n == i->second.end() ? "" : n->second;
}
GameFiles::At GameFiles::at(const std::string& file, int64_t id) { At a; a.file = file; a.in = id ? open(file) : nullptr; if (a.in) if (auto o = a.in->by.find(id); o != a.in->by.end()) a.o = o->second; return a; }
GameFiles::At GameFiles::follow(const At& from, size_t offset) {
    if (!from || offset + 12 > from.size()) return {}; int32_t where; int64_t id; std::memcpy(&where, from.p() + offset, 4); std::memcpy(&id, from.p() + offset + 4, 8);
    if (where < 0 || size_t(where) > from.in->f.others.size() || id <= 0) return {}; return at(where ? last_part(from.in->f.others[size_t(where) - 1]) : from.file, id);
}
std::string GameFiles::script(const At& o) {
    if (o && o.in->old) { const auto n = o.in->older.classes.find(o.o->id); return n == o.in->older.classes.end() ? "" : n->second; } const At s = follow(o, 16); return s && s.o->type == kClass ? name_of(s) : "";
}

// ---- pieces of runs ----
// 2024: nearly as now.
static Bytes piece_from_2021(const uint8_t* object, size_t size, Follows& follows) {
    follows.clear(); Reader r{object, size, kName}; const std::string name = r.text(); const size_t from = r.at; r.skip(size_t(r.count(5000)) * 8); if (!r.ok) return {}; size_t list = 0, lanes = 0; uint32_t count = 0;
    for (size_t at = r.at; at + 40 < size && !list; at += 4) { Reader h{object, size, at}; if (h.take<int32_t>() != 2 || h.take<uint32_t>() > 5000) continue; h.skip(8); const std::string kind = h.text(); if (!h.ok || !ends(kind, "Reference")) continue; h.text(); if (h.text() == kCode) list = at; }
    for (size_t at = r.at; at + 28 <= list && !lanes; at += 4) { Reader l{object, list, at}; count = l.take<uint32_t>(); if (count && count < 9 && l.take<float>() == -1 && l.take<int32_t>() == -1 && l.take<int32_t>() == -1 && l.take<int32_t>() == 1) lanes = at; } if (!list || !lanes) return {};
    Bytes o; put_text(o, name); o.insert(o.end(), object + from, object + lanes); put(o, -1.0f); put(o, uint32_t(0)); const size_t moved = o.size(); o.insert(o.end(), object + lanes, object + list);   // how often players fail there, and whether it is only for beginners, are new
    Reader e{object, list, lanes + 4 + count * 24}; const uint32_t today = uint32_t(lanes - kName); for (uint32_t i = e.count(100); i--;) e.skip(size_t(e.count(5000)) * 8); for (uint32_t i = e.count(1000); i--;) { if (e.take<int32_t>()) return {}; follows.push_back({uint32_t(moved + e.at - 4 - lanes), e.take<int64_t>()}); } if (!e.ok || (e.at != list && e.at + 12 != list)) return {};
    if (e.at != list) { for (auto& f : follows) f.first = f.first - uint32_t(moved) + today; return Bytes(object + kName, object + size); }   // 2025: as today already
    for (int i = 0; i < 3; i++) put(o, uint32_t(0)); o.insert(o.end(), object + list, object + size); return o;
}
Bytes piece_from_2020(const uint8_t* object, size_t size, Follows& follows) {
    if (Bytes b = piece_from_2021(object, size, follows); !b.empty()) return b;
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
// The material of the current game that has the most in common with one of the other version, of those that are asked for.
std::string most_alike(const GameFiles::At& m, const NowGame& now, const std::function<bool(const GameFiles::At&)>& asked) {
    const auto want = numbers_in(m.bytes()); std::string best; size_t most = 0;
    for (auto& [k, id] : now.materials) { const auto a = now.files.at(kMain, id); if (!a || !asked(a)) continue; size_t same = 1; for (auto& [x, v] : numbers_in(a.bytes())) if (auto w = want.find(x); w != want.end() && w->second.second == v.second && (v.second == 28 ? (get<int64_t>(a.bytes(), v.first + 4) != 0) == (get<int64_t>(m.bytes(), w->second.first + 4) != 0) : std::equal(a.p() + v.first, a.p() + v.first + v.second, m.p() + w->second.first))) same++; if (same > most) { most = same; best = k; } }
    return best;
}
bool copy_paint(GameFiles& old, const GameFiles::At& m, const FindBytes& other, NewPaint& p, LostWorld& w, std::string& picture) {   // its numbers and pictures
    const Bytes b = m.bytes(); auto cut = [&](size_t from, size_t to) { return Bytes(b.begin() + std::ptrdiff_t(from), b.begin() + std::ptrdiff_t(to)); };
    for (auto& [k, v] : numbers_in(b)) if (v.second == 4 || v.second == 16) p.numbers[k] = cut(v.first, v.first + v.second); else if (v.second == 28) if (const auto t = old.follow(m, v.first); t && t.o->type == kPicture) {
        picture = name_of(t); p.pictures[k] = {picture, cut(v.first + 12, v.first + 28)}; Texture x; if (std::any_of(w.textures.begin(), w.textures.end(), [&](const Texture& y) { return y.name == picture; })) continue; if (!read_texture(t.p(), t.size(), other, x)) return false; w.textures.push_back(std::move(x)); }
    return true;
}
}  // namespace
namespace { std::vector<int> triggers_in(const Bytes& piece) {   // what starts and ends in it
    std::vector<int> out; for (size_t i = 0; i + 40 < piece.size(); i += 4) { Reader h{piece.data(), piece.size(), i}; if (h.text() != "RunnerTriggerProxyReference" || !h.ok) continue; h.text(); h.text(); h.skip(28); out.push_back(h.take<int32_t>()); } return out; } }
bool read_stage(const uint8_t* p, size_t n, bool now, const std::function<std::string(int64_t)>& piece, NewStage& out, bool early) {
    Reader r{p, n, kName}; out = {}; out.name = r.text(); size_t lists = 8;
    if (early) for (const size_t k : {9, 6, 8}) {   // 2017 to 2018: how many there are shows in how long it is; the last form had no curve behind them yet
        Reader x{p, n, r.at}; for (size_t i = 0; i < k; i++) { x.skip(size_t(x.count(1000)) * 20); x.skip(4); } if (k != 8) x.skip(size_t(x.count(100)) * 16); if (x.ok && x.at == n) { lists = k; break; } if (k == 8) return false; }
    for (size_t k = 0; k < lists; k++) {   // each for another moment of the run
        NewStage::Picks l; for (uint32_t i = r.count(1000); i--;) { NewStage::Pick x; if (r.take<int32_t>()) return false; const int64_t id = r.take<int64_t>(); if (id) { x.piece = piece(id); if (x.piece.empty()) return false; } x.on = r.take<int32_t>(); x.weight = r.take<int32_t>(); if (now) r.take<int32_t>(); l.list.push_back(x); } l.kind = r.take<int32_t>(); if (!r.ok) return false; out.picks.push_back(l); }
    if (early) {   // what to run normally, on the way out, after that, with the robber, into a side world, at the finish; there were hard and easy ones besides
        const std::vector<int> to = lists == 6 ? std::vector<int>{0, 2, 3, 4, 6, 7} : std::vector<int>{0, 0, 0, 2, 2, 3, 4, 6, 7}; std::vector<NewStage::Picks> now_as(8); for (auto& l : now_as) l.kind = 1;
        for (size_t k = 0; k < out.picks.size(); k++) { auto& l = now_as[size_t(to[k])]; if (l.list.empty()) l.kind = out.picks[k].kind; l.list.insert(l.list.end(), out.picks[k].list.begin(), out.picks[k].list.end()); } out.picks = now_as; if (lists == 8) out.rest = Bytes(4, 0); else out.rest = r.rest(); return r.ok; }
    out.rest = r.rest(); return r.ok;
}
Bytes write_stage(const NewStage& s, const std::function<int64_t(const std::string&)>& piece) {
    Bytes o; put_text(o, s.name); for (auto& l : s.picks) { put(o, uint32_t(l.list.size())); for (auto& x : l.list) { const int64_t id = x.piece.empty() ? 0 : piece(x.piece); if (!id && !x.piece.empty()) return {}; put_ref(o, id); put(o, x.on); put(o, x.weight); put(o, x.weight); } put(o, l.kind); } put_bytes(o, s.rest); return o;   // the weight for beginners is always the same one
}

// ---- sounds ----
bool take_sound(GameFiles& old, const GameFiles::At& event, const std::string& as, const std::string& folder, const NowGame& now, NewSound& out) {
    using At = GameFiles::At; out = {}; out.name = as; std::vector<std::string> was = music_paths(event.p(), event.size()), is = was; if (was.empty()) return false; if (!folder.empty()) for (auto& p : is) p = folder + last_part(p); for (size_t i = 0; i < was.size(); i++) out.paths.push_back({is[i], was[i]});
    // Whether it is laid out like today's: then one of today's with as many recordings has the same size, but for the texts in them.
    auto bare = [](const At& a) { size_t n = a.size() - (name_of(a).size() + 3) / 4 * 4; for (auto& p : music_paths(a.p(), a.size())) n -= (p.size() + 3) / 4 * 4; return n; }; const std::string mine = name_of(event); const auto* game = now.files.open(kMain); bool same = false; size_t alike = 0;
    for (auto& o : game->f.objects) if (o.type == kScript && o.size > 200 && o.size < 9000) { const At a{kMain, game, &o}; const std::string n = name_of(a); if (!ends(n, ".Audio")) continue; const auto plays = music_paths(a.p(), a.size()); if (plays.size() == was.size()) same = same || (!event.in->old && bare(a) == bare(event)); size_t k = 0; while (k < n.size() && k < mine.size() && n[k] == mine[k]) k++; if (!plays.empty() && k + 1 > alike) { alike = k + 1; out.like = n; } }
    if (!same) return !out.like.empty(); out.like.clear();
    Bytes b = renamed(with_music(event.p(), event.size(), is), kName, as); for (size_t i = kNumber; i + 12 <= b.size(); i += 4) { const int32_t in = get<int32_t>(b, i); if (in < 1 || size_t(in) > event.in->f.others.size()) continue; const At to = old.at(last_part(event.in->f.others[size_t(in) - 1]), get<int64_t>(b, i + 4)); if (!to || (to.o->type != kScript && to.o->type != kMixer)) continue; const std::string whose = name_of(to); if (whose.size() > 3) { out.links.push_back({uint32_t(i - kName), whose}); i += 8; } }
    out.data.assign(b.begin() + kName, b.end()); return true;
}

// ---- out of the older version ----
bool find_lost_world(const LostKind& kind, GameFiles& old, const std::string& settings, const WhereThings& parts, const FindBytes& other, const NowGame& now, const Report& tell, LostWorld& w) {
    using At = GameFiles::At; auto say = [&](const std::string& s) { if (tell) tell("  " + kind.name + ": " + s); }; auto no = [&](const std::string& s) { say(s); return false; };
    w = {}; w.name = kind.world; w.key = small(kind.world); const auto* home = old.open(settings); const auto* game = now.files.open(kMain); if (!home || !game) return no("its settings cannot be read");
    auto named = [](GameFiles& files, const std::string& file, int type, const std::string& name) { At a; if (const auto* in = files.open(file)) for (auto& o : in->f.objects) if (o.type == type) { At x{file, in, &o}; if (name_of(x) == name) return x; } return a; };
    const At mine = kind.number ? At{settings, home, &home->f.objects.at(0)} : named(old, settings, kScript, w.name); if (!mine) return no("its settings are not there");
    const bool things = !kind.things.empty(); At entrance, road, like; size_t road_at = 0, now_at = 0, at = 0; std::map<std::string, At> pieces; std::set<int32_t> used; std::set<std::string> files;
    if (things) { w.like = kind.number ? kind.world : "Global"; for (auto& [n, x] : kind.things) if (auto i = parts.by_name.find(n); i != parts.by_name.end()) files.insert(i->second.begin(), i->second.end()); } else {
    for (size_t i = mine.size() / 4 * 4; i >= kNumber + 12 && !entrance; i -= 4) if (const At a = old.follow(mine, i - 12); a && a.o->type == kModel && has(small(name_of(a)), "entrance")) entrance = a; if (!entrance) return no("it is not a side world");
    road = road_of(old, mine, road_at); if (!road || road_at + 48 > mine.size()) return no("its road cannot be read");
    w.rules.assign(mine.p() + road_at + 16, mine.p() + road_at + (mine.in->old ? 24 : 48)); if (mine.in->old) for (int32_t x : {1, 1, 0, 0, 0, 0}) put(w.rules, x);   // the rest came later: one looks back, the robber is there, no board, nowhere else to fall to
    if (road_at > 28) { const Bytes b(mine.p() + road_at - 28, mine.p() + road_at - 4); bool good = true; for (size_t k = 0; k < 6; k++) { const float x = get<float>(b, k * 4); good &= x > -300 && x < 300; } for (size_t k = 0; k < 6; k += 2) good &= get<float>(b, k * 4) > get<float>(b, k * 4 + 4); if (good) w.change = b; }
    if (!mine.in->old && mine.size() - road_at == 96) { w.rules.resize(16); put(w.rules, int32_t(starts(w.name, "Skate") ? 1 : 0)); for (int k = 0; k < 3; k++) put(w.rules, get<float>(Bytes(mine.p() + road_at + 32, mine.p() + road_at + 44), size_t(k) * 4)); }   // 2019: which board it is came later, there were only two
    // The stretches of its runs and the pieces they are made of.
    auto stages_of = [](GameFiles& files, const At& world) { std::map<std::string, At> out; for (size_t i = kNumber; i + 12 <= world.size(); i += 4) if (const At a = files.follow(world, i); a && a.o->type == kScript && files.script(a) == "LevelBlockEntry") out[name_of(a)] = a; return out; };
    const auto stages = stages_of(old, mine);
    for (auto& [n, a] : stages) { NewStage s; if (!read_stage(a.p(), a.size(), false, [&](int64_t id) { const At p = old.at(a.file, id); const std::string name = p ? name_of(p) : ""; if (!name.empty()) pieces[name] = p; return name; }, s, mine.in->old) && !read_stage(a.p(), a.size(), true, [&](int64_t id) { const At p = old.at(a.file, id); const std::string name = p ? name_of(p) : ""; if (!name.empty()) pieces[name] = p; return name; }, s)) return no(n + " cannot be read"); w.stages.push_back(s); }
    std::set<std::string> done; for (bool more = true; more;) { more = false; for (auto& [n, a] : std::map<std::string, At>(pieces)) if (done.insert(n).second) {   // and those that are only named by others
        NewPiece p; p.name = n; Follows follows; p.data = piece_from_2020(a.p(), a.size(), follows); if (p.data.empty()) return no(n + " cannot be read"); const auto in = used_in(p.data); used.insert(in.begin(), in.end()); more = true;
        for (auto& [where, id] : follows) { const At f = old.at(a.file, id); const std::string next = f ? name_of(f) : ""; if (id && next.empty()) return no(n + " cannot be read"); p.follows.push_back({where, next}); if (f) pieces.emplace(next, f); } w.pieces.push_back(std::move(p)); } }

    // What one rides on there.
    const Ride* ride = nullptr; const int board = get<int32_t>(w.rules, 16); for (auto& p : w.pieces) for (int t : triggers_in(p.data)) for (auto& r : rides()) if (!ride && r.trigger == t && (r.board < 0 || r.board == board)) ride = &r;
    if (!ride) for (auto& p : w.pieces) for (int t : triggers_in(p.data)) for (auto& r : rides()) if (r.trigger == t) return no("one goes there with something else than one's feet, which is not possible yet");
    if (ride && !ride->known) return no("one goes there with a " + std::string(ride->name) + ", which is not possible yet");
    if (ride) { w.ride = ride->prop; w.vehicle = ride->vehicle; } w.like = ride ? ride->like : named(now.files, kMain, kScript, kind.world) && now.pools.count(kind.world) ? kind.world : "SantaWorld"; like = named(now.files, kMain, kScript, w.like); if (!like) return no("the current game has no " + w.like);
    for (auto& [n, a] : stages_of(now.files, like)) if (std::none_of(stages.begin(), stages.end(), [&](auto& s) { return after_first(s.first) == after_first(n); })) return no("it has nothing like " + n);

    // Its prefabs: those in the pieces that the current game does not have, and the backdrops.
    auto files_with = [&](int32_t id) { if (auto i = parts.by_number.find(id); i != parts.by_number.end()) files.insert(i->second.begin(), i->second.end()); }; for (auto& p : w.pieces) for (size_t i : prefab_numbers(p.data)) files_with(get<int32_t>(p.data, i));
    if (!air_in(mine.p(), mine.size(), false, at, w.air)) return no("its fog cannot be read");
    { Reader r{mine.p(), mine.size(), at + 80}; for (uint32_t i = r.count(8); i--;) { if (const At g = old.follow(mine, r.at)) files.insert(g.file); r.skip(24); } } }
    std::map<std::string, At> shared; std::map<std::string, std::map<int64_t, const std::vector<Part>*>> outer; std::map<std::string, Prefabs> prefabs_in; for (auto& f : files) if (const auto* in = old.open(f)) { auto& list = prefabs_in[f] = prefabs(*in->bytes, in->f, [](const std::string&) { return true; }); for (auto& [n, p] : list) { outer[f][p[0].object] = &p; if (now.prefabs.count(n)) shared.emplace(n, old.at(f, p[0].object)); } }
    std::map<int32_t, At> roots; for (auto& [f, list] : outer) { const auto* in = old.open(f); for (auto& o : in->f.objects) if (o.type == kScript && o.size > 36) { At a{f, in, &o}; const Bytes start(a.p(), a.p() + 36); if (get<uint32_t>(start, kName)) continue; if (const int32_t id = get<int32_t>(start, kNumber); (mine.in->old || things ? std::abs(int64_t(id)) > 99999 : used.count(id) != 0) && !get<int32_t>(start, 0)) if (auto g = list.find(get<int64_t>(start, 4)); g != list.end()) roots.emplace(id, a); } }
    std::set<int32_t> known; std::map<int64_t, int32_t> number_of; for (auto& o : game->f.objects) if (o.type == kScript && o.size > 36) { At a{kMain, game, &o}; const Bytes start(a.p(), a.p() + 36); if (get<uint32_t>(start, kName)) continue; const int32_t id = get<int32_t>(start, kNumber); known.insert(id); if (std::abs(int64_t(id)) > 99999) number_of.emplace(get<int64_t>(start, 4), id); }
    auto name_at = [&](const At& g) { Reader r{g.p(), g.size()}; r.skip(size_t(r.count(100)) * 12 + 4); return small(r.text()); };
    if (kind.number) {
        std::map<int32_t, At> there; for (auto& [id, a] : roots) if (kind.things.count(name_at(old.follow(a, 0)))) { there.emplace(kind.number, a); break; }
        roots = std::move(there); if (roots.empty() || known.count(kind.number)) return no("it cannot be read");
    } else if (things) {
        std::map<int32_t, At> there; for (auto& [id, a] : roots) if (auto t = kind.things.find(name_at(old.follow(a, 0))); t != kind.things.end()) if (auto n = now.prefabs.find(t->second); n != now.prefabs.end()) if (auto x = number_of.find(n->second[0].object); x != number_of.end() && !w.instead.count(x->second)) { if (known.count(id)) return no("the current game has the number of " + t->first); there.emplace(id, a); w.instead[x->second] = id; }
        roots = std::move(there); if (roots.empty()) return no("its things cannot be read");
    } else if (mine.in->old) {   // all prefabs had other numbers then; those that are still there go by their names
        std::map<int32_t, int32_t> today; for (auto& [id, a] : roots) { const At g = old.follow(a, 0); Reader r{g.p(), g.size()}; r.skip(size_t(r.count(100)) * 12 + 4); std::string name = small(r.text()); if (auto m = kMoved.find(name); m != kMoved.end()) name = m->second;
            if (auto n = now.prefabs.find(name); n != now.prefabs.end()) if (auto x = number_of.find(n->second[0].object); x != number_of.end()) today[id] = x->second; }
        used.clear(); for (auto& p : w.pieces) { for (size_t at : prefab_numbers(p.data)) if (auto t = today.find(get<int32_t>(p.data, at)); t != today.end()) set(p.data, at, t->second); const auto in = used_in(p.data); used.insert(in.begin(), in.end()); }
        std::map<int32_t, At> there; for (auto& [id, a] : roots) if (used.count(id) && !today.count(id)) there.emplace(id, a); roots = std::move(there); }
    for (int32_t id : used) if (!known.count(id) && !roots.count(id)) return no("something in its runs is not in either version (" + std::to_string(id) + ")");
    std::vector<std::pair<At, int32_t>> want; for (auto& [id, a] : roots) if (!known.count(id)) want.push_back({old.follow(a, 0), id});
    if (!things) { Reader r{mine.p(), mine.size(), at + 80}; for (uint32_t i = r.count(8); i--;) { const At g = old.follow(mine, r.at); r.skip(12); Backdrop b; b.follows = r.take<float>(); b.off = r.take<float>(); r.skip(4); if (!g || !outer[g.file].count(g.o->id)) return no("a backdrop cannot be read"); Reader t{g.p(), g.size()}; t.skip(size_t(t.count(100)) * 12 + 4); b.prefab = t.text(); w.backdrops.push_back(b); want.push_back({g, 0}); } }

    // The audio events its things play, and which of those the current game has.
    std::set<std::string> now_events; std::map<std::string, At> heard; for (auto& o : game->f.objects) if (o.type == kScript && o.size > 200) if (const std::string n = name_of(At{kMain, game, &o}); ends(n, ".Audio")) now_events.insert(n);
    auto played = [](GameFiles& files, const Node& n) { std::vector<At> out; for (auto& c : n.parts) if (c.o->type == kScript && !box(files, c)) for (size_t i = kName; i + 12 <= c.size(); i += 4) if (const At a = files.follow(c, i); a && a.o->type == kScript && ends(name_of(a), ".Audio")) { out.push_back(a); i += 8; } return out; };

    // For each the one of the current game that has the same parts, best of the same name, else what one runs into has to be alike.
    std::map<std::string, std::multiset<std::string>> now_kinds; for (auto& [n, p] : now.prefabs) if (const auto t = tree(now.files, now.files.at(kMain, p[0].object)); !t.empty()) now_kinds[n] = kinds(now.files, t[0]);
    auto bare = [](std::string s, const std::string& t) { for (const std::string& x : {t + "_", "_" + t, t}) if (const size_t p = s.find(x); p != std::string::npos) { s.erase(p, x.size()); break; } return s; };
    // What the names of its own things have in them, and those of the world it is made after.
    auto tag_of = [](const std::set<std::string>& names) { std::map<std::string, int> seen; for (auto& n : names) { std::set<std::string> words; std::string x; for (char c : n + "_") if (c != '_') x += c; else { if (x.size() > 3) words.insert(x); x.clear(); } for (auto& y : words) seen[y]++; }
        std::string best; for (auto& [x, k] : seen) if (best.empty() || k > seen[best]) best = x; return best; };
    std::set<std::string> names, others; for (auto& [g, id] : want) names.insert(name_at(g)); const auto pool = now.pools.find(w.like), everywhere = now.pools.find("Global"); if (pool != now.pools.end()) for (auto& n : pool->second) if (everywhere == now.pools.end() || !everywhere->second.count(n)) others.insert(n);
    const std::string tag = tag_of(names), like_tag = tag_of(others); say("named " + tag + ", made after " + w.like + " (" + like_tag + ")");
    // New materials, each with the one it is made after: one with the same shader.
    std::map<std::string, std::pair<At, std::string>> paints; std::map<int64_t, std::string> shaders; auto shader_of = [&](GameFiles& files, const At& m) { Reader r{m.p(), m.size()}; r.text(); const At x = files.follow(m, r.at); if (!x) return std::string(); if (&files != &now.files) return shader_name(x); auto [i, fresh] = shaders.emplace(x.o->id, ""); if (fresh) i->second = shader_name(x); return i->second; };
    auto can_paint = [&](const At& m, const std::string& after) {
        const std::string n = name_of(m); if (now.materials.count(n) || paints.count(n)) return true; std::string shader = shader_of(old, m); if (shader.empty()) return false; if (const Water* flow = water(shader); flow && now.materials.count(flow->bends ? kBending : kFlowing)) { paints[n] = {m, flow->bends ? kBending : kFlowing}; return true; } if (auto same = kRenamed.find(shader); same != kRenamed.end()) shader = same->second; if (auto a = now.materials.find(after); a != now.materials.end() && shader_of(now.files, now.files.at(kMain, a->second)) == shader) { paints[n] = {m, after}; return true; }
        const std::string best = most_alike(m, now, [&](const At& a) { return shader_of(now.files, a) == shader; }); if (best.empty()) { say(n + " needs a shader the game no longer has: " + shader); return false; } paints[n] = {m, best}; return true; };

    // A prefab taken over part by part, with its scripts translated: they are the same as they were, but for the order in which things stand.
    auto script_id = [&](const At& c, const std::string& was, const std::string& is) { if (const auto* f = c.o->type == kScript ? old.open(c.file) : nullptr) for (auto& t : f->f.scripts) { const At x = old.at(t.file ? last_part(f->f.others[size_t(t.file) - 1]) : c.file, t.script); if (x && name_of(x) == was) w.script_ids[is] = t.id; } };
    auto build = [&](NewPrefab& o, const std::vector<Node>& nodes, const std::map<int64_t, const Part*>& seen) {
        struct Own { int kind, part, index; }; std::map<int64_t, Own> own; std::set<std::string> gone; std::vector<const Node*> kept; std::vector<At> bent; const bool vehicle = !o.id && o.name == w.vehicle;
        for (auto& n : nodes) {   // what cannot be taken over is left out, unless it is the whole
            bool good = std::none_of(gone.begin(), gone.end(), [&](const std::string& g) { return starts(n.path, g + "/"); }); std::string why; NewPart p; p.path = n.path; const Part& q = *seen.at(n.thing.o->id); int boxes = 0, scripts = 0; std::vector<std::pair<int64_t, Own>> mine; const int here = int(o.parts.size());
            for (auto& c : n.parts) { const int type = c.o->type; if (type == kShown || type == kDrawn) mine.push_back({c.o->id, {type, here, 0}}); else if (box(old, c)) { p.boxes.push_back(box_of(c)); mine.push_back({c.o->id, {kScript, here, boxes++}}); } else if (type == kScript || type == kMotion || type == kTrail || type == kSparks || type == kSparksDrawn) mine.push_back({c.o->id, {-1, here, scripts++}}); else if (type == kSkinned) bent.push_back(c); else { good = false; why = "it has something of kind " + std::to_string(type); } }
            if (good && q.mesh.id && q.material.id) { const At m = old.at(q.mesh.file.empty() ? n.thing.file : last_part(q.mesh.file), q.mesh.id), paint = old.at(q.material.file.empty() ? n.thing.file : last_part(q.material.file), q.material.id); if (m) p.mesh = convert_mesh(m.p(), m.size(), other); if (paint) p.paint = name_of(paint); if (p.mesh.empty()) { good = false; why = "its model cannot be read"; } else if (Shape one; paint && shader_of(old, paint) == kOneColour && now.materials.count(kPainted) && read_shape(p.mesh, one)) { const Bytes v = paint.bytes(); uint32_t colour = 0; for (auto& [k, at] : numbers_in(v)) if (k == "_Color" && at.second == 16) for (size_t i = 0; i < 4; i++) colour |= uint32_t(std::clamp(get<float>(v, at.first + 4 * i), 0.0f, 1.0f) * 255 + 0.5f) << 8 * i; for (auto& c : one.colours) c = colour | 0xff000000; p.mesh = make_mesh(last_part(n.path), one); p.paint = kPainted; }
                else if (!paint || !can_paint(paint, "")) { good = false; why = "it cannot be painted"; } else if (water(shader_of(old, paint)) && !repeat_places(p.mesh)) say(o.name + n.path + ": its mask is left out"); }
            if (!good) { if (!why.empty()) say(o.name + n.path + " is left out: " + why); if (n.path.empty()) return no(o.name + " cannot be built"); gone.insert(n.path); continue; }
            { Reader g{n.thing.p(), n.thing.size()}; g.skip(size_t(g.count(100)) * 12); p.layer = g.take<int32_t>(); p.name = g.text(); p.tag = g.take<uint16_t>(); } p.on = q.on; if (n.place) { p.place.assign(n.place.p() + 12, n.place.p() + 52); mine.push_back({n.place.o->id, {kPlace, here, 0}}); } mine.push_back({n.thing.o->id, {kObject, here, 0}}); own.insert(mine.begin(), mine.end()); kept.push_back(&n); o.parts.push_back(std::move(p)); }
        for (auto& c : bent) {   // a model that moves with one bone is a plain one that is on that bone
            const Renewed r = renew(kSkinned, c.p(), c.size(), c.in->f.engine); if (r.links.size() != 7) { say(o.name + ": a model that bends is left out"); continue; } const At paint = old.follow(c, r.links[0].second), m = old.follow(c, r.links[4].second), bone = old.follow(c, r.links[5].second); const auto on = bone ? own.find(bone.o->id) : own.end();
            NewPart p; if (m) p.mesh = convert_mesh(m.p(), m.size(), other, p.place); if (on == own.end() || p.mesh.empty() || p.place.size() != 40 || !paint || !can_paint(paint, "")) { say(o.name + ": a model that bends is left out"); continue; }
            p.path = o.parts[size_t(on->second.part)].path + "/" + small(name_of(m)); p.name = name_of(m); p.paint = name_of(paint); p.layer = o.parts[size_t(on->second.part)].layer; o.parts.push_back(std::move(p)); }
        for (size_t k = 0; k < kept.size(); k++) for (auto& c : kept[k]->parts) if (own.count(c.o->id) && own.at(c.o->id).kind == -1) {
            NewScript s; Bytes& b = s.data; auto link = [&](const At& to, NewLink& l) {   // to what is on the prefab itself, a material, or a script object with a name
                if (!to) return false; if (to.file == kept[k]->thing.file) if (auto i = own.find(to.o->id); i != own.end()) { l.kind = i->second.kind; l.part = i->second.part; l.index = i->second.index; return true; }
                if (to.o->type == kModel && to.file == kEngine) { l.kind = kModel; l.name = kEngine; l.index = int(to.o->id); return true; }
                if (to.o->type == kPaint) { l.kind = kPaint; l.name = name_of(to); return can_paint(to, ""); } if (to.o->type == kScript) { l.kind = kScript; l.name = name_of(to); if (ends(l.name, ".Audio") && !now_events.count(l.name)) heard.emplace(l.name, to); return l.name.size() > 3; } return false; };
            const bool script = c.o->type == kScript; if (!script || vehicle) {   // something of the engine, or what moves a vehicle
                const std::string was = script ? old.script(c) : ""; Renewed r = script ? renew_script(was, c.p(), c.size(), s.kind) : renew(c.o->type, c.p(), c.size(), c.in->f.engine); if (!r) return no(o.name + ": " + (script ? was : "something of kind " + std::to_string(c.o->type)) + " cannot be read"); if (!script) s.kind = "#" + std::to_string(c.o->type);
                if (c.o->type == kTrail && r.colours && r.links.size() > 0) for (auto& [at, before] : r.links) if (const At to = old.follow(c, before); to && to.o->type == kPaint && water(shader_of(old, to))) {   // it got thinner towards its end by the limit; now by its colours, white and fading from the middle on
                    Bytes fade; for (int i = 0; i < 8; i++) for (float x : {1.0f, 1.0f, 1.0f, i == 0 || i == 1 ? 1.0f : 0.0f}) put(fade, x); for (uint16_t x : {0, 65535, 0, 0, 0, 0, 0, 0, 0, 30000, 65535, 0, 0, 0, 0, 0}) put(fade, x); std::copy(fade.begin(), fade.end(), r.data.begin() + std::ptrdiff_t(r.colours)); r.data[r.colours + 162] = 2; r.data[r.colours + 163] = 3; break; }
                b = std::move(r.data); bool whole = true; for (auto& [at, before] : r.links) { NewLink l; const At to = old.follow(c, before); if (link(to, l)) { l.at = at; s.links.push_back(l); } else { for (size_t i = 0; i < 12; i++) b[at + i] = 0; if (to) say(o.name + kept[k]->path + ": a link in " + s.kind + " to " + name_of(to) + " is left empty"); whole = whole && s.links.size(); } }
                if (!whole && (c.o->type == kSparksDrawn || c.o->type == kTrail)) b[0] = 0;   // nothing to paint it with
                script_id(c, was, s.kind); o.parts[k].scripts.push_back(std::move(s)); continue; }
            s.kind = old.script(c); if (c.in->older.odd.count(c.o->id)) return no(o.name + ": " + s.kind + " is laid out in a way that is not known"); if (c.in->old && !c.in->older.known.count(c.o->id)) return no(o.name + ": " + s.kind + " from that time is not known"); put_text(b, "");
            Reader r{c.p(), c.size(), kNumber}; if (const auto beside = kBesides.find(s.kind); beside != kBesides.end()) {
                auto put_link = [&] { NewLink l; const At to = old.follow(c, r.at); r.skip(12); const bool good = link(to, l); if (good) { l.at = uint32_t(b.size()); s.links.push_back(l); } else if (to) say(o.name + ": a link in " + s.kind + " is left empty"); put_ref(b, 0); return good; };
                for (char x : beside->second) if (x == '4') put(b, r.take<uint32_t>()); else if (x == 'P') put_link(); else { const size_t at = b.size(); uint32_t found = 0; put(b, found); for (uint32_t i = r.count(500); i--;) if (put_link()) found++; else b.resize(b.size() - 12); set(b, at, found); }
                if (!r.ok || r.at + 4 <= c.size()) return no(o.name + ": its script cannot be read (" + s.kind + ")"); script_id(c, s.kind, s.kind); o.parts[k].scripts.push_back(std::move(s)); continue; }
            using Links = std::vector<NewLink>; auto list = [&] { Links v; for (uint32_t i = r.count(500); i--;) { NewLink l; if (link(old.follow(c, r.at), l)) v.push_back(l); r.skip(12); } return v; }; auto add = [&](NewLink l) { l.at = uint32_t(b.size()); put_ref(b, 0); s.links.push_back(l); }; auto add_list = [&](const Links& v) { put(b, uint32_t(v.size())); for (auto& l : v) add(l); };
            const bool scenery = starts(s.kind, "Prop") || ends(s.kind, "Prop"); const int32_t number = r.take<int32_t>(); o.stock = std::max(o.stock, r.take<int32_t>()); const Links moving = list(); struct Child { std::string name; Bytes place; NewLink what; }; std::vector<Child> children; for (uint32_t i = r.count(100); i--;) { Child x; x.name = r.text(); const size_t from = r.at; r.skip(12); if (!r.ok) break; x.place.assign(c.p() + from, c.p() + from + 12); const At to = old.follow(c, r.at); r.skip(12); if (link(to, x.what)) children.push_back(x); else say(o.name + ": something it carries is left out"); } const Links besides = list(); const size_t from_size = r.at; r.skip(12); if (!r.ok) return no(o.name + ": its script cannot be read (" + s.kind + ")"); const Bytes size(c.p() + from_size, c.p() + from_size + 12); const int32_t what = scenery ? r.take<int32_t>() : 0; const Links one = list(), two = list(), drawn = list(), shadows = list(); const int32_t sort = scenery ? 0 : r.take<int32_t>(); if (!r.ok) return no(o.name + ": its script cannot be read (" + s.kind + ")");
            put(b, kind.number && !k ? kind.number : number); put(b, uint32_t(0)); add_list(drawn); add_list(shadows); add_list(moving); put(b, uint32_t(children.size())); for (auto& x : children) { put_text(b, x.name); put_bytes(b, x.place); add(x.what); } add_list(besides); put_bytes(b, size); put(b, uint32_t(0)); if (scenery) put(b, what); add_list(one); add_list(two); if (!scenery) { put(b, sort); put(b, uint32_t(0)); put(b, 1.911f); put(b, 1.13f); }   // no other looks for events; whether and how far the camera rises
            while (r.at + 4 <= c.size()) { NewLink l; const At to = old.follow(c, r.at); if (to && to.o->type != kPaint && link(to, l)) { add(l); r.skip(12); } else if (to && to.o->id > 1000) { say(o.name + ": a link in " + s.kind + " is left empty"); put_ref(b, 0); r.skip(12); } else put(b, r.take<int32_t>()); }
            script_id(c, s.kind, s.kind); o.parts[k].scripts.push_back(std::move(s)); }
        return true; };
    for (auto& [root, id] : want) {
        const auto before = tree(old, root); const auto& before_parts = *outer[root.file].at(root.o->id); std::map<int64_t, const Part*> then; for (auto& p : before_parts) then[p.object] = &p; NewPrefab o; o.id = id; { Reader t{root.p(), root.size()}; t.skip(size_t(t.count(100)) * 12 + 4); o.name = t.text(); } const std::string base = bare(small(o.name), tag); const auto want_kinds = kinds(old, before[0]);
        auto boxes = [&](GameFiles& files, const Node& n) { std::vector<Bytes> b; for (auto& c : n.parts) if (box(files, c)) b.push_back(box_of(c)); return b; };
        auto alike = [&](const Node& a, const Node& b) { for (auto& x : a.parts) if (x.o->type == kScript && !box(old, x)) for (auto& y : b.parts) if (y.o->type == kScript && old.script(x) == old.script(y)) { const Bytes p = x.bytes(), q = y.bytes(); size_t same = 0; for (size_t i = kNumber; i + 4 <= std::min(p.size(), q.size()); i += 4) same += get<uint32_t>(p, i) == get<uint32_t>(q, i); return double(same) * 4 / double(std::max(p.size(), q.size()) - kNumber); } return 0.0; };   // how much their settings had in common in the older version
        double best = id ? -99 : 20; if (things && !kind.number) { o.like = kind.things.at(small(o.name)); best = now_kinds[o.like] == want_kinds ? 100 : 0; } else for (auto& [n, k] : now_kinds) if (k == want_kinds) {
            const std::string b = bare(n, like_tag); double points = b == base ? 100 : ends(n, "_" + base) || (mine.in->old && ends(base, "_" + n)) ? 60 : 0; if (pool != now.pools.end() && pool->second.count(n)) points += 20; if (!points && !id) continue;
            const auto t = tree(now.files, now.files.at(kMain, now.prefabs.at(n)[0].object)); if (!boxes(old, before[0]).empty()) points += 50 - 50 * std::min(1.0f, difference(boxes(old, before[0]), boxes(now.files, t[0]))); for (auto& x : before) for (auto& y : t) points += x.path == y.path ? 4 : 0; if (auto twin = shared.find(n); id && twin != shared.end()) points += 30 * alike(before[0], tree(old, twin->second)[0]); points -= double(std::max(t.size(), before.size()) - std::min(t.size(), before.size()));
            if (points > best) { best = points; o.like = n; } }
        if (best < 60) o.like.clear();   // built from its parts then
        for (auto& c : before[0].parts) if (c.o->type == kScript && !box(old, c) && id) { const Bytes b = c.bytes(); o.stock = std::max(o.stock, get<int32_t>(b, 36)); if (get<int32_t>(b, kNumber) == id) if (const size_t at = room_in(b)) o.room.assign(b.begin() + std::ptrdiff_t(at), b.begin() + std::ptrdiff_t(at + 12)); }   // how many of it there were
        for (bool copied = !o.like.empty(); copied;) { copied = false; const auto after = tree(now.files, now.files.at(kMain, now.prefabs.at(o.like)[0].object)); std::map<int64_t, const Part*> today; for (auto& p : now.prefabs.at(o.like)) today[p.object] = &p;
        // Which part becomes which: by their names, else by what they are painted with, else the only ones left.
        auto old_paint = [&](const Node& n) { const Part& p = *then.at(n.thing.o->id); return p.material.id ? old.at(p.material.file.empty() ? n.thing.file : last_part(p.material.file), p.material.id) : At(); }; auto now_paint = [&](const Node& n) { return now.files.at(kMain, today.at(n.thing.o->id)->material.id); }; auto model = [&](const Part* p) { return p->mesh.id != 0; };
        std::vector<int> pair(after.size(), -1); std::set<size_t> taken; auto join = [&](size_t a, size_t b) { pair[a] = int(b); taken.insert(b); };
        for (int round = 0; round < 3; round++) for (size_t a = 0; a < after.size(); a++) if (pair[a] < 0) { const bool drawn = model(today.at(after[a].thing.o->id)); std::vector<size_t> fit; for (size_t b = 0; b < before.size(); b++) if (!taken.count(b) && (b == 0) == (a == 0) && drawn == model(then.at(before[b].thing.o->id))) {
                if (round == 0 ? after[a].path == before[b].path : round == 1 ? drawn && now_paint(after[a]) && old_paint(before[b]) && bare(small(name_of(now_paint(after[a]))), like_tag) == bare(small(name_of(old_paint(before[b]))), tag) : kinds(now.files, after[a]) == kinds(old, before[b])) fit.push_back(b); }
            if (round == 2 && fit.size() != 1) continue; if (!fit.empty()) join(a, fit[0]); }
        bool room = true; for (size_t b = 0; b < before.size(); b++) room = room && (taken.count(b) || !model(then.at(before[b].thing.o->id))); if (!room) { o.like.clear(); break; }   // it has something for which there is no place
        for (size_t a = 0; a < after.size(); a++) {
            NewPart p; p.path = after[a].path; if (pair[a] < 0) { p.on = !model(today.at(after[a].thing.o->id)); o.parts.push_back(p); continue; } const Node& b = before[size_t(pair[a])]; const Part& q = *then.at(b.thing.o->id); p.on = q.on; p.boxes = boxes(old, b); if (p.boxes.size() != boxes(now.files, after[a]).size() || std::any_of(p.boxes.begin(), p.boxes.end(), [](const Bytes& x) { return get<int32_t>(x, 0) == -1; })) p.boxes.clear(); if (b.place) p.place.assign(b.place.p() + 12, b.place.p() + 52);
            if (q.mesh.id) {
                if (const At m = old.at(q.mesh.file.empty() ? b.thing.file : last_part(q.mesh.file), q.mesh.id); m) p.mesh = convert_mesh(m.p(), m.size(), other); if (p.mesh.empty()) return no("a model of " + o.name + b.path + " cannot be read");
                if (const At m = old_paint(b)) { p.paint = name_of(m); if (!can_paint(m, name_of(now_paint(after[a])))) return no("the current game cannot paint " + p.paint); } }
            o.parts.push_back(std::move(p)); } }
        if (o.like.empty() && !build(o, before, then)) return false;
        if (!o.like.empty()) { const auto is = played(now.files, tree(now.files, now.files.at(kMain, now.prefabs.at(o.like)[0].object))[0]), was = played(old, before[0]); if (is.size() == was.size()) for (size_t i = 0; i < is.size(); i++) if (const std::string a = name_of(is[i]), b = name_of(was[i]); a != b) { if (o.sounds.emplace(a, b).second) say(o.name + " sounds like " + b + " instead of " + a); if (!now_events.count(b)) heard.emplace(b, was[i]); } }
        say(o.name + (o.like.empty() ? " is built from its parts" : " is made after " + o.like + " (" + std::to_string(int(best)) + ")")); w.prefabs.push_back(std::move(o)); }

    if (!w.vehicle.empty()) {   // what one rides on
        const std::string key = small(w.vehicle); std::set<std::string> in_files; if (auto i = parts.by_name.find(w.vehicle); i != parts.by_name.end()) in_files = i->second; for (auto& f : in_files) if (const auto* in = old.open(f); in && std::none_of(w.prefabs.begin(), w.prefabs.end(), [&](auto& p) { return p.name == w.vehicle; })) for (auto& [n, p] : prefabs(*in->bytes, in->f, [&](const std::string& n) { return n == key; })) {
            const auto nodes = tree(old, old.at(f, p[0].object)); if (nodes.empty() || !kinds(old, nodes[0]).count(w.vehicle + "Controller")) continue; std::map<int64_t, const Part*> seen; for (auto& x : p) seen[x.object] = &x; NewPrefab o; o.name = w.vehicle; if (!build(o, nodes, seen)) return false; w.prefabs.push_back(std::move(o)); break; }
        if (std::none_of(w.prefabs.begin(), w.prefabs.end(), [&](auto& p) { return p.name == w.vehicle; })) return no("its " + key + " is missing"); }

    for (auto& [n, e] : heard) if (NewSound s; take_sound(old, e, n, "", now, s)) { say("a sound the game has lost: " + n + (s.like.empty() ? "" : ", made after " + s.like)); w.sounds.push_back(std::move(s)); }

    // The road, what is painted in a way of its own, the way in and the music.
    if (!things) { const At now_road = road_of(now.files, like, now_at); if (!now_road) return no("its road cannot be read"); w.road = name_of(road); if (!can_paint(road, name_of(now_road))) return no("its road cannot be painted"); }
    for (size_t i = kNumber; !things && i + 12 <= mine.size(); i += 4) if (const At a = old.follow(mine, i); a && a.o->type == kScript) if (const std::string c = old.script(a); kControllers.count(c)) { w.controller.kind = c; w.controller.data.assign(a.p() + kName, a.p() + a.size()); script_id(a, c, c); }
    for (size_t i = at; !things && i + 88 <= mine.size() && w.floor.empty(); i += 4) if (const At a = old.follow(mine, i); a && a.o->type == kScript && old.script(a) == "ExtrudeMeshData") { w.floor = name_of(a); if (!named(now.files, kMain, kScript, w.floor)) { Reader r{a.p(), a.size(), kName}; r.text(); for (int k = 0; k < 2; k++) r.skip(size_t(r.count(100)) * 4); r.skip(28); if (!r.ok) return no("the shape of its road cannot be read"); w.floor_data.assign(a.p() + kName, a.p() + r.at); put(w.floor_data, 0.0f); put(w.floor_data, 0.0f); put_bytes(w.floor_data, r.rest()); }   // for a fourth and a fifth lane
        w.camera.assign(mine.p() + i + 16, mine.p() + i + 88); }   // one number before the camera's is gone today
    for (auto& [n, made] : paints) { auto& [m, after] = made; say(n + " is made after " + after); NewPaint p; p.name = n; p.like = after; const Bytes b = m.bytes(); if (const size_t i = order_in(b, false)) p.order = get<int32_t>(b, i);
        if (const Water* flow = water(shader_of(old, m))) {
            auto four = [](float x, float y, float z, float q) { Bytes v; for (float f : {x, y, z, q}) put(v, f); return v; }; auto one = [](float x) { Bytes v; put(v, x); return v; }; const auto had = numbers_in(b); p.order = flow->order;
            p.numbers = {{"_MainTexScroll", four(flow->moves[0], flow->moves[1], 0, 0)}, {"_SecondTexScroll", four(0, 0, 0, 0)}, {"_intensityMultiplier", one(1)}, {"_Cull", one(flow->both_sides ? 0.0f : 2.0f)}, {"_SrcMode", one(flow->light ? 1.0f : 5.0f)}, {"_DstMode", one(flow->light ? 1.0f : 10.0f)}, {"_dissolveIntensity", one(0)}, {"_dMagnitude", one(0)}, {"_MColorMultiplier", four(1, 1, 1, 1)}}; if (auto c = had.find(flow->colour); c != had.end() && c->second.second == 16) p.numbers["_MColorMultiplier"] = Bytes(b.begin() + std::ptrdiff_t(c->second.first), b.begin() + std::ptrdiff_t(c->second.first + 16));
            auto picture = [&](const std::string& where, const std::string& to, float fits, float fits_up, bool clear) { const auto v = had.find(where); const At t = v == had.end() ? At() : old.follow(m, v->second.first); Texture x; if (!t || t.o->type != kPicture || !read_texture(t.p(), t.size(), other, x)) return false;
                if (clear) { if (x.format != 1) return false; Bytes all; for (uint8_t a : x.data) { const float q = std::clamp((float(a) / 255 - flow->from) / (flow->to - flow->from), 0.0f, 1.0f); for (int k = 0; k < 3; k++) all.push_back(255); all.push_back(uint8_t(q * 255 + 0.5f)); } x.data = std::move(all); x.format = 4; x.name += "_Clear"; }   // only how thick it is counts, so white takes its colour
                p.pictures[to] = {x.name, fits ? four(fits, fits_up, 0, 0) : Bytes(b.begin() + std::ptrdiff_t(v->second.first + 12), b.begin() + std::ptrdiff_t(v->second.first + 28))}; if (std::none_of(w.textures.begin(), w.textures.end(), [&](const Texture& y) { return y.name == x.name; })) w.textures.push_back(std::move(x)); return true; };
            if (*flow->picture && !picture(flow->picture, "_MainTex", flow->fits[0], flow->fits[1], flow->to > 0)) return no("a picture of water cannot be read"); if (*flow->mask) picture(flow->mask, "_MaskTex", 1, 1, false); w.paints.push_back(std::move(p)); continue; }
        if (std::string which; !copy_paint(old, m, other, p, w, which)) return no("a picture cannot be read: " + which);
        w.paints.push_back(std::move(p)); }
    if (things) { say(std::to_string(w.prefabs.size()) + " things of its own"); return true; }
    w.entrance = convert_mesh(entrance.p(), entrance.size(), other); if (w.entrance.empty()) return no("its entrance cannot be read");
    for (size_t i = kNumber; i + 12 <= mine.size() && w.music.empty(); i += 4) if (const At a = old.follow(mine, i); a && a.o->type == kScript && old.script(a) == "WorldMusicData") for (Reader r{a.p(), a.size(), kName}; r.ok;) { if (w.music.empty()) r.text(); const At e = old.follow(a, r.at); r.skip(12); if (!r.ok) break; const std::string n = e ? name_of(e) : ""; w.music.push_back(n); if (e && !named(now.files, kMain, kScript, n)) w.events[n] = music_paths(e.p(), e.size()); }
    if (mine.in->old && w.music.empty()) for (const std::string& n : {"music" + w.name.substr(0, w.name.size() - 5) + ".Audio", "music" + w.name.substr(0, w.name.size() - 5) + "Run.Audio", std::string("musicStingTom.Audio")}) { const At e = named(old, settings, kScript, n); w.music.push_back(e || named(now.files, kMain, kScript, n) ? n : ""); if (e && !named(now.files, kMain, kScript, n)) w.events[n] = music_paths(e.p(), e.size()); }   // was a number of the world's
    say(std::to_string(w.pieces.size()) + " pieces, " + std::to_string(w.prefabs.size()) + " prefabs, " + std::to_string(w.paints.size()) + " materials, " + std::to_string(w.events.size()) + " pieces of music");
    if (!kind.own.empty()) {   // as another world next to the one that is there
        std::map<std::string, Bytes> today; for (auto& o : game->f.objects) if (o.type == kScript && o.size > 300) { const At a{kMain, game, &o}; if (const std::string n = name_of(a); pieces.count(n)) today[n] = Bytes(a.p() + kName, a.p() + a.size()); }
        size_t same = 0; for (auto& p : w.pieces) if (auto t = today.find(p.name); t != today.end()) same += t->second.size() == p.data.size(); say(std::to_string(same) + " of its pieces are as in the current game"); if (same == w.pieces.size()) return no("nothing is different");
        w.name = "Old" + w.name; w.key = "old" + kind.own; }
    return true;
}

// ---- into the current game ----
void widen_lost_world(LostWorld& w) {
    for (NewPrefab& o : w.prefabs) {
        for (NewPart& p : o.parts) if (p.paint == kPainted && !p.mesh.empty()) paint_forgotten(p.mesh);
        if (std::none_of(w.backdrops.begin(), w.backdrops.end(), [&](const Backdrop& b) { return b.prefab == o.name; })) continue;
        const bool with_sky = std::count_if(o.parts.begin(), o.parts.end(), [](const NewPart& p) { return !p.mesh.empty(); }) > 1;   // hills and sky in one, which fit to themselves
        for (NewPart& p : o.parts) if (Shape one, all; p.mesh.empty()) continue; else if (read_shape(p.mesh, one)) {
            const MeshLook look = mesh_look(p.mesh); const float middle = look.box[0], half = look.box[3]; for (int side : {0, -1, 1}) { Matrix to; if (side) { to.m[3] = float(side) * 1.998f * half; if (!with_sky) { to.m[0] = -1; to.m[3] += 2 * middle; } } add_shape(all, one, to); } p.mesh = make_mesh(Reader{p.mesh.data(), p.mesh.size()}.text(), all); }
            else if (p.place.size() == 40) set(p.place, 28, 3 * get<float>(p.place, 28)); }   // a sky, whose colours only change upwards
}

bool take_paint(GameFiles& old, const GameFiles::At& paint, const FindBytes& other, const NowGame& now, LostWorld& w) {
    if (!paint || paint.o->type != kPaint) return false; NewPaint p; p.name = name_of(paint); if (now.materials.count(p.name) || std::any_of(w.paints.begin(), w.paints.end(), [&](const NewPaint& x) { return x.name == p.name; })) return true;
    auto shader = [](GameFiles& files, const GameFiles::At& m) { Reader r{m.p(), m.size()}; r.text(); const auto x = files.follow(m, r.at); return x ? shader_name(x) : std::string(); }; const std::string want = shader(old, paint); std::map<int64_t, std::string> known; if (want.empty()) return false;
    p.like = most_alike(paint, now, [&](const GameFiles::At& a) { Reader r{a.p(), a.size()}; r.text(); const auto x = now.files.follow(a, r.at); if (!x) return false; auto [i, fresh] = known.emplace(x.o->id, ""); if (fresh) i->second = shader_name(x); return i->second == want; }); if (p.like.empty()) return false;
    const Bytes b = paint.bytes(); if (const size_t i = order_in(b, false)) p.order = get<int32_t>(b, i); std::string which; if (!copy_paint(old, paint, other, p, w, which)) return false; w.paints.push_back(std::move(p)); return true;
}
bool add_lost_world(const LostWorld& w, const NowGame& now, Changes& changes, const Report& tell) {
    using At = GameFiles::At; auto no = [&](const std::string& s) { if (tell) tell("  " + w.name + ": " + s); return false; }; GameFiles& files = now.files; const auto* game = files.open(kMain); if (!game) return no("the current game cannot be read");
    int64_t next = 0; for (auto& o : game->f.objects) next = std::max(next, o.id); for (auto& f : changes.fresh) next = std::max(next, f.id);
    auto add = [&](int64_t like, Bytes b) { changes.fresh.push_back({++next, like, std::move(b), {}}); return next; };
    std::map<std::string, At> scripts; int64_t any_model = 0; for (auto& o : game->f.objects) { if (o.type == kScript && o.size > kNumber) { const At a{kMain, game, &o}; if (const std::string n = name_of(a); n.size() > 3) scripts.emplace(n, a); } else if (o.type == kModel && !any_model) any_model = o.id; }
    auto script = [&](const std::string& n) { const auto i = scripts.find(n); return i == scripts.end() ? At() : i->second; }; const At like = script(w.like), like_pools = script(w.like + kPools); const bool only_sounds = w.like.empty(); if (!only_sounds && ((!like && !w.pieces.empty()) || !like_pools)) return no("the current game has no " + w.like);
    auto start = [](const At& a) { return Bytes(a.p(), a.p() + kName); }; std::map<std::string, int64_t> new_sounds; for (auto& f : changes.fresh) if (f.object.size() > 60 && f.kind < 0) { Reader r{f.object.data(), f.object.size(), kName}; const std::string n = r.text(); if (r.ok && ends(n, ".Audio")) new_sounds[n] = f.id; }   // another version may have had them
    for (auto& s : w.sounds) if (!new_sounds.count(s.name) && !script(s.name)) {
        const At from = script(s.like.empty() ? "surf-turn.Audio" : s.like); if (!from) continue; Bytes o; if (s.like.empty()) { o = start(from); Bytes data = s.data; for (auto& [at, whose] : s.links) { const At to = script(whose); int64_t id = to ? to.o->id : 0; if (!id) for (auto& x : game->f.objects) if (x.type == kMixer && name_of(At{kMain, game, &x}) == whose) id = x.id; set(data, at, int32_t(0)); set(data, at + 4, id); } put_bytes(o, data); }
        else { std::vector<std::string> plays; for (auto& p : s.paths) plays.push_back(p.first); o = renamed(with_music(from.p(), from.size(), plays), kName, s.name); } changes.paths["Audio/Unleashed/" + s.name] = new_sounds[s.name] = add(from.o->id, std::move(o)); }
    if (only_sounds) return true;
    auto sound = [&](const std::string& n) { const At a = script(n); if (a) return a.o->id; if (auto f = new_sounds.find(n); f != new_sounds.end()) return f->second; const auto s = kStandIn.find(n); const At other = s == kStandIn.end() ? At() : script(s->second); return other ? other.o->id : int64_t(0); };

    std::map<std::string, int64_t> pictures, paints; const UnityObject* any_picture = nullptr; for (auto& o : game->f.objects) if (o.type == kPicture && !any_picture) if (const At t{kMain, game, &o}; has(name_of(t), "_TEX_RGB") && starts(name_of(t), "C_road")) any_picture = &o; if (!any_picture) return no("the current game has no picture of a road");
    for (auto& t : w.textures) { const At like_it{kMain, game, any_picture}; pictures[t.name] = add(any_picture->id, renamed(like_it.bytes(), 0, t.name)); changes.fresh.back().picture = t; }
    for (auto& p : w.paints) {
        const At from = files.at(kMain, now.materials.count(p.like) ? now.materials.at(p.like) : 0); if (!from) return no("the current game has no " + p.like); Bytes b = renamed(from.bytes(), 0, p.name); if (const size_t i = order_in(b, true)) set(b, i, p.order);
        for (auto& [k, v] : numbers_in(b)) if (v.second == 28) { const auto t = p.pictures.find(k); set(b, v.first, int32_t(0)); set(b, v.first + 4, t == p.pictures.end() ? int64_t(0) : pictures[t->second.first]); if (t != p.pictures.end()) std::copy(t->second.second.begin(), t->second.second.end(), b.begin() + std::ptrdiff_t(v.first + 12)); }
            else if (auto n = p.numbers.find(k); n != p.numbers.end() && n->second.size() == v.second) std::copy(n->second.begin(), n->second.end(), b.begin() + std::ptrdiff_t(v.first));
        paints[p.name] = add(from.o->id, std::move(b)); }
    auto paint = [&](const std::string& n) { if (auto i = paints.find(n); i != paints.end()) return i->second; const auto i = now.materials.find(n); return i == now.materials.end() ? int64_t(0) : i->second; };

    auto unused = [&](const std::string& what, Bytes& start_of, int& kind) {   // a script that the game has, but that nothing uses
        const std::string all = "globalgamemanagers.assets"; const auto* code = files.open(all); At found; if (code) for (auto& o : code->f.objects) if (o.type == kClass) if (const At a{all, code, &o}; name_of(a) == what) found = a; int32_t where = 0; for (size_t f = 0; f < game->f.others.size(); f++) if (game->f.others[f] == all) where = int32_t(f + 1); const auto id = w.script_ids.find(what); if (!found || !where || id == w.script_ids.end()) return false;
        ScriptKind y; y.file = where; y.script = found.o->id; y.id = id->second; Reader h{found.p(), found.size()}; h.text(); h.skip(4); y.hash.assign(found.p() + h.at, found.p() + h.at + 16); for (size_t z = 0; z < changes.kinds.size(); z++) if (changes.kinds[z].script == y.script) kind = int(z); if (kind < 0) { kind = int(changes.kinds.size()); changes.kinds.push_back(y); } set(start_of, 16, where); set(start_of, 20, y.script); return true; };
    std::map<Bytes, int64_t> models; struct Made { int64_t thing = 0, part = 0; }; std::map<std::string, Made> made;
    auto model = [&](const Bytes& mesh) { auto k = models.find(mesh); if (k == models.end()) k = models.emplace(mesh, add(any_model, mesh)).first; return k->second; };
    std::map<std::string, At> of_class; At a_box; std::map<int, At> any; std::map<std::string, std::pair<At, size_t>> drawn_with; if (std::any_of(w.prefabs.begin(), w.prefabs.end(), [](auto& p) { return p.like.empty(); })) {   // one of everything, for those that are built from their parts
        for (auto& o : game->f.objects) { const At a{kMain, game, &o}; if (o.type == kScript) { of_class.emplace(files.script(a), a); if (!a_box && box(files, a)) a_box = a; } else any.emplace(o.type, a); }
        std::map<int64_t, std::string> names; for (auto& [n, id] : now.materials) names[id] = n; std::map<int64_t, const Part*> painted; for (auto& [n, parts] : now.prefabs) for (auto& p : parts) if (p.painted) painted[p.object] = &p;
        for (auto& o : game->f.objects) if (o.type == kDrawn) { const At a{kMain, game, &o}; const auto p = painted.find(get<int64_t>(Bytes(a.p(), a.p() + 12), 4)); if (p == painted.end() || p->second->painted < o.start + 8 || p->second->painted + 8 > o.start + o.size) continue; const size_t at = size_t(p->second->painted - o.start); if (get<uint32_t>(a.bytes(), at - 8) == 1) if (auto n = names.find(p->second->material.id); n != names.end()) drawn_with.emplace(n->second, std::pair{a, at}); }
        for (int k : {kObject, kPlace, kShown}) if (!any.count(k)) return no("the current game's prefabs cannot be read"); if (!a_box || drawn_with.empty()) return no("the current game's prefabs cannot be read"); }
    for (auto& p : w.prefabs) if (p.like.empty()) {
        struct Ids { int64_t thing = 0, place = 0, shown = 0, drawn = 0; std::vector<int64_t> boxes, scripts; }; std::vector<Ids> ids(p.parts.size()); for (size_t k = 0; k < ids.size(); k++) { Ids& x = ids[k]; const NewPart& q = p.parts[k]; x.thing = ++next; x.place = ++next; if (!q.mesh.empty()) { x.shown = ++next; x.drawn = ++next; } for (size_t i = 0; i < q.boxes.size(); i++) x.boxes.push_back(++next); for (size_t i = 0; i < q.scripts.size(); i++) x.scripts.push_back(++next); }
        Made m; m.thing = ids[0].thing; auto put_new = [&](int64_t id, const At& from, Bytes b) { changes.fresh.push_back({id, from.o->id, std::move(b)}); };
        for (size_t k = 0; k < ids.size(); k++) {
            const NewPart& q = p.parts[k]; const Ids& x = ids[k]; std::vector<int64_t> on = {x.place}; if (x.shown) { on.push_back(x.shown); on.push_back(x.drawn); } on.insert(on.end(), x.boxes.begin(), x.boxes.end()); on.insert(on.end(), x.scripts.begin(), x.scripts.end());
            Bytes b; put(b, uint32_t(on.size())); for (int64_t id : on) put_ref(b, id); put(b, q.layer); put_text(b, k ? q.name : p.name); put(b, uint16_t(q.tag)); b.push_back(q.on); put_new(x.thing, any.at(kObject), std::move(b));
            const std::string in = k ? q.path.substr(0, q.path.find_last_of('/')) : ""; int64_t father = 0; std::vector<int64_t> children; for (size_t i = 0; i < ids.size(); i++) { if (k && i != k && p.parts[i].path == in) father = ids[i].place; const std::string& c = p.parts[i].path; if (i && i != k && c.substr(0, c.find_last_of('/')) == q.path) children.push_back(ids[i].place); }
            Bytes t; put_ref(t, x.thing); if (q.place.size() == 40) put_bytes(t, q.place); else return no(p.name + " cannot be placed"); put(t, uint32_t(children.size())); for (int64_t c : children) put_ref(t, c); put_ref(t, father); put_new(x.place, any.at(kPlace), std::move(t));
            if (x.shown) { Bytes s; put_ref(s, x.thing); put_ref(s, model(q.mesh)); put_new(x.shown, any.at(kShown), std::move(s)); std::string by = q.paint; if (auto n = std::find_if(w.paints.begin(), w.paints.end(), [&](const NewPaint& y) { return y.name == q.paint; }); n != w.paints.end()) by = n->like; auto d = drawn_with.find(by); if (d == drawn_with.end()) d = drawn_with.find("VertexColorEnv"); if (d == drawn_with.end()) d = drawn_with.begin();
                const int64_t id = paint(q.paint); if (!id) return no("the current game has no " + q.paint); Bytes r = d->second.first.bytes(); set(r, 0, int32_t(0)); set(r, 4, x.thing); set(r, d->second.second - 4, int32_t(0)); set(r, d->second.second, id); put_new(x.drawn, d->second.first, std::move(r)); }
            for (size_t i = 0; i < q.boxes.size(); i++) { Bytes c = start(a_box); set(c, 0, int32_t(0)); set(c, 4, x.thing); put(c, uint32_t(0)); put_bytes(c, q.boxes[i]); put_new(x.boxes[i], a_box, std::move(c)); }
            for (size_t i = 0; i < q.scripts.size(); i++) {
                const NewScript& s = q.scripts[i]; const bool engine = s.kind[0] == '#'; const size_t head = engine ? 12 : kName; Bytes c(kName, 0); set(c, 4, x.thing); set(c, 12, uint32_t(1)); int kind = -1; At from; if (engine) { const auto f = any.find(std::stoi(s.kind.substr(1))); if (f == any.end()) return no("the current game has nothing of kind " + s.kind); from = f->second; c.resize(head); } else if (auto f = of_class.find(s.kind); f != of_class.end()) { from = f->second; std::copy(from.p() + 16, from.p() + kName, c.begin() + 16); }
                else if (!unused(s.kind, c, kind)) return no("the current game has no " + s.kind);
                put_bytes(c, s.data); for (auto& l : s.links) {
                    int64_t to = 0; if (l.name.empty()) { const Ids& z = ids[size_t(l.part)]; to = l.kind == kObject ? z.thing : l.kind == kPlace ? z.place : l.kind == kShown ? z.shown : l.kind == kDrawn ? z.drawn : l.kind == kScript ? z.boxes[size_t(l.index)] : z.scripts[size_t(l.index)]; } else if (l.kind == kPaint) to = paint(l.name); else if (l.kind == kModel) to = l.index; else to = sound(l.name); int32_t in = 0; if (l.kind == kModel && !l.name.empty()) { for (size_t f = 0; f < game->f.others.size(); f++) if (game->f.others[f] == l.name) in = int32_t(f + 1); if (!in) to = 0; } set(c, head + l.at, in); set(c, head + l.at + 4, to); }
                if (p.id ? !k && get<int32_t>(c, kNumber) == p.id : s.kind == w.vehicle + "Controller") m.part = x.scripts[i]; changes.fresh.push_back({x.scripts[i], from ? from.o->id : 0, std::move(c), {}, kind}); } }
        if (p.id && !m.part) return no(p.name + " cannot be made"); made[p.name] = m; }
    else {   // a copy of everything in the one it is made after, with links among those changed to the copies
        const auto from = now.prefabs.find(p.like); if (from == now.prefabs.end()) return no("the current game has no " + p.like); const auto nodes = tree(files, files.at(kMain, from->second[0].object)); std::map<int64_t, int64_t> copy; std::vector<At> all; std::map<int64_t, const NewPart*> part; std::map<int64_t, const Part*> seen; for (auto& x : from->second) seen[x.object] = &x;
        for (auto& n : nodes) { const auto q = std::find_if(p.parts.begin(), p.parts.end(), [&](const NewPart& x) { return x.path == n.path; }); std::vector<At> own = n.parts; own.push_back(n.thing); if (n.place) own.push_back(n.place); for (auto& a : own) { all.push_back(a); copy[a.o->id] = ++next; part[a.o->id] = q == p.parts.end() ? nullptr : &*q; } }
        Made m; m.thing = copy.at(nodes[0].thing.o->id); std::map<const NewPart*, size_t> boxes;
        for (auto& a : all) {
            Bytes b = a.bytes(); for (size_t i = 0; i + 12 <= b.size(); i += 4) if (!get<int32_t>(b, i)) if (auto c = copy.find(get<int64_t>(b, i + 4)); c != copy.end()) { set(b, i + 4, c->second); i += 8; }
            const NewPart* q = part.at(a.o->id); const bool root = a.o->id == nodes[0].thing.o->id; const Part* was = nullptr; if (a.o->type != kObject) if (auto s = seen.find(get<int64_t>(a.bytes(), 4)); s != seen.end()) was = s->second;
            if (a.o->type == kObject) { Reader r{b.data(), b.size()}; r.skip(size_t(r.count(100)) * 12 + 4); if (root) b = renamed(b, r.at, p.name); if (q) { Reader g{b.data(), b.size(), r.at}; g.text(); if (g.at + 2 < b.size()) b[g.at + 2] = q->on; } }
            else if (a.o->type == kPlace) { if (q && q->place.size() == 40) std::copy(q->place.begin(), q->place.end(), b.begin() + 12); }
            else if (a.o->type == kShown) { if (q && !q->mesh.empty()) { set(b, 12, int32_t(0)); set(b, 16, model(q->mesh)); } }
            else if (a.o->type == kDrawn) { if (q && !q->paint.empty() && was && was->painted > a.o->start) { const int64_t id = paint(q->paint); if (!id) return no("the current game has no " + q->paint); const size_t at = size_t(was->painted - a.o->start); set(b, at - 4, int32_t(0)); set(b, at, id); } }
            else if (a.o->type == kScript) {
                if (!p.sounds.empty() && get<int64_t>(a.bytes(), 4) == nodes[0].thing.o->id && !box(files, a)) for (size_t i = kName; i + 12 <= a.size(); i += 4) if (const At e = files.follow(a, i); e && e.o->type == kScript) { if (auto t = p.sounds.find(name_of(e)); t != p.sounds.end()) if (const int64_t id = sound(t->second)) set(b, i + 4, id); i += 8; }
                if (box(files, a)) { if (q && boxes[q] < q->boxes.size()) { const Bytes& x = q->boxes[boxes[q]++]; if (kNumber + x.size() == b.size()) std::copy(x.begin(), x.end(), b.begin() + kNumber); } }
                else if (p.id && was && was->object == nodes[0].thing.o->id && !get<uint32_t>(b, kName) && !m.part) { set(b, kNumber, p.id); m.part = copy.at(a.o->id); if (const size_t at = room_in(b); at && p.room.size() == 12 && get<float>(p.room, 8) > get<float>(b, at + 8)) {   // longer than the other one: it would be taken away before one is past it
                    if (tell && get<float>(p.room, 8) > get<float>(b, at + 8) + 1) tell("  " + p.name + " is " + std::to_string(get<float>(p.room, 8)) + " long, not " + std::to_string(get<float>(b, at + 8)));
                    std::copy(p.room.begin(), p.room.end(), b.begin() + std::ptrdiff_t(at)); } } }
            changes.fresh.push_back({copy.at(a.o->id), a.o->id, std::move(b), {}}); }
        if (p.id && !m.part) return no(p.name + " cannot be made"); made[p.name] = m; }

    if (w.pieces.empty()) {   // only things: they get ready together with those that are in every world, and stand in the city's runs
        const Bytes list = changes.objects.count(like_pools.o->id) ? changes.objects[like_pools.o->id] : like_pools.bytes(); Reader r{list.data(), list.size(), kName}; Bytes o = start(like_pools); put_text(o, r.text()); std::vector<const NewPrefab*> more; for (auto& p : w.prefabs) if (p.id) more.push_back(&p);
        for (int part = 0; part < 3; part++) { const uint32_t n = r.count(5000); put(o, uint32_t(n + more.size())); const size_t from = r.at; for (uint32_t i = 0; i < n; i++) if (part == 2) r.text(); else r.skip(part ? 16 : 4); if (!r.ok) return no("the game's scenery list cannot be read"); o.insert(o.end(), list.begin() + std::ptrdiff_t(from), list.begin() + std::ptrdiff_t(r.at)); for (auto* p : more) if (part == 0) put(o, p->id); else if (part == 1) { put_ref(o, made[p->name].part); put(o, std::max(p->stock, 3)); } else put_text(o, p->name); }
        put_bytes(o, r.rest()); changes.objects[like_pools.o->id] = std::move(o); size_t runs = 0; if (w.instead.empty()) return true;
        for (auto& x : game->f.objects) if (x.type == kScript && x.size > 300) { const At a{kMain, game, &x}; const std::string n = name_of(a); if (std::none_of(std::begin(kCityRuns), std::end(kCityRuns), [&](const char* y) { return starts(n, y); })) continue; Bytes b = changes.objects.count(x.id) ? changes.objects[x.id] : a.bytes(); bool any_there = false;
            for (size_t i : prefab_numbers(Bytes(b.begin() + kName, b.end()))) if (auto t = w.instead.find(get<int32_t>(b, kName + i)); t != w.instead.end()) { set(b, kName + i, t->second); any_there = true; } if (any_there) { changes.objects[x.id] = std::move(b); runs++; } }
        if (tell) tell("  " + w.name + ": things of its own in " + std::to_string(runs) + " pieces of runs"); return runs > 0; }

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
    size_t road_at = 0; const At like_road = road_of(files, like, road_at); const At plain = script("DefaultWorldController"); const int64_t entrance = add(any_model, w.entrance); int64_t controller = plain ? plain.o->id : 0; if (!w.controller.kind.empty()) { Bytes c(kName, 0); set(c, 12, uint32_t(1)); int kind = -1; if (!unused(w.controller.kind, c, kind)) return no("the current game has no " + w.controller.kind); put_bytes(c, w.controller.data); controller = ++next; changes.fresh.push_back({controller, 0, std::move(c), {}, kind}); } size_t at = 0; std::vector<float> air; if (!plain || w.air.size() != 15 || !air_in(like.p(), like.size(), true, at, air)) return no("the settings of " + w.like + " cannot be read");
    Bytes last(like.p() + at, like.p() + like.size()), first(like.p(), like.p() + at); Reader r{last.data(), last.size(), 60}; const uint32_t backdrops = r.count(8); for (uint32_t i = 0; i < backdrops; i++) { r.text(); r.text(); r.skip(8); } if (!r.ok) return no("the backdrops of " + w.like + " cannot be read"); Bytes tail = r.rest();
    for (Bytes* b : {&first, &tail}) for (size_t i = b == &first ? kNumber : 0; i + 12 <= b->size(); i += 4) { if (get<int32_t>(*b, i)) continue; const int64_t id = get<int64_t>(*b, i + 4); if (auto l = links.find(id); l != links.end()) { set(*b, i + 4, l->second); i += 8; continue; } const At a = files.at(kMain, id > 200 ? id : 0); if (!a || b == &first) continue; if (like_road && id == like_road.o->id) { set(*b, i + 4, paint(w.road)); if (w.rules.size() == 32 && i + 48 <= b->size()) std::copy(w.rules.begin(), w.rules.end(), b->begin() + std::ptrdiff_t(i + 16)); if (w.change.size() == 24 && i >= 28) std::copy(w.change.begin(), w.change.end(), b->begin() + std::ptrdiff_t(i - 28)); i += 44; continue; }
            const std::string n = a.o->type == kModel || a.o->type == kScript ? name_of(a) : ""; if (a.o->type == kScript && files.script(a) == "ExtrudeMeshData") { const At shape = script(w.floor); if (!shape && w.floor_data.empty()) return no("the current game has no " + w.floor); int64_t id = shape ? shape.o->id : 0; if (!id) { Bytes o = start(a); put_bytes(o, w.floor_data); id = add(a.o->id, std::move(o)); } set(*b, i + 4, id); if (w.camera.size() == 72 && i + 84 <= b->size()) std::copy(w.camera.begin(), w.camera.end(), b->begin() + std::ptrdiff_t(i + 12)); i += 80; } else if (a.o->type == kScript && ends(n, "WorldController")) { if (w.name != "Old" + w.like) set(*b, i + 4, controller); i += 8; } else if (a.o->type == kObject && i > b->size() / 2 && !w.backdrops.empty()) { set(*b, i + 4, made[w.backdrops[0].prefab].thing); i += 8; } else if (a.o->type == kModel && has(n, "metro")) { set(*b, i + 4, entrance); i += 8; } }
    { Bytes o(first.begin(), first.begin() + kName); Reader n{first.data(), first.size(), kName}; n.text(); n.text(); put_text(o, w.name); put_text(o, w.key); const size_t at_ride = o.size() + 12; put_bytes(o, n.rest()); set(o, at_ride, w.ride); first = std::move(o); }   // the music, then the ride
    { const std::string was = "Prefabs/Pooling/" + w.like + kPools; bool done = false; for (size_t i = 0; i + 4 + was.size() <= tail.size() && !done; i += 4) if (get<uint32_t>(tail, i) == was.size() && std::equal(was.begin(), was.end(), tail.begin() + std::ptrdiff_t(i + 4))) { tail = renamed(tail, i, "Prefabs/Pooling/" + w.name + kPools); done = true; } if (!done) return no("the settings of " + w.like + " have no scenery list"); }
    Bytes o = first; for (float x : w.air) put(o, x); put(o, uint32_t(w.backdrops.size())); const std::string mark(32, '0'); for (auto& b : w.backdrops) { const std::string path = "Prefabs/Horizons/" + w.name + "/" + b.prefab; put_text(o, path); put_text(o, mark); put(o, b.follows); put(o, b.off); if (!made[b.prefab].thing) return no("the backdrop " + b.prefab + " is missing"); changes.paths[path] = made[b.prefab].thing; } put_bytes(o, tail);
    const int64_t world = add(like.o->id, std::move(o));

    if (!w.vehicle.empty()) {   // what can be ridden on: the first list of the prefab that has them all
        At all; for (auto& o : game->f.objects) if (o.type == kScript && o.size > 100) if (const At a{kMain, game, &o}; files.script(a) == "CharacterPropsController") all = a; const int64_t part = made[w.vehicle].part; if (!all || !part) return no("the " + small(w.vehicle) + " has no place in the current game"); Bytes u = changes.objects.count(all.o->id) ? changes.objects[all.o->id] : all.bytes();
        const uint32_t n = get<uint32_t>(u, kNumber); if (!n || n > 50 || kNumber + 4 + n * 12 > u.size()) return no("the game's list of vehicles cannot be read"); set(u, kNumber, n + 1); Bytes ref; put_ref(ref, part); u.insert(u.begin() + std::ptrdiff_t(kNumber + 4 + n * 12), ref.begin(), ref.end()); changes.objects[all.o->id] = std::move(u); }

    // And the game's list of side worlds.
    At all; for (auto& o : game->f.objects) if (o.type == kScript && o.size > 200) if (const At a{kMain, game, &o}; files.script(a) == "UniverseConfig") all = a; if (!all) return no("the game's list of worlds was not found"); Bytes u = changes.objects.count(all.o->id) ? changes.objects[all.o->id] : all.bytes();
    for (size_t i = kNumber; i + 16 <= u.size(); i += 4) { const uint32_t n = get<uint32_t>(u, i); if (!n || n > 20 || i + 4 + n * 12 > u.size()) continue; bool worlds = true, mine = false; for (uint32_t k = 0; k < n; k++) { const int64_t id = get<int64_t>(u, i + 8 + k * 12); worlds = worlds && !get<int32_t>(u, i + 4 + k * 12) && (std::any_of(changes.fresh.begin(), changes.fresh.end(), [&](auto& f) { return f.id == id; }) || (files.at(kMain, id) && files.script(files.at(kMain, id)) == "WorldConfig")); mine = mine || id == like.o->id; }
        if (!worlds || !mine) continue; set(u, i, n + 1); Bytes ref; put_ref(ref, world); u.insert(u.begin() + std::ptrdiff_t(i + 4 + n * 12), ref.begin(), ref.end()); changes.objects[all.o->id] = std::move(u); return true; }
    return no("the game's list of side worlds was not found");
}

// ---- kept in a file ----
Bytes pack(const LostWorld& w) {
    auto bin = [](const Bytes& b) { return json::binary(b); }; json sounds = json::array(); for (auto& x : w.sounds) sounds.push_back({{"name", x.name}, {"like", x.like}, {"data", bin(x.data)}, {"links", x.links}, {"paths", x.paths}}); json p = json::array(), m = json::array(), t = json::array(), r = json::array(), s = json::array(), b = json::array(), ids = json::object();
    for (auto& x : w.prefabs) { json parts = json::array(); for (auto& y : x.parts) { json boxes = json::array(), scripts = json::array(); for (auto& z : y.boxes) boxes.push_back(bin(z)); for (auto& z : y.scripts) { json links = json::array(); for (auto& l : z.links) links.push_back(json::array({l.at, l.kind, l.part, l.index, l.name})); scripts.push_back({{"kind", z.kind}, {"data", bin(z.data)}, {"links", links}}); }
            parts.push_back({{"path", y.path}, {"name", y.name}, {"mesh", bin(y.mesh)}, {"place", bin(y.place)}, {"paint", y.paint}, {"boxes", boxes}, {"on", y.on}, {"layer", y.layer}, {"tag", y.tag}, {"scripts", scripts}}); } p.push_back({{"name", x.name}, {"like", x.like}, {"id", x.id}, {"stock", x.stock}, {"sounds", x.sounds}, {"room", bin(x.room)}, {"parts", parts}}); }
    for (auto& x : w.paints) { json n = json::object(), pictures = json::object(); for (auto& [k, v] : x.numbers) n[k] = bin(v); for (auto& [k, v] : x.pictures) pictures[k] = {{"name", v.first}, {"laid", bin(v.second)}}; m.push_back({{"name", x.name}, {"like", x.like}, {"order", x.order}, {"pictures", pictures}, {"numbers", n}}); }
    for (auto& x : w.textures) t.push_back({{"name", x.name}, {"width", x.width}, {"height", x.height}, {"format", x.format}, {"mips", x.mips}, {"data", bin(x.data)}}); for (auto& x : w.pieces) r.push_back({{"name", x.name}, {"data", bin(x.data)}, {"follows", x.follows}}); for (auto& [k, v] : w.script_ids) ids[k] = bin(v);
    for (auto& x : w.stages) { json l = json::array(); for (auto& k : x.picks) { json e = json::array(); for (auto& z : k.list) e.push_back(json::array({z.piece, z.on, z.weight})); l.push_back({{"kind", k.kind}, {"list", e}}); } s.push_back({{"name", x.name}, {"picks", l}, {"rest", bin(x.rest)}}); } for (auto& x : w.backdrops) b.push_back({{"prefab", x.prefab}, {"follows", x.follows}, {"off", x.off}});
    return json::to_cbor(json{{"name", w.name}, {"key", w.key}, {"like", w.like}, {"air", w.air}, {"backdrops", b}, {"road", w.road}, {"entrance", bin(w.entrance)}, {"rules", bin(w.rules)}, {"ride", w.ride}, {"vehicle", w.vehicle}, {"floor", w.floor}, {"shape", bin(w.floor_data)}, {"camera", bin(w.camera)}, {"change", bin(w.change)}, {"scripts", ids}, {"prefabs", p}, {"paints", m}, {"textures", t}, {"pieces", r}, {"stages", s}, {"music", w.music}, {"events", w.events}, {"instead", w.instead}, {"sounds", sounds}, {"controller", {{"kind", w.controller.kind}, {"data", bin(w.controller.data)}}}});
}
bool unpack(const Bytes& data, LostWorld& w) {
    try {
        const json j = json::from_cbor(data); auto bin = [](const json& x) { return Bytes(x.get_binary()); }; w = {}; w.name = j.at("name"); w.key = j.at("key"); w.like = j.at("like"); w.air = j.at("air").get<std::vector<float>>(); w.road = j.at("road"); w.entrance = bin(j.at("entrance")); w.rules = bin(j.at("rules")); w.ride = j.at("ride"); w.vehicle = j.at("vehicle"); w.floor = j.at("floor"); w.floor_data = bin(j.at("shape")); w.camera = bin(j.at("camera")); w.change = bin(j.at("change")); w.music = j.at("music").get<std::vector<std::string>>(); w.events = j.at("events").get<std::map<std::string, std::vector<std::string>>>();
        for (auto& [k, v] : j.at("scripts").items()) w.script_ids[k] = bin(v); for (auto& x : j.at("backdrops")) w.backdrops.push_back({x.at("prefab"), x.at("follows"), x.at("off")}); for (auto& x : j.at("pieces")) w.pieces.push_back({x.at("name"), bin(x.at("data")), x.at("follows").get<std::vector<std::pair<uint32_t, std::string>>>()}); for (auto& x : j.at("textures")) w.textures.push_back({x.at("name"), x.at("width"), x.at("height"), x.at("format"), x.at("mips"), bin(x.at("data"))});
        for (auto& x : j.at("paints")) { NewPaint p; p.name = x.at("name"); p.like = x.at("like"); p.order = x.at("order"); for (auto& [k, v] : x.at("numbers").items()) p.numbers[k] = bin(v); for (auto& [k, v] : x.at("pictures").items()) p.pictures[k] = {v.at("name").get<std::string>(), bin(v.at("laid"))}; w.paints.push_back(std::move(p)); }
        for (auto& x : j.at("prefabs")) { NewPrefab p; p.name = x.at("name"); p.like = x.at("like"); p.id = x.at("id"); p.stock = x.at("stock"); p.sounds = x.value("sounds", std::map<std::string, std::string>()); p.room = bin(x.at("room")); for (auto& y : x.at("parts")) { NewPart q; q.path = y.at("path"); q.name = y.at("name"); q.mesh = bin(y.at("mesh")); q.place = bin(y.at("place")); q.paint = y.at("paint"); q.on = y.at("on"); q.layer = y.at("layer"); q.tag = y.at("tag"); for (auto& z : y.at("boxes")) q.boxes.push_back(bin(z));
                for (auto& z : y.at("scripts")) { NewScript n; n.kind = z.at("kind"); n.data = bin(z.at("data")); for (auto& l : z.at("links")) n.links.push_back({l.at(0), l.at(1), l.at(2), l.at(3), l.at(4)}); q.scripts.push_back(std::move(n)); } p.parts.push_back(std::move(q)); } w.prefabs.push_back(std::move(p)); }
        for (auto& x : j.at("stages")) { NewStage s; s.name = x.at("name"); s.rest = bin(x.at("rest")); for (auto& k : x.at("picks")) { NewStage::Picks l; l.kind = k.at("kind"); for (auto& z : k.at("list")) l.list.push_back({z.at(0), z.at(1), z.at(2)}); s.picks.push_back(std::move(l)); } w.stages.push_back(std::move(s)); }
        if (j.contains("sounds")) for (auto& x : j.at("sounds")) w.sounds.push_back({x.at("name"), x.at("like"), bin(x.at("data")), x.at("links").get<std::vector<std::pair<uint32_t, std::string>>>(), x.at("paths").get<std::vector<std::pair<std::string, std::string>>>()}); if (j.contains("instead")) w.instead = j.at("instead").get<std::map<int32_t, int32_t>>(); if (j.contains("controller")) { w.controller.kind = j.at("controller").at("kind"); w.controller.data = bin(j.at("controller").at("data")); } return true;
    } catch (const std::exception&) { return false; }
}
}  // namespace gru_launcher
