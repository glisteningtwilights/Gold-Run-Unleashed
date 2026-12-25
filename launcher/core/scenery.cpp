#include "scenery.h"
#include "events.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace gru_launcher {
namespace {
std::string small(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
bool starts(const std::string& s, const std::string& with) { return s.compare(0, with.size(), with) == 0; }
bool digit(char c) { return c >= '0' && c <= '9'; }
std::string last_part(const std::string& s) { const size_t p = s.find_last_of('/'); return p == std::string::npos ? s : s.substr(p + 1); }
template <class T> T number(const Bytes& b, uint64_t at) { T v{}; if (at + sizeof v <= b.size()) std::memcpy(&v, b.data() + at, sizeof v); return v; }
std::string text_at(const Bytes& b, uint64_t at) { const uint32_t n = number<uint32_t>(b, at); return n < 200 && at + 4 + n <= b.size() ? std::string(reinterpret_cast<const char*>(b.data() + at + 4), n) : ""; }

struct World { const char *pools, *id, *name, *music; };                 // the start of its scenery list's name (and of its prefabs), and of its audio events
constexpr World kWorlds[] = {{"Hank1", "world-hank", "Hank's world", "musicHank"}, {"Angela1", "world-angela", "Angela's world", "musicAngela"}, {"Ginger1", "world-ginger", "Ginger's world", "musicGinger"}, {"Ben1", "world-ben", "Ben's world", "musicBen"},
    {"Becca1", "world-becca", "Becca's world", "musicNight"}, {"Tom2", "world-tom2", "Tom's snow world", "musicWinter"}, {"Hank2", "world-hank2", "Hank's island world", "musicHawaii"}, {"Ginger2", "world-ginger2", "Ginger's farm world", "musicFarm"}};
struct Home { const char *yard, *id, *name; };
constexpr Home kHomes[] = {{"yard01_", "home-tom", "Tom's home"}, {"yard02_", "home-hank", "Hank's home"}, {"yard03_", "home-angela", "Angela's home"}, {"yard04_", "home-ginger", "Ginger's home"}, {"yard05_", "home-ben", "Ben's home"},
    {"yard06_", "home-becca", "Becca's home"}, {"yard07_", "home-tom2", "Tom's snow home"}, {"yard08_", "home-hank2", "Hank's island home"}, {"yard09_", "home-ginger2", "Ginger's farm home"}};

// Street pieces are called "<world>_<something>Set<number>_<metres>".
struct Piece { std::string set; int metres = 0; };
Piece piece_of(std::string n) { if (n.size() > 4 && n.compare(n.size() - 4, 4, "_new") == 0) n.resize(n.size() - 4); const size_t u = n.size() < 9 ? 0 : n.size() - 3; if (!u || n[u] != '_' || !digit(n[u + 1]) || !digit(n[u + 2]) || !digit(n[u - 1]) || !digit(n[u - 2]) || n.compare(u - 5, 3, "set") != 0) return {}; return {n.substr(0, u), std::atoi(n.c_str() + u + 1)}; }
std::string family(const std::string& n) { const Piece p = piece_of(n); return p.metres ? p.set.substr(0, p.set.size() - 2) + "##" : n; }
// What an obstacle or a passage is, apart from its look: "hank1_double8_trucktrailor01" is a "double8", which the game lays out its runs with.
std::string sort_of(const std::string& n) { const size_t a = n.find('_'), b = a == std::string::npos ? a : n.find('_', a + 1); return b == std::string::npos || piece_of(n).metres ? "" : n.substr(a + 1, b - a - 1); }
std::string unnumbered(std::string s) { while (!s.empty() && digit(s.back())) s.pop_back(); if (!s.empty() && s.back() == '_') s.pop_back(); return s; }
bool fixed(const std::string& prefab) { return prefab.find("_static") != std::string::npos || prefab.find("_background") != std::string::npos || piece_of(prefab).metres; }   // nothing in it moves or is told apart by the game

bool snowy(int r, int g, int b) { return r > 200 && g > 200 && b > 200; }
bool leafy(int r, int g, int b) { return g > r + 20 && g > b + 20; }
bool autumnal(int r, int g, int b) { return r > 170 && g > 70 && g < r - 25 && b < 90; }
std::vector<float> standing(const Matrix& w) {   // the same as a turn, a place and a size
    float r[3][3], size[3]; for (int c = 0; c < 3; c++) { size[c] = std::sqrt(w.m[c] * w.m[c] + w.m[4 + c] * w.m[4 + c] + w.m[8 + c] * w.m[8 + c]); if (size[c] < 1e-6f) return {}; for (int k = 0; k < 3; k++) r[k][c] = w.m[k * 4 + c] / size[c]; }
    if (r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) - r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0]) + r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]) < 0) { size[0] = -size[0]; for (auto& row : r) row[0] = -row[0]; }
    float q[4]; const float t = r[0][0] + r[1][1] + r[2][2]; if (t > 0) { const float s = std::sqrt(t + 1) * 2; q[3] = s / 4; q[0] = (r[2][1] - r[1][2]) / s; q[1] = (r[0][2] - r[2][0]) / s; q[2] = (r[1][0] - r[0][1]) / s; }
    else { const int i = r[0][0] > r[1][1] && r[0][0] > r[2][2] ? 0 : r[1][1] > r[2][2] ? 1 : 2, j = (i + 1) % 3, k = (i + 2) % 3; const float s = std::sqrt(std::max(1e-9f, 1 + r[i][i] - r[j][j] - r[k][k])) * 2; q[i] = s / 4; q[3] = (r[k][j] - r[j][k]) / s; q[j] = (r[j][i] + r[i][j]) / s; q[k] = (r[k][i] + r[i][k]) / s; }
    return {q[0], q[1], q[2], q[3], w.m[3], w.m[7], w.m[11], size[0], size[1], size[2]}; }
bool same_place(const Matrix& a, const Matrix& b) { for (int i = 0; i < 12; i++) if (std::abs(a.m[i] - b.m[i]) > 0.002f) return false; return true; }
double box_difference(const MeshLook& a, const MeshLook& b) { double d = 0; for (int i = 0; i < 6; i++) d = std::max(d, double(std::abs(a.box[i] - b.box[i]))); return d; }
constexpr size_t kNoFog = size_t(-1);
size_t fog_in(const uint8_t* p, size_t n) {   // a world's settings: a colour and three distances, of which the stages before it have unused ones (pure blue)
    for (size_t i = 32; i + 44 <= n; i += 4) { float q[11]; std::memcpy(q, p + i, sizeof q); if (q[3] == 1 && std::all_of(q, q + 3, [](float x) { return x >= 0 && x <= 1; }) && q[0] + q[1] > 0.1f && q[4] >= 1.5f && q[4] < q[5] && q[5] <= q[6] && q[6] <= 1000 && (q[7] != 0 || q[8] != 0) && std::abs(q[7]) <= 200 && std::abs(q[8]) <= 200) return i; } return kNoFog;
}
// The same from an older version. Around 6.8.0 there was one more number between the distances.
std::vector<float> old_fog(const uint8_t* p, size_t n) {
    std::vector<float> f(7); if (const size_t at = fog_in(p, n); at != kNoFog) { std::memcpy(f.data(), p + at, 28); return f; }
    for (size_t i = 32; i + 48 <= n; i += 4) { float q[12]; std::memcpy(q, p + i, sizeof q); if (q[3] == 1 && std::all_of(q, q + 3, [](float x) { return x >= 0 && x <= 1; }) && q[0] + q[1] > 0.1f && q[4] >= 1.5f && q[4] < q[5] && q[6] >= 1.5f && q[7] > q[4] && std::max({q[5], q[6], q[7]}) <= 1000 && (q[8] != 0 || q[9] != 0) && std::abs(q[8]) <= 200 && std::abs(q[9]) <= 200) { std::copy(q, q + 6, f.begin()); f[6] = q[7]; return f; } } return {};
}
// Settings of their own with the scenery of another world: the boss fight in the middle of a run, and the modes besides it.
// What the current game's leftover side worlds lack: the big tunnel one leaves them through. Their runs still ask for it by its number.
struct Lack { const char *prefab, *pools, *world, *name; int32_t number; };
constexpr Lack kLacks[] = {{"tunnel_medieval", "ExtractionMedievalWorld", "extractionmedievalworld", "Medieval's tunnel", -490941984}, {"tunnel_crazyplanet", "ExtractionWackyWorld", "extractionwackyplanet", "Wacky Planet's tunnel", 1846448413}};
const std::map<std::string, std::vector<std::string>> kAlso = {{"Tom1World", {"BossfightWorld", "RaceWorld", "RaceWorldShort", "TimeTrialWorld"}}, {"Hank1World", {"SurvivalWorld"}}};
// A material that paints a sky takes its colours from one row of a picture that all skies share.
const std::string kSkies = "GradientMap_TEX_RGB24";
// Events for which the whole city was dressed up, and how that is called in the files; the music it had then.
bool carried(const std::string& n) { return (starts(n, "robberbag-") || starts(n, "robberprop") || starts(n, "vault-")) && n.find('-') != std::string::npos; }   // what the robbers carry, dressed up for an event: "vault-birthdaytomcake"
const std::string kItem = "missionitem_";   // "missionitem_1" today, "missionitem_dragon" in the first years
struct Feast { const char *key, *name, *music; }; const Feast kFeasts[] = {{"birthdaytom", "10th Anniversary", "music10YearsAnniversary"}, {"summersports", "Summer of Sports", ""}};
struct Paint { bool sky = false; float value = 0, wide = 1, from = 0; std::vector<float> rest; };   // rest: all its other numbers
struct Bent { size_t mesh = 0, paint = 0; uint32_t bones = 0; };   // in what draws a model with bones: where its mesh and its first material are, and how many bones it has. They stand before its end: the mesh, a list of bones, an empty list, the main bone, a box and a switch
Bent bent_in(const Bytes& b) {
    for (uint32_t n = 1; n < 60 && b.size() > 160 + 12 * size_t(n); n++) { const size_t mesh = b.size() - 60 - 12 * size_t(n); if (number<uint32_t>(b, mesh + 12) != n || number<uint32_t>(b, mesh + 16 + 12 * n) || number<int32_t>(b, mesh)) continue;
        for (uint32_t m = 1; m < 5; m++) if (const size_t at = mesh - 60 - 12 * size_t(m); number<uint32_t>(b, at) == m && !number<int32_t>(b, at + 4) && number<int64_t>(b, at + 8)) return {mesh, at + 4, n}; }
    return {}; }
std::string bone_name(const Bytes& file, const std::map<int64_t, const UnityObject*>& by, int64_t place) { const auto o = by.find(place); const auto t = o == by.end() ? by.end() : by.find(number<int64_t>(file, o->second->start + 4)); return t == by.end() ? "" : small(text_at(file, t->second->start + 8 + 12 * number<uint32_t>(file, t->second->start))); }
Paint paint_of(const uint8_t* p, size_t n) {
    Paint o; auto find = [&](const char* name) { const size_t k = std::strlen(name); for (size_t i = 0; i + 4 + k + 28 <= n; i += 4) { uint32_t l; std::memcpy(&l, p + i, 4); if (l == k && std::memcmp(p + i + 4, name, k) == 0) return i + 4 + (k + 3) / 4 * 4; } return n; };
    const size_t v = find("_GradientValue"), t = find("_MainTex"); if (v >= n || t >= n) return o; o.sky = true; std::memcpy(&o.value, p + v, 4); std::memcpy(&o.wide, p + t + 12, 4); std::memcpy(&o.from, p + t + 20, 4);
    for (const char* x : {"_ZTest", "_ZWrite", "_SrcBlend", "_DstBlend", "_Cull"}) { float f = -1; if (const size_t i = find(x); i < n) std::memcpy(&f, p + i, 4); o.rest.push_back(f); } return o;
}
std::vector<int> sky_row(const Texture& t, float value) {
    std::vector<int> o; if (t.format != 3 || t.width < 16 || t.height < 1 || t.data.size() < size_t(t.width) * size_t(t.height) * 3) return o; const int row = std::clamp(int(value * float(t.height)), 0, t.height - 1);   // rows are kept from the bottom up
    for (int i = 0; i < 16; i++) for (int c = 0; c < 3; c++) o.push_back(t.data[(size_t(row) * size_t(t.width) + size_t(i * (t.width - 1) / 15)) * 3 + size_t(c)]); return o;
}
// About the average colour of a picture in ETC (each block of 8 bytes has two colours of its own); empty for others.
std::vector<int> etc_colour(const Texture& t) {
    const size_t blocks = size_t(t.width / 4) * size_t(t.height / 4); if (t.format != 34 || !blocks || t.data.size() < blocks * 8) return {}; int64_t sum[3] = {}; for (size_t i = 0; i < blocks; i++) for (size_t c = 0; c < 3; c++) { const int b = t.data[i * 8 + c]; if (t.data[i * 8 + 3] & 2) { const int d = (b & 7) - (b & 4 ? 8 : 0); sum[c] += ((b >> 3) * 2 + d) * 255 / 62; } else sum[c] += ((b >> 4) + (b & 15)) * 255 / 30; }
    return {int(sum[0] / int64_t(blocks)), int(sum[1] / int64_t(blocks)), int(sum[2] / int64_t(blocks))};
}
const std::vector<int> kAsphalt = {73, 72, 104};                          // by the same measure, the city's road without a theme, in every version so far
const char* kCityRoad = "C_roadAsphalt01_TEX_RGB";
int sky_difference(const std::vector<int>& a, const std::vector<int>& b) { if (a.size() != b.size() || a.empty()) return 999; int d = 0; for (size_t i = 0; i < a.size(); i++) d = std::max(d, std::abs(a[i] - b[i])); return d; }
// Side worlds the current game has as well, of which an older version can take the place: what their settings are called, and their id.
const std::map<std::string, std::string> kStillThere = {{"AncientWorld", "ancientworld"}, {"MedievalWorld", "extractionmedievalworld"}, {"OlympicWorld", "olympicworld"}, {"SantaWorld", "santaworld"}, {"WackyPlanetWorld", "extractionwackyplanet"}};
const char* lost_name(const std::string& world) {   // of a side world the current game no longer has, or has in another version
    if (auto s = kStillThere.find(world); s != kStillThere.end()) for (auto& w : side_worlds()) if (w.id == s->second) return w.name;
    if (world.size() < 8 || world.compare(world.size() - 5, 5, "World") != 0) return nullptr; const std::string id = small(world); if (own_side_worlds().count(id)) return nullptr;
    for (auto& w : side_worlds()) if (w.id == id) return w.name; return nullptr;
}
const std::string kNightLights = "/glow";                                 // in old streets: lit windows and their light on the pavement: the game switched them on at night only, which today's streets do without
constexpr double kColour = 0.08, kSize = 0.25;                            // less than this is another version of the engine packing the same model
}  // namespace

struct Scenery::Data {
    struct Model { Bytes mesh; MeshLook look; std::string material; Paint paint; Sky sky; bool coloured() const { return !look.colours.empty(); } };
    Bytes file; UnityFile f; std::map<int64_t, const UnityObject*> by; std::map<std::string, std::vector<Part>> now; std::map<std::string, std::set<std::string>> pools; std::set<std::string> families, sorts;
    std::map<std::string, std::vector<Part>> old; std::map<std::string, std::vector<std::string>> old_music; struct Worn { std::string host, feast, what; bool instead = false; }; std::vector<Worn> worn; std::map<int64_t, Model> models; std::map<int64_t, std::pair<Paint, Sky>> skies; Texture picture; Bytes old_picture; std::map<std::string, std::vector<float>> old_fog; std::map<std::string, float> old_view; DataFile game; FindBytes outside;
    std::map<std::string, int64_t> pieces, materials; std::map<std::string, int32_t> ids; std::map<std::string, std::string> roads;   // what runs are made of, the numbers of the prefabs in it, the picture on each world's road
    std::map<std::string, std::string> lost_in; WhereThings parts_in; std::map<std::string, std::pair<std::string, int64_t>> surf; std::string city_in; std::pair<std::string, int64_t> city_tune[2]; std::map<std::pair<std::string, int64_t>, std::string> tunes; std::map<std::string, Bytes> others;   // where the settings of lost worlds are, and in which files prefabs are; the audio events of the surfboard and of boats; the settings of the city, its two audio events, and the names of all those with music; other files of the current game
    GameFiles now_files{[this](const std::string& n) -> const Bytes& { if (n == "resources.assets") return file; auto i = others.find(n); if (i == others.end()) { Bytes b; for (auto& e : game.nodes()) if (e.name == n) b = game.read(e.start, e.size); i = others.emplace(n, std::move(b)).first; } return i->second; }};
    NowGame current() { return {now_files, now, pools, materials}; }
    PrefabIds old_ids; std::set<std::string> old_piece_files; std::map<std::string, Bytes> old_roads;

    Model model(const Part& p) {   // of the current game
        if (auto m = models.find(p.object); m != models.end()) return m->second; Model m; if (auto o = by.find(p.mesh.id); o != by.end() && o->second->type == 43) { m.mesh = convert_mesh(file.data() + o->second->start, o->second->size, outside); m.look = mesh_look(m.mesh); }
        if (auto o = by.find(p.material.id); o != by.end() && o->second->type == 21) { m.material = text_at(file, o->second->start); if (auto s = skies.find(p.material.id); s != skies.end()) { m.paint = s->second.first; m.sky = s->second.second; } } return models[p.object] = m;
    }
    using Room = std::array<float, 6>;
    static Room room(const std::vector<Part>& parts, const std::function<Model(const Part&)>& model) {   // from where to where a prefab reaches
        Room r = {9e9f, 9e9f, 9e9f, -9e9f, -9e9f, -9e9f}; for (const Part& p : parts) if (p.mesh.id && p.on) if (const Model m = model(p); m.coloured() && !m.paint.sky) for (int i = 0; i < 8; i++) { const float x = m.look.box[size_t(i & 1 ? 3 : 0)], y = m.look.box[size_t(i & 2 ? 4 : 1)], z = m.look.box[size_t(i & 4 ? 5 : 2)];
            for (size_t k = 0; k < 3; k++) { const float v = p.place.m[k * 4] * x + p.place.m[k * 4 + 1] * y + p.place.m[k * 4 + 2] * z + p.place.m[k * 4 + 3]; r[k] = std::min(r[k], v); r[k + 3] = std::max(r[k + 3], v); } } return r; }
};
Scenery::Scenery() : d(std::make_unique<Data>()) {}
Scenery::~Scenery() = default;

bool Scenery::open(const std::filesystem::path& data, std::string& error) {
    try {
        DataFile& in = d->game; if (!in.open(data, error)) return false; d->outside = [&in](const std::string& n, uint64_t at, uint64_t size) { for (auto& e : in.nodes()) if (e.name == last_part(n) && at + size <= e.size) return in.read(e.start + at, size); return Bytes(); }; for (auto& n : in.nodes()) if (n.name == "resources.assets") d->file = in.read(n.start, n.size); if (d->file.empty()) { error = "the game's data is laid out differently than expected"; return false; }
        d->f = read_unity_file(d->file.data(), d->file.size()); for (auto& o : d->f.objects) d->by[o.id] = &o; d->now = prefabs(d->file, d->f, [](const std::string&) { return true; });
        std::map<int64_t, std::string> outer; for (auto& [n, p] : d->now) outer[p[0].object] = n;
        const std::string end = "PrefabPoolsConfig"; for (auto& o : d->f.objects) if (o.type == 114 && o.size > 60) {   // a world's scenery list: components of the prefabs
            const std::string n = text_at(d->file, o.start + 28); if (n.size() <= end.size() || n.compare(n.size() - end.size(), end.size(), end) != 0) continue; auto& list = d->pools[n.substr(0, n.size() - end.size())];
            for (uint64_t i = 32; i + 12 <= o.size; i += 4) { if (number<int32_t>(d->file, o.start + i)) continue; const auto c = d->by.find(number<int64_t>(d->file, o.start + i + 4)); if (c == d->by.end() || c->second->type != 114) continue; if (auto p = outer.find(number<int64_t>(d->file, c->second->start + 4)); p != outer.end()) list.insert(p->second); }
        }
        for (auto& o : d->f.objects) if (o.type == 28 && texture_name(d->file.data() + o.start, o.size) == kSkies) read_texture(d->file.data() + o.start, o.size, d->outside, d->picture);
        for (auto& o : d->f.objects) if (o.type == 21) if (const Paint p = paint_of(d->file.data() + o.start, o.size); p.sky) d->skies[o.id] = {p, {sky_row(d->picture, p.value), p.wide, p.from}};
        for (auto& [n, p] : d->now) d->families.insert(family(n)); for (auto& [w, list] : d->pools) if (w != "Global") for (auto& n : list) if (!fixed(n)) d->sorts.insert(sort_of(n)); d->sorts.erase("");
        for (auto& o : d->f.objects) if (o.type == 21) d->materials.emplace(text_at(d->file, o.start), o.id);
        std::set<int32_t> used; for (auto& o : d->f.objects) if (o.type == 114 && o.size > 300) if (const std::string n = text_at(d->file, o.start + 28); n.find('_') != std::string::npos) if (const auto in = prefabs_in_piece(d->file.data() + o.start, o.size); !in.empty()) { d->pieces[n] = o.id; used.insert(in.begin(), in.end()); }
        for (auto& o : d->f.objects) if (o.type == 114 && o.size > 36 && !number<uint32_t>(d->file, o.start + 28)) if (auto p = outer.find(number<int64_t>(d->file, o.start + 4)); p != outer.end()) if (const int32_t id = number<int32_t>(d->file, o.start + 32); used.count(id)) d->ids[p->second] = id;
        auto refers = [&](const UnityObject& o, int type, const std::string& with) { for (uint64_t i = 28; i + 12 <= o.size; i += 4) if (!number<int32_t>(d->file, o.start + i)) if (auto x = d->by.find(number<int64_t>(d->file, o.start + i + 4)); x != d->by.end() && x->second->type == type && text_at(d->file, x->second->start).find(with) != std::string::npos) return x->second; return static_cast<const UnityObject*>(nullptr); };
        for (auto& w : kWorlds) for (auto& o : d->f.objects) if (o.type == 114 && text_at(d->file, o.start + 28) == std::string(w.pools) + "World") if (const UnityObject* paint = refers(o, 21, "Floor")) if (const UnityObject* t = refers(*paint, 28, "oad")) d->roads[w.pools] = texture_name(d->file.data() + t->start, t->size);
        return true;
    } catch (const std::exception& e) { error = e.what(); return false; }
}

void Scenery::read(const std::string& name, const Bytes& file, const UnityFile& f) {
    for (auto& o : f.objects) if (o.type == 114 && o.size > 36) { if (!number<uint32_t>(file, o.start + 28)) { if (const int32_t id = number<int32_t>(file, o.start + 32); std::abs(int64_t(id)) > 1000000) d->parts_in.by_number[id].insert(name); }   // prefabs are known by large numbers
            else if (const std::string n = o.size > 200 ? text_at(file, o.start + 28) : ""; lost_name(n)) d->lost_in[n] = name; }
        else if (o.type == 1) if (const uint32_t n = number<uint32_t>(file, o.start); n < 100) if (const std::string t = text_at(file, o.start + 8 + n * (f.old ? 16 : 12)); std::any_of(rides().begin(), rides().end(), [&](const Ride& r) { return t == r.vehicle; })) d->parts_in.by_name[t].insert(name);
    std::map<int64_t, std::string> outer; for (auto& [n, parts] : prefabs(file, f, [&](const std::string& s) { return d->families.count(family(s)) || d->sorts.count(sort_of(s)) || d->families.count(s.substr(0, s.rfind('_'))) || starts(s, "worlds-") || starts(s, "events-") || starts(s, kItem) || carried(s) || std::any_of(std::begin(kLacks), std::end(kLacks), [&](const Lack& l) { return s == l.prefab; }); })) {
        const std::string key = n.substr(0, n.find('~')); outer[parts[0].object] = key; d->parts_in.by_name[key].insert(name); auto& have = d->old[key]; if (have.size() >= parts.size()) continue; have = parts; for (Part& p : have) for (Ref* r : {&p.mesh, &p.material}) if (r->file.empty()) r->file = name; }
    for (auto& o : f.objects) if (o.type == 114 && o.size > 36) { if (auto p = outer.find(number<int64_t>(file, o.start + 4)); p != outer.end() && !number<uint32_t>(file, o.start + 28)) d->old_ids.emplace(number<int32_t>(file, o.start + 32), p->second); else if (d->pieces.count(text_at(file, o.start + 28))) d->old_piece_files.insert(name); }
        else if (o.type == 28) if (const std::string t = small(texture_name(file.data() + o.start, o.size)); starts(t, "c_road")) for (auto& x : kFeasts) if (t.find(x.key) != std::string::npos) d->old_roads[x.key].assign(file.begin() + std::ptrdiff_t(o.start), file.begin() + std::ptrdiff_t(o.start + o.size));
    for (auto& o : f.objects) if (o.type == 28) for (auto& [w, n] : d->roads) if (texture_name(file.data() + o.start, o.size) == n) d->old_roads[n].assign(file.begin() + std::ptrdiff_t(o.start), file.begin() + std::ptrdiff_t(o.start + o.size));
    const std::string dress = "ReskinnableWorldTokenEvents/";   // what a thing in the city wears for an event: the path of another prefab, and whether that replaces its own model
    for (auto& o : f.objects) if (o.type == 114 && o.size > 100 && !number<uint32_t>(file, o.start + 28)) if (auto p = outer.find(number<int64_t>(file, o.start + 4)); p != outer.end()) for (uint64_t i = 32; i + 60 < o.size; i += 4) {
        const uint32_t n = number<uint32_t>(file, o.start + i); if (n < 40 || n > 190 || i + 4 + n > o.size) continue; const std::string t = text_at(file, o.start + i); const size_t at = t.find(dress), end = at == std::string::npos ? at : t.find('/', at + dress.size()); if (end == std::string::npos) continue;
        i += 4 + (n + 3) / 4 * 4; if (number<uint32_t>(file, o.start + i) == 32) i += 36; d->worn.push_back({p->second, small(t.substr(at + dress.size(), end - at - dress.size())), small(last_part(t)), number<uint32_t>(file, o.start + i) == 1}); }
    // In 2017 a list had three audio events for each world, one row after another: its music, the same while running, and a short one. The city came first, and its music had another name with each theme.
    for (auto& o : f.objects) if (o.type == 114 && o.size > 400 && o.size < 2000 && !number<uint32_t>(file, o.start + 28) && d->city_tune[0].first.empty()) for (uint64_t i = 32; i + 184 <= o.size; i += 4) {
        const uint64_t at = o.start + i; const int32_t in = number<int32_t>(file, at); if (in < 1 || size_t(in) > f.others.size()) continue; bool rows = true; for (int k = 0; k < 4; k++) { const uint64_t row = at + uint64_t(k) * 40; const int64_t id = number<int64_t>(file, row + 4); rows = rows && id > 0 && number<int32_t>(file, row) == in && number<int32_t>(file, row + 12) == in && number<int64_t>(file, row + 16) == id + 1 && number<int32_t>(file, row + 24) == in; } if (!rows) continue;
        for (int k = 0; k < 2; k++) d->city_tune[k] = {last_part(f.others[size_t(in) - 1]), number<int64_t>(file, at + 4) + k}; break; }
    for (auto& o : f.objects) if (o.type == 28 && d->old_picture.empty() && texture_name(file.data() + o.start, o.size) == kSkies) d->old_picture.assign(file.begin() + std::ptrdiff_t(o.start), file.begin() + std::ptrdiff_t(o.start + o.size));
        else if (o.type == 114 && o.size > 200) if (const std::string n = text_at(file, o.start + 28); (n.size() > 6 && n.compare(n.size() - 5, 5, "World") == 0)) { if (n == "Tom1World") d->city_in = name; if (auto fog = old_fog(file.data() + o.start, o.size); !fog.empty()) d->old_fog[n] = fog;
            if (const float view = number<float>(file, o.start + o.size - 24); f.old && view >= 50 && view <= 300) d->old_view[n] = view; }   // near the end, before a speed, a number and the world's controller
    for (auto& o : f.objects) if (o.type == 114 && o.size > 60) if (const std::string n = text_at(file, o.start + 28); (starts(n, "surf-") || n.find("oat.Audio") != std::string::npos || starts(n, "boat")) && n.find(".Audio") != std::string::npos) d->surf[n] = {name, o.id}; else if (starts(n, "music")) if (auto m = music_paths(file.data() + o.start, o.size); !m.empty()) { d->old_music[n] = m; d->tunes[{name, o.id}] = n; }
}

std::vector<SceneryLook> Scenery::compare(const std::string& version, const std::function<Bytes(const std::string&)>& whole) {
    using Model = Data::Model; auto say = [&](const std::string& s) { if (report) report(s); };
    // Which of the old prefabs stands for which: the same name, or for street pieces the same set, another one of its family, or shorter pieces one after another.
    struct Match { std::string old; int times = 1; bool other = false; };   // other: not the same thing, only one that serves the same purpose
    auto match = [&](const std::string& n) -> Match {
        for (const char* end : {"", "_new"}) if (d->old.count(n + end)) return {n + end, 1};
        const Piece want = piece_of(n); if (!want.metres) return {}; Match best; int points = 0;
        for (auto& [o, parts] : d->old) if (family(o) == family(n)) { const Piece p = piece_of(o); const int times = want.metres / p.metres; if (times < 1 || times > 3 || times * p.metres != want.metres) continue; const int mine = (p.set == want.set ? 2 : 0) + (times == 1 ? 3 : 0) + 1; if (mine > points) { points = mine; best = {o, times}; } }
        return best;
    };
    std::map<std::string, Match> pairs; std::map<std::string, std::set<int64_t>> meshes, materials;
    auto wanted = [&](const std::string& o) { for (const Part& p : d->old[o]) { if (p.mesh.id) meshes[p.mesh.file].insert(p.mesh.id); if (p.mesh.id && p.material.id) materials[p.material.file].insert(p.material.id); } };
    std::map<std::string, std::vector<std::string>> maybe;   // obstacles and passages the old version did not have, and those of the same sort that it had
    for (auto& [n, parts] : d->now) if (Match m = match(n); !m.old.empty()) { pairs[n] = m; wanted(m.old); }
        else if (const std::string sort = sort_of(n); !sort.empty() && !fixed(n)) for (auto& w : kWorlds) if (starts(n, small(w.pools) + "_") && d->pools[std::string(w.pools) + "World"].count(n)) for (auto& [o, old_parts] : d->old) if (sort_of(o) == sort && (starts(o, small(w.pools) + "_") || starts(o, "city_"))) { maybe[n].push_back(o); wanted(o); }
    for (auto& x : d->worn) if (d->old.count(x.what)) wanted(x.what);
    for (auto& [n, parts] : std::map(d->old)) if (carried(n) || starts(n, kItem)) wanted(n);
    std::string last; Bytes b;   // the last such file stays unpacked: thousands of models are in the same one
    const FindBytes part_of = [&](const std::string& n, uint64_t at, uint64_t size) { if (last != last_part(n)) { last = last_part(n); b = whole(last); } return at + size <= b.size() ? Bytes(b.begin() + std::ptrdiff_t(at), b.begin() + std::ptrdiff_t(at + size)) : Bytes(); };
    std::map<std::pair<std::string, int64_t>, Model> old; std::map<std::pair<std::string, int64_t>, std::pair<std::string, Paint>> names; Texture picture; if (!d->old_picture.empty()) read_texture(d->old_picture.data(), d->old_picture.size(), part_of, picture); std::set<std::string> files; for (auto* list : {&meshes, &materials}) for (auto& [n, ids] : *list) files.insert(n);
    for (auto& n : files) try { const Bytes b = whole(n); const UnityFile f = read_unity_file(b.data(), b.size()); for (auto& o : f.objects) {
        if (o.type == 43 && meshes[n].count(o.id)) { Model& m = old[{n, o.id}]; m.mesh = convert_mesh(b.data() + o.start, o.size, part_of); m.look = mesh_look(m.mesh); } else if (o.type == 21 && materials[n].count(o.id)) names[{n, o.id}] = {text_at(b, o.start), paint_of(b.data() + o.start, o.size)}; } } catch (const std::exception&) {}
    auto was = [&](const Part& p) { Model m; if (auto i = old.find({p.mesh.file, p.mesh.id}); i != old.end()) m = i->second; if (auto i = names.find({p.material.file, p.material.id}); i != names.end()) { m.material = i->second.first; m.paint = i->second.second; if (m.paint.sky) m.sky = {sky_row(picture, m.paint.value), m.paint.wide, m.paint.from}; } return m; };

    // Of those the one that takes up the same room, so that running, jumping and sliding past it stay as they are; if there are several, one of the same world. The hill around a tunnel can have any size.
    using Room = Data::Room; const auto room = &Data::room;
    for (auto& [n, list] : maybe) {
        const Room now = room(d->now[n], [&](const Part& p) { return d->model(p); }); if (now[0] > now[3]) continue; std::string best; float least = 1;
        for (auto& o : list) { const Room then = room(d->old[o], was); if (then[0] > then[3]) { say("    " + n + ": " + o + " cannot be read"); continue; } float off = 0; for (size_t k = 0; k < 6; k++) if (k % 3 == 2 || sort_of(n) != "tunnel") off = std::max(off, std::abs(now[k] - then[k]) / std::max(0.3f, 0.3f * (now[k % 3 + 3] - now[k % 3]))); if (off < 1) off = off * 0.5f + (o.substr(0, o.find('_')) == n.substr(0, n.find('_')) ? 0 : 0.5f);
            say("    " + n + " could be " + o + ": " + std::to_string(off)); if (off < least) { least = off; best = o; } }
        if (!best.empty()) { pairs[n] = {best, 1, true}; say("    " + n + " becomes " + best); }
    }

    struct Result { std::vector<SceneryPart> parts; int same = 0, changed = 0, gone = 0, painted = 0; };   // painted: changed in colour, not only moved a little
    // `which` says whether a part of the current prefab is up for a change.
    auto look_at = [&](const std::string& n, const std::function<bool(const Part&, const Model&)>& which, Result& out) {
        const Match& m = pairs.at(n); const auto& before = d->old.at(m.old); const auto& after = d->now.at(n); std::map<std::string, const Part*> by_path; for (const Part& p : before) { by_path[p.path] = &p; if (m.other) by_path.emplace(unnumbered(p.path), &p); } std::set<const Part*> used; std::vector<std::pair<const Part*, const Part*>> both; std::vector<const Part*> alone;
        for (const Part& p : after) { auto o = by_path.find(p.path); if (o == by_path.end() && p.path.size() > 2 && p.path.compare(p.path.size() - 2, 2, "_g") == 0) o = by_path.find(p.path.substr(0, p.path.size() - 2)); if (o == by_path.end() && m.other) o = by_path.find(unnumbered(p.path)); if (o == by_path.end() || (p.mesh.id && !o->second->mesh.id)) { alone.push_back(&p); continue; } used.insert(o->second); both.push_back({&p, o->second}); }
        auto coloured = [&](const Part& p) { return p.mesh.id && p.on && was(p).coloured(); }; bool extra = false; for (const Part& p : before) extra |= !used.count(&p) && coloured(p);
        const bool still = fixed(n);
        if (still && (extra || m.times > 1)) {   // cut up differently: everything old goes into the first model, the others are switched off
            Shape all, current; Shape one; std::map<std::string, Shape> layers; const Part* host = nullptr; for (const Part& p : after) if (p.mesh.id && p.on && d->model(p).coloured() && which(p, d->model(p))) { host = &p; break; }
            const std::string paint = host ? d->model(*host).material : "";   // see-through things like shadows stay layers of their own, in the current game's material of that name
            for (const Part& p : before) if (coloured(p) && read_shape(was(p).mesh, one)) { const std::string own = was(p).material; if (p.path == kNightLights) continue; const bool same = own == paint || !d->materials.count(own); if (same && own != paint && (p.path.find("shadow") != std::string::npos || p.path.find("glow") != std::string::npos)) continue; Shape& to = same ? all : layers[own]; for (int i = 0; i < m.times; i++) { Matrix w = p.place; w.m[11] += float(i * piece_of(m.old).metres); add_shape(to, one, w); } }
            for (const Part& p : after) if (p.mesh.id && p.on && d->model(p).coloured() && which(p, d->model(p)) && d->model(p).material == paint) { if (read_shape(d->model(p).mesh, one)) add_shape(current, one, p.place); }
            if (host && !all.corners.empty()) {
                const MeshLook a = mesh_look(make_mesh("", all)), b = mesh_look(make_mesh("", current)); const double c = colour_difference(a, b), s = box_difference(a, b); say("    " + n + ": put together from " + m.old + " x" + std::to_string(m.times) + ", colour " + std::to_string(c) + ", size " + std::to_string(s));
                if (c < kColour && s < kSize) { out.same++; return; }
                const Matrix back = host->place.inverse(); std::vector<Shape> moved(1); add_shape(moved[0], all, back); SceneryPart whole_part{n, host->path, {}, {}, {}}; if (host->painted) for (auto& [paint_name, shape] : layers) { moved.emplace_back(); add_shape(moved.back(), shape, back); whole_part.layers.push_back(paint_name); }
                whole_part.mesh = make_mesh(last_part(n + host->path), moved); out.parts.push_back(whole_part); out.changed++; out.painted += c >= kColour;
                for (const Part& p : after) if (&p != host && p.on && p.path.size()) { const Model now = d->model(p); if (p.mesh.id ? (now.coloured() || p.path.find("shadow") != std::string::npos) && which(p, now) : !by_path.count(p.path) && std::none_of(after.begin(), after.end(), [&](const Part& q) { return starts(q.path, p.path + "/"); })) out.parts.push_back({n, p.path, {}, {}}); }
                for (auto& [p, o] : both) if (p->mesh.id) { const Model now = d->model(*p), then = was(*o); if (now.paint.sky && then.paint.sky && sky_difference(now.sky.colours, then.sky.colours) > 6 && !then.sky.colours.empty()) { say("    " + n + p->path + ": another sky"); out.parts.push_back({n, p->path, {}, then.sky}); } }
                return; }
        }
        bool reshaped = false; std::vector<std::pair<const Part*, const Part*>> plain;
        for (auto& [p, o] : both) {
            if (!p->mesh.id) { if (still && p->on && !o->on) out.parts.push_back({n, p->path, {}, {}}); continue; }
            const Model now = d->model(*p), then = was(*o); if (!which(*p, now)) continue; if (now.mesh.empty() || then.mesh.empty() || !now.coloured() || !then.coloured()) { plain.push_back({p, o}); continue; }
            if (std::any_of(before.begin(), before.end(), [&](const Part& q) { return !used.count(&q) && coloured(q) && starts(q.path, o->path + "/"); })) { say("    " + n + p->path + ": was built differently"); continue; }
            const double c = colour_difference(now.look, then.look), s = box_difference(now.look, then.look); if (c < kColour && s < kSize) { out.same++; continue; }
            say("    " + n + p->path + ": colour " + std::to_string(c) + ", size " + std::to_string(s)); Bytes mesh = then.mesh; if (!same_place(p->place, o->place)) { Shape a, b; if (!read_shape(then.mesh, a)) continue; add_shape(b, a, p->place.inverse() * o->place); mesh = make_mesh(last_part(n + p->path), b); }
            out.parts.push_back({n, p->path, mesh, {}}); out.changed++; out.painted += c >= kColour; reshaped |= s >= kSize; }
        for (auto& [p, o] : plain) { const Model now = d->model(*p), then = was(*o); if (now.paint.sky && then.paint.sky) { if (sky_difference(now.sky.colours, then.sky.colours) > 6 && !then.sky.colours.empty()) { say("    " + n + p->path + ": another sky"); out.parts.push_back({n, p->path, {}, then.sky}); } continue; }
            if (now.coloured() == then.coloured() && !then.mesh.empty() && !now.mesh.empty() && now.material == then.material && same_place(p->place, o->place)) { if (box_difference(now.look, then.look) >= kSize) { say("    " + n + p->path + ": size (" + now.material + ")"); out.parts.push_back({n, p->path, then.mesh, {}}); } }
            else if (still && reshaped && p->path.find("shadow") != std::string::npos) out.parts.push_back({n, p->path, {}, {}}); }   // of something that is no longer there
        for (const Part* p : alone) { const Model now = d->model(*p); if (!which(*p, now) || !p->on) continue; if (p->mesh.id) out.gone++; if (still && (p->mesh.id ? now.coloured() : std::none_of(after.begin(), after.end(), [&](const Part& q) { return starts(q.path, p->path + "/"); }))) { say("    " + n + p->path + ": not there"); out.parts.push_back({n, p->path, {}, {}}); } }
    };
    auto flat = [](const Part& p, const Model& m) { return m.look.box[4] < 0.05f && !p.path.empty(); };   // lawns and shadows go with the season, buildings with the home
    auto any = [](const Part&, const Model&) { return true; };

    std::map<std::string, Bytes> read; auto all_of = [&](const std::string& n) -> const Bytes& { auto i = read.find(n); if (i == read.end()) i = read.emplace(n, whole(n)).first; return i->second; };
    auto add_clips = [&](SceneryLook& l) {   // the recordings of its music
        if (l.music.empty()) return; const std::string list = all_of("globalgamemanagers").empty() ? "mainData" : "globalgamemanagers"; const Bytes& b = all_of(list); std::set<std::string> want; for (auto& s : l.music) want.insert(small(s));
        try { const UnityFile f = read_unity_file(b.data(), b.size()); for (auto& [path, place] : resource_paths(b, f)) { const auto [where, id] = place;
            if (!want.count(path) || where < 0 || size_t(where) > f.others.size()) continue; const std::string in = where ? f.others[size_t(where) - 1] : list; const Bytes& c = all_of(in); const UnityFile g = read_unity_file(c.data(), c.size());
            for (auto& x : g.objects) if (x.id == id && x.type == 83) { Clip clip; if (read_clip(c.data() + x.start, x.size, [&](const std::string& n, uint64_t from, uint64_t size) { const Bytes& s = all_of(last_part(n)); return from + size <= s.size() ? Bytes(s.begin() + std::ptrdiff_t(from), s.begin() + std::ptrdiff_t(from + size)) : Bytes(); }, clip)) l.clips[path] = clip; } } } catch (const std::exception&) {}
    };
    std::map<std::string, std::pair<int32_t, int64_t>> have; if (const auto* now = d->now_files.open("globalgamemanagers")) have = resource_paths(*now->bytes, now->f);
    auto with_recordings = [&](LostWorld& w, SceneryLook& l) {   // of its sounds; those without any are left out
        SceneryLook found; for (auto& s : w.sounds) for (auto& [path, was] : s.paths) if (!have.count(small(path))) found.music.push_back(was); add_clips(found);
        w.sounds.erase(std::remove_if(w.sounds.begin(), w.sounds.end(), [&](NewSound& s) { bool all = true, own = false; for (auto& [path, was] : s.paths) if (!have.count(small(path))) { const auto c = found.clips.find(small(was)); all = all && c != found.clips.end(); own = true; } const bool good = all && !s.paths.empty() && (own || s.like.size() || s.data.size()); say("  " + s.name + (good ? ": brought along, with " + std::to_string(s.paths.size()) + " recordings" : ": what it plays is not there either")); if (good) for (auto& [path, was] : s.paths) if (const auto c = found.clips.find(small(was)); c != found.clips.end()) l.clips[small(path)] = c->second; return !good; }), w.sounds.end()); };
    auto add_music = [&](SceneryLook& l, const std::string& event) {   // what the world's two audio events play, if that is not what they play now
        for (const char* end : {".Audio", "Run.Audio"}) { const auto o = d->old_music.find(event + end); if (o == d->old_music.end()) continue;
            for (auto& [id, x] : d->by) if (x->type == 114 && x->size > 60 && text_at(d->file, x->start + 28) == event + end) { auto now = music_paths(d->file.data() + x->start, x->size); auto tune = [](std::vector<std::string> v) { for (auto& s : v) s = small(last_part(s)); return v; }; if (tune(now) != tune(o->second)) { l.events.push_back(event + end); l.music = o->second; } } }
        add_clips(l);
    };

    std::map<std::string, std::map<int64_t, std::string>> scripts; const ScriptName script = [&](const std::string& in, int64_t id) { auto s = scripts.find(in); if (s == scripts.end()) { s = scripts.emplace(in, std::map<int64_t, std::string>()).first; try { const Bytes& b = all_of(last_part(in)); const UnityFile f = read_unity_file(b.data(), b.size()); for (auto& o : f.objects) if (o.type == 115) s->second[o.id] = text_at(b, o.start); } catch (const std::exception&) {} } auto n = s->second.find(id); return n == s->second.end() ? std::string() : n->second; };
    // Street pieces of a length there no longer is: two short ones become one that is twice as long, and one left over joins a neighbour: with 30 m it makes two of 20 m, with 20 m one of 30 m.
    auto pave = [&](RunPiece& r) {
        std::vector<Placed> street, rest; for (auto& t : r.things) (piece_of(t.prefab).metres ? street : rest).push_back(t); std::sort(street.begin(), street.end(), [](const Placed& a, const Placed& b) { return a.z < b.z; });
        auto there = [&](const std::string& set, int metres) { const std::string n = set + "_" + std::to_string(metres); return d->ids.count(n) != 0; }; std::vector<Placed> out;
        for (size_t i = 0; i < street.size(); i++) { Placed t = street[i]; const Piece p = piece_of(t.prefab); if (there(p.set, p.metres)) { out.push_back(t); continue; } if (p.metres != 10 || !there(p.set, 20)) return false; const std::string twice = p.set + "_20"; auto metres = [&](size_t k) { return k < street.size() ? piece_of(street[k].prefab).metres : 0; };
            if (metres(i + 1) == 10) { t.prefab = twice; out.push_back(t); i++; } else if (metres(i + 1) == 30) { Placed u = street[i + 1]; t.prefab = u.prefab = twice; u.z = t.z + 20; out.push_back(t); out.push_back(u); i++; } else if (!out.empty() && piece_of(out.back().prefab).metres == 30) { out.back().prefab = twice; t.prefab = twice; t.z = out.back().z + 20; out.push_back(t); }
            else if (std::string longer; !out.empty() && piece_of(out.back().prefab).metres == 20) { for (auto& [n, id] : d->ids) if (piece_of(n).metres == 30 && family(n) == family(t.prefab)) longer = n; if (longer.empty()) return false; out.back().prefab = longer; } else return false; }
        r.things = out; r.things.insert(r.things.end(), rest.begin(), rest.end()); return true; };
    std::map<std::string, RunPiece> old_pieces; bool pieces_read = false;
    auto add_runs = [&](SceneryLook& l, const World& w) {   // how its runs were laid out, and the road
        if (!pieces_read) { pieces_read = true; for (auto& n : d->old_piece_files) try { const Bytes& b = all_of(n); const UnityFile f = read_unity_file(b.data(), b.size()); std::map<int64_t, const UnityObject*> by; for (auto& o : f.objects) by[o.id] = &o; for (auto& o : f.objects) if (o.type == 114 && d->pieces.count(text_at(b, o.start + 28))) if (RunPiece r; read_old_piece(b, f, by, o, script, d->old_ids, r)) old_pieces[r.name] = r; } catch (const std::exception&) {} }
        int all = 0, good = 0; for (auto& [n, r] : old_pieces) if (starts(n, std::string(w.pools) + "_")) {
            const UnityObject& now = *d->by.at(d->pieces.at(n)); const auto has = prefabs_in_piece(d->file.data() + now.start, now.size); bool own = false; for (const char* job : {"runnertrigger", "subway_exit"}) if (auto id = d->ids.find(job); id != d->ids.end()) own |= has.count(id->second) != 0; if (own) continue;   // the robber's van and the like have more in them today
            all++; RunPiece p = r; std::string missing; std::function<void(Placed&)> name = [&](Placed& t) { if (missing.empty() && !piece_of(t.prefab).metres && !d->ids.count(t.prefab)) { missing = t.prefab; for (auto& [n, m] : pairs) if (m.other && m.old == missing && d->ids.count(n)) { t.prefab = n; missing.clear(); break; } } for (auto& x : t.parts) name(x); }; for (auto& t : p.things) name(t); if (missing.empty() && !pave(p)) missing = "a street piece"; if (!missing.empty()) { say("    " + n + ": there is no " + missing); continue; } good++; l.pieces.push_back(std::move(p)); }
        say(std::string("  ") + w.name + ": " + std::to_string(good) + " of " + std::to_string(all) + " pieces of runs"); if (good < all) l.pieces.clear();
        if (!l.pieces.empty()) l.view = d->old_view[l.world];
        if (auto road = d->roads.find(w.pools); road != d->roads.end()) if (auto o = d->old_roads.find(road->second); o != d->old_roads.end()) if (Texture t; read_texture(o->second.data(), o->second.size(), part_of, t)) l.textures.push_back(std::move(t)); };

    std::vector<SceneryLook> out; auto take = [&](Result& r, SceneryLook l) { l.parts = std::move(r.parts); out.push_back(std::move(l)); };
    auto sets = [&](const std::set<std::string>& list, int& all, int& found) { for (auto& n : list) if (piece_of(n).metres) { all++; found += int(pairs.count(n)); } };
    for (int k = 0; k < 2; k++) if (auto t = d->tunes.find(d->city_tune[k]); t != d->tunes.end()) { const std::string now = k ? "musicTomRun.Audio" : "musicTom.Audio"; if (t->second != now) { say("  the city's music is " + t->second); d->old_music[now] = std::vector<std::string>(d->old_music[t->second]); } }
    GameFiles before(all_of); const std::set<std::string>& city = d->pools["Global"];
    // The city as it was for an event: its usual look in that version, and over it what things wore. That is either a prefab of its own or a part that is switched off.
    auto dress_up = [&](const Feast& feast, SceneryLook l) {
        struct Dress { bool instead = false; std::vector<const Part*> parts; }; std::map<std::pair<std::string, std::string>, Dress> all;   // by prefab and the part that wears it
        for (auto& x : d->worn) if (x.feast == feast.key && d->now.count(x.host) && d->old.count(x.what)) { Dress& t = all[{x.host, ""}]; t.instead |= x.instead; for (const Part& p : d->old.at(x.what)) if (p.mesh.id && p.on) t.parts.push_back(&p); }
        const std::string end = std::string("_") + feast.key; for (auto& [n, m] : pairs) if (!m.other && m.times == 1) for (const Part& h : d->old.at(m.old)) if (!h.on && h.path.size() > end.size() && (h.path.compare(h.path.size() - end.size(), end.size(), end) == 0 || starts(last_part(h.path), feast.key))) {
            const std::string in = h.path.substr(0, h.path.rfind('/')); const Part* host = nullptr; for (const Part& p : d->now.at(n)) if (p.on && p.mesh.id && !d->model(p).mesh.empty() && (p.path == in || (!host && starts(p.path, in + "/") && p.path.find('/', in.size() + 1) == std::string::npos))) host = &p; if (!host) continue;
            Dress& t = all[{n, host->path}]; t.instead |= host->path == in; for (const Part& p : d->old.at(m.old)) if (p.mesh.id && (&p == &h || (p.on && starts(p.path, h.path + "/")))) t.parts.push_back(&p); }
        if (all.size() < 5) return; l.name = feast.name; l.id = kCity + small(l.name); std::replace(l.id.begin(), l.id.end(), ' ', '-'); auto extra = std::make_shared<LostWorld>(); extra->name = l.name; extra->like = "Global"; int done = 0;
        for (auto& [where, dress] : all) {
            const auto& [n, path] = where; const auto& parts = d->now.at(n); const auto host = std::find_if(parts.begin(), parts.end(), [&](const Part& p) { return p.path == path; }); if (host == parts.end() || !host->mesh.id || !host->painted) { say("    " + n + path + ": nothing to put it on"); continue; }
            const std::string own = d->model(*host).material; auto mine = std::find_if(l.parts.begin(), l.parts.end(), [&](const SceneryPart& p) { return p.prefab == n && p.path == path; }); std::vector<Shape> layers(1); std::vector<std::string> paints; bool shadow = false, good = true;
            if (!dress.instead) { if (mine != l.parts.end() && !mine->mesh.empty()) { layers = read_layers(mine->mesh); paints = mine->layers; } else layers = read_layers(d->model(*host).mesh); if (layers.size() != paints.size() + 1) { say("    " + n + path + ": its model cannot be added to"); continue; } }
            const Matrix back = host->place.inverse(); for (const Part* p : dress.parts) {
                const Model m = was(*p); Shape one; if (m.mesh.empty() || !read_shape(m.mesh, one, true)) continue; size_t k = 0; if (m.material != own) { shadow |= small(m.material).find("shadow") != std::string::npos; if (!d->materials.count(m.material) && !take_paint(before, before.at(p->material.file, p->material.id), part_of, d->current(), *extra)) { say("    " + n + ": no " + m.material); good = !dress.instead; continue; } k = size_t(std::find(paints.begin(), paints.end(), m.material) - paints.begin()) + 1; if (k > paints.size()) { paints.push_back(m.material); layers.emplace_back(); } }
                add_shape(layers[k], one, back * p->place); }
            if (!good || layers[0].corners.empty()) { say("    " + n + path + ": what it wears cannot be read"); continue; }
            if (dress.instead) { l.parts.erase(std::remove_if(l.parts.begin(), l.parts.end(), [&](const SceneryPart& p) { return p.prefab == n && p.path == path; }), l.parts.end()); if (shadow) for (const Part& p : parts) if (p.on && p.mesh.id && starts(p.path, path + "/") && p.path.find("shadow") != std::string::npos) l.parts.push_back({n, p.path, {}, {}}); mine = l.parts.end(); }
            SceneryPart made{n, path, make_mesh(last_part(n + path), layers), {}, paints}; if (mine != l.parts.end()) *mine = std::move(made); else l.parts.push_back(std::move(made)); done++; }
        for (auto& [n, worn] : d->old) if (carried(n) && starts(n.substr(n.find('-') + 1), feast.key)) {   // what the robbers carry
            const std::string on = n.substr(0, n.find('-')); const auto now = d->now.find(on); if (now == d->now.end()) continue; const auto host = std::find_if(now->second.begin(), now->second.end(), [](const Part& p) { return p.on && (p.bent || p.mesh.id); }); if (host == now->second.end()) continue;
            std::vector<Shape> layers; std::vector<std::string> paints; Bend bend; bool good = true; const Matrix back = host->bent ? Matrix() : host->place.inverse(); auto painted = [&](const GameFiles::At& paint) { if (!paint || paint.o->type != 21) return false; const std::string name = text_at(*paint.in->bytes, paint.o->start); paints.push_back(name); return d->materials.count(name) || take_paint(before, paint, part_of, d->current(), *extra); };
            for (const Part& p : worn) if (!p.on) continue;
                else if (p.mesh.id) { const Model m = was(p); Shape one, there; good = good && bend.bones.empty() && read_shape(m.mesh, one, true) && painted(before.at(p.material.file, p.material.id)); add_shape(there, one, back * p.place); layers.push_back(std::move(there)); }
                else if (p.bent) { const auto file = d->parts_in.by_name.find(n); const auto o = file == d->parts_in.by_name.end() || file->second.empty() ? GameFiles::At() : before.at(*file->second.begin(), p.bent); const auto mine = d->by.find(host->bent); if (!o || mine == d->by.end()) { good = false; break; }
                    const Bytes then(o.p(), o.p() + o.size()), here(d->file.begin() + std::ptrdiff_t(mine->second->start), d->file.begin() + std::ptrdiff_t(mine->second->start + mine->second->size)); const Bent a = bent_in(then), b = bent_in(here); Shape one; Bend more; const auto mesh = a.mesh ? before.follow(o, a.mesh) : GameFiles::At();
                    good = good && a.mesh && b.mesh && a.bones == b.bones && mesh && mesh.o->type == 43 && (layers.empty() || !bend.bones.empty()) && read_bent(mesh.p(), mesh.size(), part_of, one, more) && painted(before.follow(o, a.paint)); for (uint32_t i = 0; good && i < a.bones; i++) good = bone_name(*o.in->bytes, o.in->by, number<int64_t>(then, a.mesh + 20 + 12 * i)) == bone_name(d->file, d->by, number<int64_t>(here, b.mesh + 20 + 12 * i));
                    if (!good) break; if (bend.bones.empty()) { bend.bones = more.bones; bend.switches = more.switches; } bend.share.insert(bend.share.end(), more.share.begin(), more.share.end()); bend.which.insert(bend.which.end(), more.which.begin(), more.which.end()); layers.push_back(std::move(one)); }
            if (good && host->bent && bend.bones.empty()) {   // it stands still on the whole thing, which becomes its only bone
                float low[3] = {9e9f, 9e9f, 9e9f}, high[3] = {-9e9f, -9e9f, -9e9f}; for (auto& x : layers) { for (size_t i = 0; i < x.places.size(); i++) { low[i % 3] = std::min(low[i % 3], x.places[i]); high[i % 3] = std::max(high[i % 3], x.places[i]); } x.picture.resize(x.colours.size() * 2); for (size_t i = 0; i < x.colours.size(); i++) { bend.share.insert(bend.share.end(), {1, 0}); bend.which.insert(bend.which.end(), {0, 0}); } }
                auto add = [&](const auto& x) { const auto* b = reinterpret_cast<const uint8_t*>(&x); bend.bones.insert(bend.bones.end(), b, b + sizeof x); }; const uint32_t one = 1, none = 0; const float still[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; add(one); add(still); add(one); add(none); add(none); add(one); add(low); add(high); add(none); }
            const Bytes mesh = !good || layers.empty() ? Bytes() : bend.bones.empty() ? make_mesh(on, layers) : make_bent(on, layers, bend); if (mesh.empty()) { say("    " + n + ": cannot be read"); continue; } say("    " + on + " is " + n); l.parts.push_back({on, host->path, mesh, {}, paints, true}); }
        if (*feast.music) { bool any_music = false; for (const char* e : {".Audio", "Run.Audio"}) if (auto m = d->old_music.find(feast.music + std::string(e)); m != d->old_music.end()) { d->old_music[std::string("musicTom") + e] = std::vector<std::string>(m->second); any_music = true; } if (any_music) { l.events.clear(); l.music.clear(); l.clips.clear(); add_music(l, "musicTom"); } }
        if (auto road = d->old_roads.find(feast.key); road != d->old_roads.end()) if (Texture t; read_texture(road->second.data(), road->second.size(), part_of, t)) { t.name = kCityRoad; l.textures.assign(1, std::move(t)); }
        say("  " + l.name + ": " + std::to_string(done) + " of " + std::to_string(all.size()) + " things are dressed up, " + std::to_string(extra->paints.size()) + " materials of its own"); if (!extra->paints.empty()) l.lost = extra; if (done * 3 > int(all.size()) * 2) out.push_back(std::move(l)); };
    {   // the first world, with everything around its home that is not a building
        Result r; int all = 0, found = 0; sets(city, all, found); double snow = 0, autumn = 0, green = 0, n = 0; say("  the city:"); for (auto& p : city) if (pairs.count(p) && !starts(p, "missionitem")) { const size_t from = r.parts.size(); look_at(p, any, r); if (piece_of(p).metres) for (size_t i = from; i < r.parts.size(); i++) if (!r.parts[i].mesh.empty()) { snow += mesh_share(r.parts[i].mesh, snowy); autumn += mesh_share(r.parts[i].mesh, autumnal); green += mesh_share(r.parts[i].mesh, leafy); n++; } }
        const int streets = r.changed; for (auto& [n, parts] : d->now) if (starts(n, "tom1_background")) { if (pairs.count(n)) {
                std::vector<Part>& was_parts = d->old[pairs.at(n).old]; was_parts.erase(std::remove_if(was_parts.begin(), was_parts.end(), [](const Part& p) { return starts(last_part(p.path), "lq"); }), was_parts.end()); look_at(n, any, r);   // without the simple ones for slow phones
                }
            else if (!d->old_picture.empty()) { say("    " + n + ": not there"); for (const Part& p : parts) if (p.mesh.id && p.on) r.parts.push_back({n, p.path, {}, {}}); } }   // the horizon and the sky; without clouds if it had none
        {   // The sky was further away in the first ones. What stands in front of it has to stay there, so it comes nearer and gets smaller by as much, seen from about where the camera is.
            auto far = [](const std::vector<Part>& parts, const std::function<Model(const Part&)>& model) { for (const Part& p : parts) if (p.mesh.id && p.on) if (const Model m = model(p); m.paint.sky && !m.mesh.empty()) return p.place.m[8] * m.look.box[0] + p.place.m[9] * m.look.box[1] + p.place.m[10] * m.look.box[2] + p.place.m[11]; return 0.f; };
            const std::string sky = "tom1_background_gradient"; const float now = far(d->now[sky], [&](const Part& p) { return d->model(p); }), then = pairs.count(sky) ? far(d->old[pairs[sky].old], was) : 0;
            if (now > 10 && then > now * 1.02f) { Matrix closer; const float k = now / then; closer.m[0] = closer.m[5] = closer.m[10] = k; closer.m[7] = 4 * (1 - k); say("  its sky is further away: " + std::to_string(k)); for (SceneryPart& t : r.parts) if (starts(t.prefab, "tom1_background") && !t.mesh.empty()) for (const Part& p : d->now[t.prefab]) if (Shape one, all; p.path == t.path && read_shape(t.mesh, one)) { add_shape(all, one, p.place.inverse() * closer * p.place); t.mesh = make_mesh(last_part(t.prefab + p.path), all); break; } } }
        for (auto& [p, m] : pairs) if (starts(p, kHomes[0].yard)) look_at(p, fixed(p) ? std::function<bool(const Part&, const Model&)>(any) : flat, r);
        SceneryLook l; l.category = "City themes"; l.world = "Tom1World"; l.fog = d->old_fog[l.world]; add_music(l, "musicTom"); const std::string tune = l.music.empty() ? "" : small(last_part(l.music[0])); if (n > 0) { snow /= n; autumn /= n; green /= n; }
        say("  the city: " + std::to_string(found) + " of " + std::to_string(all) + " sets, " + std::to_string(streets) + " changed; snow " + std::to_string(snow) + ", autumn " + std::to_string(autumn) + ", green " + std::to_string(green) + ", music " + tune);
        if (found * 2 >= all && streets >= 5) {   // told by its colours and its music
            const char* name = snow > 0.14 ? "Christmas" : tune.find("chin") != std::string::npos || tune.find("lunar") != std::string::npos ? "Chinatown" : tune.find("vegas") != std::string::npos ? "Las Vegas" : tune.find("wildwest") != std::string::npos ? "Wild West" : autumn > 0.1 && tune.find("wackyplanet") != std::string::npos ? "Halloween" : autumn > 0.1 && tune.find("tomtheme") != std::string::npos ? "Fall" : green > 0.1 && tune.find("tomtheme") != std::string::npos ? "Default" : nullptr;
            l.name = name ? name : "City from " + version; l.id = kCity + (name ? small(name) : version); for (char& c : l.id) if (c == ' ') c = '-';
            if (const auto* in = d->city_in.empty() ? nullptr : before.open(d->city_in)) for (auto& o : in->f.objects) if (o.type == 114 && text_at(*in->bytes, o.start + 28) == "Tom1World") {   // its road: through the material in the city's settings, because the picture has had several names
                const GameFiles::At city_at{d->city_in, in, &o}; GameFiles::At road; for (size_t i = 32; i + 12 <= city_at.size() && !road; i += 4) if (const auto paint = before.follow(city_at, i); paint && paint.o->type == 21 && text_at(*paint.in->bytes, paint.o->start).find("loor") != std::string::npos) for (size_t k = 12; k + 12 <= paint.size() && !road; k += 4) if (text_at(*paint.in->bytes, paint.o->start + k - 12) == "_MainTex") if (const auto t = before.follow(paint, k); t && t.o->type == 28) road = t;
                Texture t; if (!road || !read_texture(road.p(), road.size(), part_of, t)) { say("  its road cannot be read"); break; } const auto colour = etc_colour(t); const bool own = !starts(t.name, kCityRoad); say("  its road is " + t.name + (colour.empty() ? "" : ": " + std::to_string(colour[0]) + " " + std::to_string(colour[1]) + " " + std::to_string(colour[2])));
                if (own || (!colour.empty() && sky_difference(colour, kAsphalt) > 6)) { t.name = kCityRoad; l.textures.push_back(std::move(t)); } break; }
            // Obstacles of its own: they are called like the usual ones with something behind that, several with the same, and stand in the city's runs.
            std::map<std::string, std::map<std::string, std::string>> own; for (auto& [o, p] : d->old) if (const size_t u = o.rfind('_'); u != std::string::npos && !sort_of(o).empty() && !d->now.count(o)) { const std::string end = o.substr(u); if (city.count(o.substr(0, u)) && std::none_of(end.begin(), end.end(), digit)) own[end][o] = o.substr(0, u); }
            for (auto& [end, things] : own) if (things.size() >= 5 && !l.lost && !d->city_in.empty()) { LostKind k{"Tom1World", l.name + " (" + end + ")", things}; auto w = std::make_shared<LostWorld>(); if (find_lost_world(k, before, d->city_in, d->parts_in, part_of, d->current(), report, *w)) l.lost = w; }
            take(r, l); const SceneryLook plain = out.back(); for (auto& x : kFeasts) dress_up(x, plain); }
    }
    for (auto& w : kWorlds) {
        std::set<std::string> list = d->pools[std::string(w.pools) + "World"]; for (auto& p : city) list.erase(p); const std::string own = small(w.pools) + "_background"; for (auto& [n, p] : d->now) if (starts(n, own)) list.insert(n);
        Result r; int all = 0, found = 0; sets(list, all, found); say(std::string("  ") + w.name + ": " + std::to_string(found) + " of " + std::to_string(all) + " sets"); if (!all || found < all) continue; Result streets; for (auto& p : list) if (pairs.count(p)) { look_at(p, any, piece_of(p).metres ? streets : r); }
        say(std::string("  ") + w.name + ": " + std::to_string(streets.changed) + " sets changed, " + std::to_string(r.changed) + " others"); if (!streets.painted) continue; r.parts.insert(r.parts.end(), streets.parts.begin(), streets.parts.end()); SceneryLook l; l.id = w.id; l.category = "Worlds"; l.name = w.name; l.world = std::string(w.pools) + "World"; l.fog = d->old_fog[l.world]; add_music(l, w.music); add_runs(l, w); take(r, l);
    }
    for (auto& h : kHomes) {
        Result r; bool ground = false; say(std::string("  ") + h.name + ":"); for (auto& [p, m] : pairs) if (starts(p, h.yard)) { ground |= p.find("_static") != std::string::npos; look_at(p, &h == kHomes ? std::function<bool(const Part&, const Model&)>([&, all = !fixed(p)](const Part& a, const Model& b) { return all && !flat(a, b); }) : any, r); }
        say(std::string("  ") + h.name + ": " + std::to_string(r.same) + " same, " + std::to_string(r.changed) + " changed, " + std::to_string(r.gone) + " gone"); if (ground && r.painted >= 3 && r.same + r.changed > 2 * r.gone) { SceneryLook l; l.id = h.id; l.category = "Homes"; l.name = h.name; take(r, l); }
    }
    for (auto& [world, in] : d->lost_in) {   // side worlds that are gone
        const auto own = kStillThere.find(world); const LostKind k{world, lost_name(world), {}, 0, own == kStillThere.end() ? "" : own->second}; auto w = std::make_shared<LostWorld>(); if (!find_lost_world(k, before, in, d->parts_in, part_of, d->current(), report, *w)) continue;
        SceneryLook l; l.id = kSideWorld + (k.own.empty() ? w->key : k.own); l.category = "Side worlds"; l.name = k.name; for (auto& [event, paths] : w->events) l.music.insert(l.music.end(), paths.begin(), paths.end()); add_clips(l); l.music.clear(); with_recordings(*w, l); l.lost = w; out.push_back(std::move(l)); }
    for (auto& lack : kLacks) if (const auto in = d->parts_in.by_name.find(lack.prefab); in != d->parts_in.by_name.end() && !in->second.empty() && !d->now.count(lack.prefab)) {
        const LostKind k{lack.pools, lack.name, {{lack.prefab, ""}}, lack.number}; auto w = std::make_shared<LostWorld>(); if (!find_lost_world(k, before, *in->second.begin(), d->parts_in, part_of, d->current(), report, *w)) continue;
        SceneryLook l; l.id = kTunnel + std::string(lack.world); l.category = "Side worlds"; l.name = lack.name; l.lost = w; out.push_back(std::move(l)); }
    {   // The sounds of Venice, of which 6.8.0 has only the names. The current game has events for jumping and ducking, but not what they play, and uses them on snow as well: so they get other names here.
        SceneryLook l; l.id = kSounds + "surfboard"; l.category = "Sounds"; l.name = "Surfboard and boats"; auto w = std::make_shared<LostWorld>(); w->name = l.name;
        for (auto& [n, at] : d->surf) if (const auto e = before.at(at.first, at.second)) { const auto plays = music_paths(e.p(), e.size()); if (std::all_of(plays.begin(), plays.end(), [&](const std::string& p) { return have.count(small(p)) != 0; })) continue; const bool taken = std::any_of(d->f.objects.begin(), d->f.objects.end(), [&](const UnityObject& o) { return o.type == 114 && text_at(d->file, o.start + 28) == n; }); if (NewSound s; take_sound(before, e, taken ? "surfboard-" + n.substr(5) : n, taken ? "Audio/Unleashed/" : "", d->current(), s)) w->sounds.push_back(std::move(s)); }
        with_recordings(*w, l); if (!w->sounds.empty()) { l.lost = w; out.push_back(std::move(l)); } }
    {   // The things that missions ask for: every version has twelve, each a model, its outline and an icon in two pictures, and all of them were always built in the same way. Theirs take the place of today's, one for one.
        SceneryLook l; l.category = "Quest collectibles"; const std::string stand = "/meshcontainer", model = stand + "/mesh"; std::string all; int bad = 0;
        auto items = [&](const std::map<std::string, std::vector<Part>>& from) { std::vector<std::string> v; for (auto& [n, p] : from) if (starts(n, kItem) && n.find("spawn") == std::string::npos) v.push_back(n); std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.size() != b.size() ? a.size() < b.size() : a < b; }); return v; };
        auto part = [](const std::vector<Part>& parts, const std::string& path) { for (const Part& p : parts) if (p.path == path) return &p; return static_cast<const Part*>(nullptr); };
        auto icons = [](GameFiles& files, const GameFiles::At& thing) { std::vector<GameFiles::At> v; for (uint32_t i = 0; thing && i < number<uint32_t>(*thing.in->bytes, thing.o->start); i++) if (const auto c = files.follow(thing, 4 + 12 * i); c && c.o->type == 114) for (size_t k = 28; k + 12 <= c.size(); k += 4) if (number<int64_t>(*c.in->bytes, c.o->start + k + 4) > 0 && number<int32_t>(*c.in->bytes, c.o->start + k) >= 0) if (const auto t = files.follow(c, k); t && t.o->type == 28) { v.push_back(t); k += 8; } return v; };
        const auto now = items(d->now), then = items(d->old); for (size_t i = 0; i < now.size() && now.size() == then.size(); i++) {
            const auto &here = d->now[now[i]], &there = d->old[then[i]]; const Part *a = part(here, stand), *b = part(here, model), *line = part(here, model + "/outline"), *c = part(there, stand), *e = part(there, model); const auto in = d->parts_in.by_name.find(then[i]);
            if (!a || !b || !line || !c || !e || !b->mesh.id || !e->mesh.id || in == d->parts_in.by_name.end()) { say("    " + then[i] + ": built differently"); bad++; continue; }
            Shape solid, edge, one; std::string paint; for (const Part& p : there) if (p.mesh.id && p.on && starts(p.path, model)) if (const Model m = was(p); read_shape(m.mesh, one) && d->materials.count(m.material)) { const bool rim = p.path.find("outline") != std::string::npos; add_shape(rim ? edge : solid, one, e->place.inverse() * p.place); if (!rim) paint = m.material; }
            const auto old_icons = icons(before, before.at(*in->second.begin(), there[0].object)), new_icons = icons(d->now_files, d->now_files.at("resources.assets", here[0].object)); Texture t[2]; bool good = !solid.corners.empty() && old_icons.size() == 2 && new_icons.size() == 2;
            for (size_t k = 0; good && k < 2; k++) if ((good = read_texture(old_icons[k].p(), old_icons[k].size(), part_of, t[k]))) { all += small(t[k].name) + " "; t[k].name = texture_name(new_icons[k].p(), new_icons[k].size()); }
            if (!good) { say("    " + then[i] + ": cannot be read, " + std::to_string(solid.corners.size()) + " points, " + std::to_string(old_icons.size()) + " and " + std::to_string(new_icons.size()) + " icons"); bad++; continue; }
            l.parts.push_back({now[i], stand, {}, {}, {}, false, standing(c->place)}); l.parts.push_back({now[i], model, make_mesh(then[i], solid), {}, {paint}, true, standing(c->place.inverse() * e->place)}); l.parts.push_back({now[i], line->path, edge.corners.empty() ? Bytes() : make_mesh(then[i] + "_outline", edge), {}, edge.corners.empty() ? std::vector<std::string>() : std::vector<std::string>{paint}, !edge.corners.empty()});
            for (auto& x : t) l.textures.push_back(std::move(x)); }
        std::string name; for (auto& s : quest_sets()) if (all.find(s.pictures[0]) != std::string::npos && all.find(s.pictures[1]) != std::string::npos) { name = s.name; break; }
        say("  things for missions: " + std::to_string(then.size()) + ", " + std::to_string(l.parts.size() / 3) + " can be used, " + (name.empty() ? "not known: " + all : name)); l.name = name.empty() ? "Items from " + version : name; l.id = kQuest + (name.empty() ? version : small(name)); for (char& c : l.id) if (c == ' ') c = '-';
        if (!bad && !l.parts.empty() && l.id != kWinterQuest) out.push_back(std::move(l)); }
    return out;
}

const std::vector<QuestSet>& quest_sets() {
    static const std::vector<QuestSet> v = {{"Christmas", {"xmas_bell", "gingerbread"}}, {"Chinatown", {"gong", "dragon"}}, {"Cyber City", {"mission_robot", "mission_tablet"}}, {"Halloween", {"fetchitem17bat", "fetchitem19ghost"}}, {"Las Vegas", {"arcade", "synth"}}, {"Lost City and Venice", {"headdress", "pizza"}},
        {"Skating and Underwater", {"skaterspray", "anchor"}}, {"Skating and Wild West", {"skaterspray", "toyhorse"}}, {"Space", {"mission_moon", "mission_telescope"}}, {"Summer", {"crabshell", "floatie"}}, {"Water Park", {"flamingo", "chair"}}, {"Wild West", {"mission_sheriffstar", "painting"}}}; return v; }

// A sky with colours the current game does not have: a copy of the material that is there, with a small picture of its own.
static int64_t add_sky_to(const Bytes& file, const UnityFile& f, const std::map<int64_t, const UnityObject*>& by, int64_t like, const Sky& sky, Changes& c) {
    const auto paint = by.find(like); if (paint == by.end() || sky.colours.size() != 48) return 0; const UnityObject* map = nullptr; for (auto& o : f.objects) if (o.type == 28 && texture_name(file.data() + o.start, o.size) == kSkies) map = &o; if (!map) return 0;
    Texture t; t.name = "Sky_" + std::to_string(c.fresh.size()); t.width = 256; t.height = 4; t.format = 3; t.mips = 1; for (int y = 0; y < t.height; y++) for (int x = 0; x < t.width; x++) { const float at = float(x) * 15 / float(t.width - 1); const int i = std::min(int(at), 14); for (int k = 0; k < 3; k++) { const float a = float(sky.colours[size_t(i * 3 + k)]), b = float(sky.colours[size_t(i * 3 + 3 + k)]); t.data.push_back(uint8_t(a + (b - a) * (at - float(i)) + 0.5f)); } }
    int64_t next = 0; for (auto& o : f.objects) next = std::max(next, o.id); for (auto& x : c.fresh) next = std::max(next, x.id);
    auto named = [&](const UnityObject& o) { const uint32_t was = number<uint32_t>(file, o.start), n = uint32_t(t.name.size()); Bytes b(4); std::memcpy(b.data(), &n, 4); b.insert(b.end(), t.name.begin(), t.name.end()); while (b.size() % 4) b.push_back(0); b.insert(b.end(), file.begin() + std::ptrdiff_t(o.start + 4 + (was + 3) / 4 * 4), file.begin() + std::ptrdiff_t(o.start + o.size)); return b; };
    Bytes b = named(*paint->second); auto after = [&](const std::string& name) { for (size_t i = 0; i + 4 + name.size() + 28 <= b.size(); i += 4) if (number<uint32_t>(b, i) == name.size() && std::equal(name.begin(), name.end(), b.begin() + std::ptrdiff_t(i + 4))) return i + 4 + (name.size() + 3) / 4 * 4; return size_t(0); }; const size_t value = after("_GradientValue"), picture = after("_MainTex"); if (!value || !picture) return 0;
    c.fresh.push_back({next + 1, map->id, named(*map), t}); const int32_t here = 0; const int64_t id = next + 1; const float middle = 0.5f; std::memcpy(b.data() + value, &middle, 4); std::memcpy(b.data() + picture, &here, 4); std::memcpy(b.data() + picture + 4, &id, 8); std::memcpy(b.data() + picture + 12, &sky.wide, 4); std::memcpy(b.data() + picture + 20, &sky.from, 4);
    c.fresh.push_back({next + 2, like, std::move(b), {}}); return next + 2;
}
// Scenery that was made for the width of a phone goes on to both sides. Only for Widescreen Patches; without them everything stays as it was made.
void Scenery::widen_look(SceneryLook& l, Changes& c) const {
    if (l.lost) { l.lost = std::make_shared<LostWorld>(*l.lost); widen_lost_world(*l.lost); }
    if (!starts(l.id, kCity) || l.id == kWinterCity) return;
    const std::vector<Part> none; auto now = [&](const std::string& n) -> const std::vector<Part>& { const auto i = d->now.find(n); return i == d->now.end() ? none : i->second; };
    auto widen = [&](const std::string& n, SceneryLook& to) { for (size_t i = 0; i < to.parts.size(); i++) if (to.parts[i].prefab == n) for (const Part& p : now(n)) if (p.path == to.parts[i].path && p.mesh.id && !to.parts[i].mesh.empty()) {   // made for the width of a phone: the same again on both sides
        const MeshLook then = mesh_look(to.parts[i].mesh); const float wide = 2 * then.box[3];
        Shape one, all; if (!read_shape(to.parts[i].mesh, one)) continue;
        for (int k : {0, -1, 1}) { Matrix w; if (k) { w.m[0] = -1; w.m[3] = 2 * then.box[0] + float(k) * wide * 0.999f; } add_shape(all, one, w); } to.parts[i].mesh = make_mesh(last_part(n + p.path), all); } };   // mirrored, so that it fits together
    // Behind a home one looks along another axis, and rows of hills or houses stand behind each other. Long rows go on where they end, mirrored, as far as the sky does.
    auto go_on = [&](const std::string& n, SceneryLook& to) { float from = 0, until = 0; for (const Part& p : now(n)) if (p.path.find("gradient") != std::string::npos) { const MeshLook sky = d->model(p).look; from = sky.box[2] - sky.box[5]; until = sky.box[2] + sky.box[5];   // the box: its middle and how far it goes from there
            } if (from >= until) return;
        for (SceneryPart& t : to.parts) if (t.prefab == n && t.path.find("skyline") != std::string::npos && !t.mesh.empty()) { Shape one; if (!read_shape(t.mesh, one)) continue; std::map<int, Shape> rows; for (size_t c = 0; c + 2 < one.corners.size(); c += 3) { float x = 0; for (size_t k = 0; k < 3; k++) x += one.places[one.corners[c + k] * 3] / 3; Shape& row = rows[int(std::lround(x * 20))]; for (size_t k = 0; k < 3; k++) { const uint32_t v = one.corners[c + k]; row.corners.push_back(uint32_t(row.colours.size())); row.colours.push_back(one.colours[v]); row.places.insert(row.places.end(), &one.places[v * 3], &one.places[v * 3] + 3); } }
            bool any_row = false; for (auto& [x, row] : rows) { float a = 1e9f, b = -1e9f; for (size_t v = 0; v < row.places.size(); v += 3) { a = std::min(a, row.places[v + 2]); b = std::max(b, row.places[v + 2]); } if (b - a < 10) continue;
                for (const float end : {a, b}) { if (end == a ? end <= from : end >= until) continue; if (report) report("    " + n + ": a row goes on from " + std::to_string(end) + " (" + std::to_string(from) + " to " + std::to_string(until) + ")"); Shape more; Matrix w; w.m[10] = -1; w.m[11] = 2 * end; add_shape(more, row, w); for (size_t v = 0; v < more.places.size(); v += 3) more.places[v + 2] = std::clamp(more.places[v + 2], from, until); add_shape(one, more, Matrix()); any_row = true; } }
            if (any_row) t.mesh = make_mesh(last_part(n + t.path), one); } };
    for (const char* n : {"tom1_background_city", "tom1_background_clouds"}) widen(n, l);
    std::set<std::string> homes; for (auto& p : l.parts) if (starts(p.prefab, kHomes[0].yard) && p.prefab.find("_background") != std::string::npos) homes.insert(p.prefab);
    for (auto& n : homes) go_on(n, l);
    for (const Part& p : now("tom1_background_gradient")) if (p.mesh.id) for (auto& [id, o] : d->by) if (o->type == 4 && o->size > 52 && number<int64_t>(d->file, o->start + 4) == p.object) { const float wide = number<float>(d->file, o->start + 40) * 1.8f; Bytes b(4); std::memcpy(b.data(), &wide, 4); c.spots[o->start + 40] = b; }   // the ends of the sky show in a wide window
}
bool Scenery::apply(const SceneryLook& look, Changes& c, bool wide) const {
    SceneryLook wider; if (wide) { wider = look; widen_look(wider, c); } const SceneryLook& l = wide ? wider : look;
    auto add_sky = [&](int64_t like, const Sky& sky, Changes& to) { if (report) report("  a sky of its own"); return add_sky_to(d->file, d->f, d->by, like, sky, to); };
    if (l.lost && !add_lost_world(*l.lost, d->current(), c, report)) return false; if (l.lost && l.parts.empty()) { c.clips.insert(l.clips.begin(), l.clips.end()); return true; }
    std::map<std::string, int64_t> own_paints; if (l.lost) for (auto& x : c.fresh) if (auto o = d->by.find(x.like); o != d->by.end() && o->second->type == 21) own_paints[text_at(x.object, 0)] = x.id;
    for (const SceneryPart& s : l.parts) if (auto n = d->now.find(s.prefab); n != d->now.end()) for (const Part& p : n->second) if (p.path == s.path) {
        if (!s.sky.colours.empty()) {   // another material of the game that has these colours and is the same otherwise
            const auto now = d->skies.find(p.material.id); if (now == d->skies.end() || !p.painted) continue; int64_t best = 0; float far = 99; for (auto& [id, x] : d->skies) if (x.first.rest == now->second.first.rest && sky_difference(x.second.colours, s.sky.colours) <= 6) if (const float f = std::abs(x.second.wide - s.sky.wide) + std::abs(x.second.from - s.sky.from); f < far) { far = f; best = id; }
            if (!best) best = add_sky(p.material.id, s.sky, c); if (best) { Bytes b(8); std::memcpy(b.data(), &best, 8); c.spots[p.painted] = b; } continue; }
        if (s.place.size() == 10) { for (auto& [id, o] : d->by) if (o->type == 4 && number<int64_t>(d->file, o->start + 4) == p.object) { Bytes b(40); std::memcpy(b.data(), s.place.data(), 40); c.spots[o->start + 12] = b; break; } if (s.mesh.empty()) continue; }
        if (s.own) {   // the same for models with bones
            int64_t next = 0; for (auto& o : d->f.objects) next = std::max(next, o.id); for (auto& x : c.fresh) next = std::max(next, x.id); next++; int64_t like = 0; Bytes list; for (auto& paint : s.layers) { Bytes one(12); int64_t which = 0; if (auto m = own_paints.find(paint); m != own_paints.end()) which = m->second; else if (auto m = d->materials.find(paint); m != d->materials.end()) which = m->second; std::memcpy(one.data() + 4, &which, 8); list.insert(list.end(), one.begin(), one.end()); }
            const uint32_t many = uint32_t(s.layers.size()); auto redraw = [&](Bytes& b, size_t at) { const uint32_t had = number<uint32_t>(b, at); std::memcpy(b.data() + at, &many, 4); b.erase(b.begin() + std::ptrdiff_t(at + 4), b.begin() + std::ptrdiff_t(at + 4 + 12 * had)); b.insert(b.begin() + std::ptrdiff_t(at + 4), list.begin(), list.end()); };
            for (auto& o : d->f.objects) if ((o.type == 23 || o.type == 33 || o.type == 137) && number<int64_t>(d->file, o.start + 4) == p.object) { Bytes b(d->file.begin() + std::ptrdiff_t(o.start), d->file.begin() + std::ptrdiff_t(o.start + o.size));
                if (o.type == 33) { like = number<int64_t>(b, 16); std::memcpy(b.data() + 16, &next, 8); } else if (o.type == 23) { if (!p.painted) continue; redraw(b, size_t(p.painted - 8 - o.start)); }
                else { const Bent x = bent_in(b); if (!x.mesh) continue; like = number<int64_t>(b, x.mesh + 4); std::memcpy(b.data() + x.mesh + 4, &next, 8); const size_t box = b.size() - 28; for (size_t i = 12; i < 24; i += 4) { const float wider = number<float>(b, box + i) * 1.3f; std::memcpy(b.data() + box + i, &wider, 4); }
                    Shape shape; Bend bend; if (!read_bent(s.mesh.data(), s.mesh.size(), {}, shape, bend)) continue; if (number<uint32_t>(bend.bones, 0) != x.bones) {   // other bones than the one that is there now: its only one is the whole thing
                        int64_t whole = 0; for (auto& t : d->f.objects) if (t.type == 4 && number<int64_t>(d->file, t.start + 4) == n->second[0].object) whole = t.id; std::memcpy(b.data() + box, bend.bones.data() + 84, 24); float at[6]; std::memcpy(at, b.data() + box, 24); for (int k = 0; k < 3; k++) { const float low = at[k], high = at[k + 3]; at[k] = (low + high) / 2; at[k + 3] = (high - low) / 2; } std::memcpy(b.data() + box, at, 24);
                        const uint32_t one = 1; std::memcpy(b.data() + box - 8, &whole, 8); std::memcpy(b.data() + x.mesh + 12, &one, 4); std::memcpy(b.data() + x.mesh + 20, &whole, 8); b.erase(b.begin() + std::ptrdiff_t(x.mesh + 28), b.begin() + std::ptrdiff_t(x.mesh + 16 + 12 * x.bones)); } redraw(b, x.paint - 4); }
                c.objects[o.id] = std::move(b); }
            if (like) c.fresh.push_back({next, like, s.mesh, {}}); continue; }
        if (s.mesh.empty()) c.off.insert(p.active); else if (auto o = d->by.find(p.mesh.id); o != d->by.end() && o->second->type == 43) {
            c.objects[p.mesh.id] = s.mesh; if (s.layers.empty() || !p.painted) continue;   // the one that draws it needs a material for each layer: their number stands before the first
            for (auto& [id, r] : d->by) if (r->type == 23 && r->start < p.painted && p.painted < r->start + r->size && number<uint32_t>(d->file, p.painted - 8) == 1) {
                const auto at = [&](uint64_t x) { return d->file.begin() + std::ptrdiff_t(x); }; Bytes b(at(r->start), at(p.painted + 8)); const uint32_t n = 1 + uint32_t(s.layers.size()); std::memcpy(b.data() + (p.painted - 8 - r->start), &n, 4);
                for (auto& paint : s.layers) { Bytes one(12); int64_t which = 0; if (auto m = d->materials.find(paint); m != d->materials.end()) which = m->second; else if (auto m = own_paints.find(paint); m != own_paints.end()) which = m->second; std::memcpy(one.data() + 4, &which, 8); b.insert(b.end(), one.begin(), one.end()); } b.insert(b.end(), at(p.painted + 8), at(r->start + r->size)); c.objects[id] = std::move(b); break; } } }
    for (const RunPiece& r : l.pieces) if (auto n = d->pieces.find(r.name); n != d->pieces.end()) { const UnityObject& o = *d->by.at(n->second); if (Bytes b = lay_out(Bytes(d->file.begin() + std::ptrdiff_t(o.start), d->file.begin() + std::ptrdiff_t(o.start + o.size)), r, d->ids, [&](const std::string& prefab) { auto p = d->now.find(prefab); if (p == d->now.end()) return 0.f; const auto room = Data::room(p->second, [&](const Part& x) { return d->model(x); }); return std::max(0.f, room[5]); }); !b.empty()) c.objects[n->second] = std::move(b); }
    c.textures.insert(c.textures.end(), l.textures.begin(), l.textures.end());
    if (l.view > 0) for (auto& [id, o] : d->by) if (o->type == 114 && text_at(d->file, o->start + 28) == l.world) for (uint64_t i = o->start + 32; i + 12 <= o->start + o->size; i += 4) {   // here it stands two numbers before the controller
        const auto x = number<int32_t>(d->file, i) ? d->by.end() : d->by.find(number<int64_t>(d->file, i + 4)); if (x == d->by.end() || x->second->type != 114) continue; const std::string n = text_at(d->file, x->second->start + 28); if (n.size() < 15 || n.compare(n.size() - 15, 15, "WorldController") != 0) continue;
        if (const float now = number<float>(d->file, i - 8); now >= 50 && now <= 300) { Bytes b(4); std::memcpy(b.data(), &l.view, 4); c.spots[i - 8] = b; } break; }
    std::set<std::string> foggy = {l.world}; if (auto also = kAlso.find(l.world); also != kAlso.end()) foggy.insert(also->second.begin(), also->second.end());
    if (l.fog.size() == 7) for (auto& [id, o] : d->by) if (o->type == 114 && foggy.count(text_at(d->file, o->start + 28))) if (const size_t at = fog_in(d->file.data() + o->start, o->size); at != kNoFog) { Bytes b(28); std::memcpy(b.data(), l.fog.data(), 28); c.spots[o->start + at] = b; }
    for (auto& [id, o] : d->by) if (o->type == 114 && o->size > 60) if (const std::string n = text_at(d->file, o->start + 28); std::find(l.events.begin(), l.events.end(), n) != l.events.end()) if (Bytes b = with_music(d->file.data() + o->start, o->size, l.music); !b.empty()) c.objects[id] = std::move(b);
    if (starts(l.id, kCity) && l.id != kWinterCity) c.links.push_back({"Tom1World", "Tom1SpecialWinterWorldController", "DefaultWorldController"});   // no snow falling in runs
    c.clips.insert(l.clips.begin(), l.clips.end()); return true;
}
}  // namespace gru_launcher
