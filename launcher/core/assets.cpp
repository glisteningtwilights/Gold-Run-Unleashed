#include "assets.h"
#include "events.h"
#include "installer.h"
#include "scenery.h"
#include "unity_data.h"
#include <miniz.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>

namespace gru_launcher {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {
constexpr int kBuild = 36;   // raise when build_assets makes something different from the same choices
constexpr int kFormat = 35;   // raise when an import finds or keeps more than before
const std::vector<AssetKind>& characters() {   // only these six have changed between versions so far
    static const std::vector<AssetKind> v = [] {
        std::vector<AssetKind> out;
        for (const char* n : {"Tom", "Angela", "Ginger", "Ben", "Hank", "Becca"}) { const std::string s = n; std::string id = s; id[0] = char(id[0] + 32);
            out.push_back({"character-" + id, "Characters", "Talking " + s, {s + "_Default_Body_TEX_RGB"}, s == "Tom" ? std::vector<std::string>{"Tom_UI_TEX"} : std::vector<std::string>{s + "_TEX_RGB", s + "_TEX_A"}}); }   // extra: their portraits
        return out; }();
    return v;
}
std::string text_of(const fs::path& p) { const auto u = p.u8string(); return std::string(u.begin(), u.end()); }
fs::path path_of(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
const std::string kPictures = "Icon and loading screen";
std::string city_id(std::string name) { for (char& c : name) c = c == ' ' ? '-' : c >= 'A' && c <= 'Z' ? char(c + 32) : c; return kCity + name; }
const std::string kData = "assets/bin/Data/";
fs::path root(const Layout& l) { return l.root / "assets"; }
fs::path choices_file(const Layout& l) { return l.settings() / "assets.json"; }

struct Zip {
    mz_zip_archive z{}; bool open = false;
    ~Zip() { if (open) mz_zip_reader_end(&z); }
    bool init(const fs::path& p) { open = mz_zip_reader_init_file(&z, p.string().c_str(), 0); return open; }
    bool init(const Bytes& b) { open = !b.empty() && mz_zip_reader_init_mem(&z, b.data(), b.size(), 0); return open; }   // b has to stay
    int find(const std::string& n) { return mz_zip_reader_locate_file(&z, n.c_str(), nullptr, 0); }
    std::string name(mz_uint i) { mz_zip_archive_file_stat s; return mz_zip_reader_file_stat(&z, i, &s) && !s.m_is_directory ? s.m_filename : ""; }
    Bytes read(int i) { size_t n = 0; Bytes b; if (i < 0) return b; if (void* p = mz_zip_reader_extract_to_heap(&z, mz_uint(i), &n, 0)) { b.assign(static_cast<uint8_t*>(p), static_cast<uint8_t*>(p) + n); mz_free(p); } return b; }
};

// The game icon and the loading screen, in the largest size there is. Their names have changed over the years.
using Pictures = std::map<std::string, std::pair<std::string, Bytes>>;   // id -> ending, file
void read_pictures(Zip& z, Pictures& out) {
    struct Kind { const std::string& id; std::vector<std::string> names; }; static const std::vector<Kind> kinds = {{kIcon, {"mipmap|app_icon.png", "drawable|app_icon.png", "drawable|icon.png"}}, {kLoading, {"drawable|loading_screen_background.webp", "drawable|loading_screen_background.jpg", "drawable|loading_screen_background.png", "drawable|splash.jpg"}}};
    for (auto& k : kinds) for (auto& n : k.names) for (const char* size : {"xxxhdpi", "xxhdpi", "xhdpi", "hdpi", "mdpi"}) { if (out.count(k.id)) continue;
        const size_t cut = n.find('|'); Bytes b = z.read(z.find("res/" + n.substr(0, cut) + "-" + size + "-v4/" + n.substr(cut + 1))); if (b.size() > 500) out[k.id] = {n.substr(n.rfind('.')), std::move(b)}; }
}

// Keeps what can be used out of everything the APK has.
struct Collector {
    Scenery& scenery; Pictures pictures; std::string version; std::vector<SceneryLook> looks; std::map<std::string, Texture> found; std::set<std::string> wanted;
    explicit Collector(Scenery& s) : scenery(s) { for (auto& a : characters()) { wanted.insert(a.needed.begin(), a.needed.end()); wanted.insert(a.extra.begin(), a.extra.end()); } }
    void look(const std::string& name, const Bytes& file, const std::function<Bytes(const std::string&, uint64_t, uint64_t)>& other) {
        UnityFile f; try { f = read_unity_file(file.data(), file.size()); } catch (const std::exception&) { return; }   // sounds and the like
        scenery.read(name, file, f);
        for (auto& o : f.objects) if (o.type == 28) {
            const uint8_t* p = file.data() + o.start; const std::string n = texture_name(p, o.size); if (!wanted.count(n) || found.count(n)) continue;
            Texture t; if (read_texture(p, o.size, other, t)) found[n] = std::move(t); }
    }
    void finish(const std::function<Bytes(const std::string&)>& whole) { looks = scenery.compare(version, whole); }
};

bool write_file(const fs::path& p, const void* data, size_t n) { std::ofstream o(p, std::ios::binary | std::ios::trunc); o.write(static_cast<const char*>(data), std::streamsize(n)); o.close(); return bool(o); }
std::string last_part(const std::string& s) { const size_t p = s.find_last_of('/'); return p == std::string::npos ? s : s.substr(p + 1); }
bool safe_name(const std::string& s) { return !s.empty() && s.size() < 80 && s[0] != '.' && s.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._-") == std::string::npos; }

json put_placed(const Placed& t) { json parts = json::array(); for (auto& p : t.parts) parts.push_back(put_placed(p)); return {t.kind, t.prefab, t.group, t.x, t.y, t.z, t.number, t.last, parts}; }
Placed get_placed(const json& j) { Placed t; t.kind = j.at(0); t.prefab = j.at(1); t.group = j.at(2); t.x = j.at(3); t.y = j.at(4); t.z = j.at(5); t.number = j.at(6); t.last = j.at(7); for (auto& p : j.at(8)) t.parts.push_back(get_placed(p)); return t; }
// A look in one file: a description, then everything it consists of, one after another.
bool save_look(const fs::path& p, const SceneryLook& l) {
    json parts = json::array(), clips = json::array(); Bytes all; auto add = [&](const Bytes& b) { all.insert(all.end(), b.begin(), b.end()); return b.size(); };
    for (auto& s : l.parts) parts.push_back({{"prefab", s.prefab}, {"path", s.path}, {"size", add(s.mesh)}, {"sky", s.sky.colours}, {"wide", s.sky.wide}, {"from", s.sky.from}, {"layers", s.layers}, {"own", s.own}, {"place", s.place}}); for (auto& [n, c] : l.clips) { const size_t a = add(c.object), b = add(c.sound); clips.push_back({{"path", n}, {"object", a}, {"sound", b}}); }
    json textures = json::array(), pieces = json::array(); for (auto& t : l.textures) textures.push_back({{"name", t.name}, {"width", t.width}, {"height", t.height}, {"format", t.format}, {"mips", t.mips}, {"size", add(t.data)}}); for (auto& r : l.pieces) { json things = json::array(); for (auto& t : r.things) things.push_back(put_placed(t)); pieces.push_back({{"name", r.name}, {"lanes", r.lanes}, {"things", things}}); }
    const size_t lost = l.lost ? add(pack(*l.lost)) : 0;
    const std::string head = json{{"lost", lost}, {"textures", textures}, {"pieces", pieces}, {"parts", parts}, {"clips", clips}, {"events", l.events}, {"music", l.music}, {"world", l.world}, {"fog", l.fog}, {"view", l.view}}.dump(); Bytes o; for (int i = 0; i < 4; i++) o.push_back(uint8_t(head.size() >> (8 * i))); o.insert(o.end(), head.begin(), head.end()); o.insert(o.end(), all.begin(), all.end()); return write_file(p, o.data(), o.size());
}
bool load_look(const fs::path& p, SceneryLook& l) {
    std::ifstream f(p, std::ios::binary); const Bytes b((std::istreambuf_iterator<char>(f)), {}); if (b.size() < 4) return false; const size_t n = size_t(b[0]) | size_t(b[1]) << 8 | size_t(b[2]) << 16 | size_t(b[3]) << 24; if (n > b.size() - 4) return false;
    try {
        const json j = json::parse(b.begin() + 4, b.begin() + 4 + std::ptrdiff_t(n)); size_t at = 4 + n; auto take = [&](size_t k) { if (k > b.size() - at) throw std::runtime_error("cut short"); Bytes o(b.begin() + std::ptrdiff_t(at), b.begin() + std::ptrdiff_t(at + k)); at += k; return o; };
        for (auto& s : j.at("parts")) l.parts.push_back({s.at("prefab"), s.at("path"), take(s.at("size")), {s.at("sky").get<std::vector<int>>(), s.at("wide"), s.at("from")}, s.at("layers").get<std::vector<std::string>>(), s.at("own"), s.at("place").get<std::vector<float>>()}); for (auto& c : j.at("clips")) { Clip x; x.object = take(c.at("object")); x.sound = take(c.at("sound")); l.clips[c.at("path")] = std::move(x); }
        for (auto& t : j.at("textures")) { Texture x{t.at("name"), t.at("width"), t.at("height"), t.at("format"), t.at("mips"), {}}; x.data = take(t.at("size")); l.textures.push_back(std::move(x)); } for (auto& r : j.at("pieces")) { RunPiece x; x.name = r.at("name"); x.lanes = r.at("lanes").get<std::vector<float>>(); for (auto& t : r.at("things")) x.things.push_back(get_placed(t)); l.pieces.push_back(std::move(x)); }
        l.events = j.at("events").get<std::vector<std::string>>(); l.music = j.at("music").get<std::vector<std::string>>(); l.world = j.at("world"); l.fog = j.at("fog").get<std::vector<float>>(); l.view = j.at("view"); if (const size_t lost = j.at("lost")) { l.lost = std::make_shared<LostWorld>(); if (!unpack(take(lost), *l.lost)) return false; } return true;
    } catch (const std::exception&) { return false; }
}

bool read_apk(const fs::path& apk, const fs::path& scratch, const std::function<void(const std::string&, double)>& progress, Collector& c, ApkInfo& info, std::string& error) {
    Zip z; if (!z.init(apk)) { error = "that file is not an APK"; return false; }
    int base = z.find("base.apk"); if (base < 0) base = z.find(std::string(supported_build().package) + ".apk"); if (base >= 0) {   // a bundle; in an .xapk the main part has the game's own name
        if (progress) progress("Unpacking the bundle", 0.02);
        const fs::path inner = scratch / "import.apk"; const bool ok = mz_zip_reader_extract_to_file(&z.z, mz_uint(base), inner.string().c_str(), 0) && read_apk(inner, scratch, progress, c, info, error);
        if (!ok && error.empty()) error = "the bundle could not be unpacked"; std::error_code ec; fs::remove(inner, ec);
        for (mz_uint i = 0, n = mz_zip_reader_get_num_files(&z.z); ok && c.pictures.size() < 2 && i < n; i++) if (const std::string f = z.name(i); f.size() > 4 && f.compare(f.size() - 4, 4, ".apk") == 0 && f.find("dpi") != std::string::npos) { const Bytes b = z.read(int(i)); Zip part; if (part.init(b)) read_pictures(part, c.pictures); }   // pictures can be in a part of their own
        return ok;
    }
    info = read_manifest(z.read(z.find("AndroidManifest.xml")));
    if (info.package != supported_build().package) { error = "that is not Talking Tom Gold Run"; return false; }
    if (!safe_name(info.version)) { error = "its version number could not be read"; return false; }
    c.version = info.version; if (info.version == supported_build().version) { error = "that is the version you are already playing"; return false; } read_pictures(z, c.pictures);
    if (const int packed = z.find(kData + "data.unity3d"); packed >= 0) {   // newer versions: one large file
        if (progress) progress("Reading the game's data", 0.1);
        const fs::path file = scratch / "import.unity3d"; bool ok = mz_zip_reader_extract_to_file(&z.z, mz_uint(packed), file.string().c_str(), 0);
        if (ok) try {
            DataFile d; ok = d.open(file, error); size_t i = 0;
            auto other = [&](const std::string& n, uint64_t at, uint64_t size) { for (auto& e : d.nodes()) if (e.name == last_part(n) && at + size <= e.size) return d.read(e.start + at, size); return Bytes(); };
            if (ok) for (auto& n : d.nodes()) { if (progress) progress("Looking for assets", 0.2 + 0.7 * double(i++) / double(d.nodes().size())); if (n.flags & 4) c.look(n.name, d.read(n.start, n.size), other); }
            if (ok) c.finish([&](const std::string& n) { for (auto& e : d.nodes()) if (e.name == n) return d.read(e.start, e.size); return Bytes(z.read(z.find(kData + n))); });
        } catch (const std::exception& e) { error = e.what(); ok = false; }
        std::error_code ec; fs::remove(file, ec); if (!ok && error.empty()) error = "its data could not be unpacked"; return ok;
    }
    std::map<std::string, std::vector<int>> files;   // older versions: many files, the large ones cut into .split0, .split1 ...
    for (mz_uint i = 0, n = mz_zip_reader_get_num_files(&z.z); i < n; i++) {
        std::string f = z.name(i); if (f.compare(0, kData.size(), kData) != 0) continue; f = f.substr(kData.size()); if (f.find('/') != std::string::npos) continue;
        size_t part = 0; if (const size_t p = f.rfind(".split"); p != std::string::npos) { part = size_t(std::atoi(f.c_str() + p + 6)); f = f.substr(0, p); } if (part > 9999) continue;
        auto& v = files[f]; if (v.size() <= part) v.resize(part + 1, -1); v[part] = int(i);
    }
    auto whole = [&](const std::string& n) { Bytes all; if (auto f = files.find(n); f != files.end()) for (int i : f->second) { const Bytes b = z.read(i); all.insert(all.end(), b.begin(), b.end()); } return all; };
    auto other = [&](const std::string& n, uint64_t at, uint64_t size) { const Bytes b = whole(last_part(n)); return at + size <= b.size() ? Bytes(b.begin() + std::ptrdiff_t(at), b.begin() + std::ptrdiff_t(at + size)) : Bytes(); };
    size_t i = 0; for (auto& [n, parts] : files) { if (progress && i % 50 == 0) progress("Looking for assets", 0.05 + 0.9 * double(i) / double(files.size())); i++; if (n.find(".res") == std::string::npos) c.look(n, whole(n), other); } c.finish(whole);
    if (files.empty()) { error = "it has no game data in it"; return false; }
    return true;
}
}  // namespace

ApkInfo read_manifest(const std::vector<unsigned char>& x) {
    ApkInfo out; const size_t n = x.size(); auto u16 = [&](size_t p) { return p + 2 <= n ? unsigned(x[p] | x[p + 1] << 8) : 0u; }; auto u32 = [&](size_t p) { return p + 4 <= n ? uint32_t(x[p]) | uint32_t(x[p + 1]) << 8 | uint32_t(x[p + 2]) << 16 | uint32_t(x[p + 3]) << 24 : 0u; };
    if (u16(0) != 3) return out; std::vector<std::string> texts;
    for (size_t p = 8; p + 8 <= n;) {
        const unsigned kind = u16(p); const uint32_t size = u32(p + 4); if (size < 8 || size > n - p) break;
        if (kind == 1) {   // the texts
            const uint32_t count = std::min<uint32_t>(u32(p + 8), size / 4), start = u32(p + 20); const bool narrow = u32(p + 16) & 0x100;
            for (uint32_t i = 0; i < count; i++) {
                size_t at = p + start + u32(p + 28 + 4 * i); std::string s;
                if (narrow) { if (at < n) at += x[at] & 0x80 ? 2 : 1; if (at < n) { size_t len = x[at]; if (len & 0x80) { len = (len & 0x7f) << 8 | (at + 1 < n ? x[at + 1] : 0); at++; } at++; if (at <= n && len <= n - at) s.assign(x.begin() + std::ptrdiff_t(at), x.begin() + std::ptrdiff_t(at + len)); } }
                else { const unsigned len = u16(at); for (unsigned k = 0; k < len && k < 1000; k++) { const unsigned ch = u16(at + 2 + 2 * k); s += ch < 128 ? char(ch) : '?'; } }
                texts.push_back(s); }
        } else if (kind == 0x102) {   // the first element is <manifest>
            const size_t first = p + 16 + u16(p + 24); const unsigned step = u16(p + 26), count = u16(p + 28);
            for (unsigned i = 0; i < count && step >= 20; i++) { const size_t a = first + size_t(i) * step; const uint32_t name = u32(a + 4), value = u32(a + 8); if (name >= texts.size() || value >= texts.size()) continue;
                if (texts[name] == "package") out.package = texts[value]; else if (texts[name] == "versionName") out.version = texts[value]; }
            break; }
        p += size;
    }
    return out;
}

bool version_newer(const std::string& a, const std::string& b) {
    auto parts = [](const std::string& s) { std::vector<long> v; for (size_t i = 0; i < s.size();) { if (s[i] < '0' || s[i] > '9') { i++; continue; } long n = 0; while (i < s.size() && s[i] >= '0' && s[i] <= '9') n = std::min(n, 99999999L) * 10 + (s[i++] - '0'); v.push_back(n); } return v; };
    return parts(a) > parts(b);
}

std::vector<AssetSource> asset_sources(const Layout& l) {
    std::vector<AssetSource> out; std::error_code ec; json names; { std::ifstream f(choices_file(l)); if (f) names = json::parse(f, nullptr, false); }
    for (auto& e : fs::directory_iterator(root(l), ec)) {
        std::ifstream f(e.path() / "assets.json"); if (!f) continue; const json j = json::parse(f, nullptr, false); if (!j.is_object() || !j.contains("textures") || !j["textures"].is_object()) continue;
        AssetSource s; s.version = e.path().filename().string(); try { s.old = j.value("format", 1) < kFormat; s.apk = path_of(j.value("apk", "")); } catch (const std::exception&) { s.old = true; } s.lost = s.apk.empty() || !fs::exists(s.apk, ec);
        for (auto& a : characters()) if (std::all_of(a.needed.begin(), a.needed.end(), [&](const std::string& n) { return j["textures"].contains(n) && fs::exists(e.path() / (n + ".tex"), ec); })) s.assets.insert(a.id);
        if (!s.old && j.contains("looks")) try { for (auto& x : j["looks"]) {
            AssetLook k{x.at("id"), x.at("category"), x.at("name")}; k.parts = x.value("parts", size_t(0)); if (!fs::exists(e.path() / (k.id + ".look"), ec)) continue;
            if (k.id == kCity + s.version) { k.named = false; if (names.is_object() && names.contains(kNameOf + s.version) && names[kNameOf + s.version].is_string()) { k.name = names[kNameOf + s.version]; k.id = city_id(k.name); } }
            s.assets.insert(k.id); s.looks.push_back(k); }
            for (auto& [id, file] : j.at("pictures").items()) if (const fs::path p = e.path() / last_part(file.get<std::string>()); (id == kIcon || id == kLoading) && fs::exists(p, ec)) { s.assets.insert(id); s.pictures[id] = p; } } catch (const std::exception&) {}
        out.push_back(s);
    }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return version_newer(a.version, b.version); }); return out;
}
std::vector<AssetKind> asset_kinds(const std::vector<AssetSource>& sources) {
    std::vector<AssetKind> out; for (auto& a : characters()) if (std::any_of(sources.begin(), sources.end(), [&](const AssetSource& s) { return s.assets.count(a.id) != 0; })) out.push_back(a);
    std::map<std::string, std::map<std::string, AssetKind>> found; for (auto& s : sources) for (auto& k : s.looks) found[k.category].emplace(k.name, AssetKind{k.id, k.category, k.name, {}, {}, (k.id.compare(0, kCity.size(), kCity) != 0 && k.id.compare(0, kQuest.size(), kQuest) != 0 && k.id.compare(0, kSideWorld.size(), kSideWorld) != 0 && k.id.compare(0, kTunnel.size(), kTunnel) != 0 && k.id.compare(0, kSounds.size(), kSounds) != 0) || k.id == kWinterCity || (k.id.compare(0, kSideWorld.size(), kSideWorld) == 0 && own_side_worlds().count(k.id.substr(kSideWorld.size())))});
    for (const char* c : {"City themes", "Quest collectibles", "Sounds", "Worlds", "Side worlds", "Homes"}) for (auto& [n, k] : found[c]) out.push_back(k);
    for (auto& [id, name] : {std::pair(kIcon, "Game icon"), std::pair(kLoading, "Loading screen")}) out.push_back({id, kPictures, name, {}, {}}); return out;
}
std::string version_in_use(const std::vector<AssetSource>& sources, const AssetChoices& c, const AssetKind& a) {
    const auto want = c.find(a.id); std::string best; size_t most = 0; for (auto& s : sources) if (!s.lost && s.assets.count(a.id)) {   // unless one was chosen: the most complete one, and of equals the newest
        if (want != c.end() && want->second == s.version) return s.version; size_t parts = 0; for (auto& k : s.looks) if (k.id == a.id) parts = k.parts; if (best.empty() || parts > most || a.id.compare(0, kTunnel.size(), kTunnel) == 0) { best = s.version; most = parts; } }   // of tunnels the oldest
    return a.ours ? "" : best;
}

const std::vector<OwnIcon>& own_icons() { static const std::vector<OwnIcon> v = {{"one", "Roy Rakoon"}, {"two", "Wrecking ball"}, {"three", "Ginger"}, {"four", "Santa Tom"}, {"five", "Tom and Smiley"}, {"six", "Tom on purple"}, {"seven", "Tom with a gold bar"}}; return v; }
const OwnIcon* own_icon_in_use(const AssetChoices& c) { if (auto i = c.find(kIcon); i != c.end()) for (auto& o : own_icons()) if (i->second == "own:" + o.id) return &o; return nullptr; }
fs::path own_loading_file(const Layout& l) { return l.settings() / "loading-screen.img"; }   // the game tells the kind from what is in it
bool keep_own_loading(const Layout& l, const fs::path& picture, std::string& error) {
    std::ifstream in(picture, std::ios::binary); const std::string data((std::istreambuf_iterator<char>(in)), {});
    const bool png = data.compare(0, 4, "\x89PNG") == 0, jpeg = data.compare(0, 3, "\xFF\xD8\xFF") == 0, webp = data.size() > 12 && data.compare(0, 4, "RIFF") == 0 && data.compare(8, 4, "WEBP") == 0;
    if (!png && !jpeg && !webp) { error = "that is not a PNG, JPEG or WebP picture"; return false; }
    std::error_code ec; fs::create_directories(l.settings(), ec);
    if (!write_file(own_loading_file(l), data.data(), data.size())) { error = "the settings folder cannot be written to"; return false; }
    return true;
}
fs::path picture_in_use(const Layout& l, const std::string& id) {
    if (const AssetChoices c = load_asset_choices(l); id == kLoading) if (auto i = c.find(kLoading); i != c.end() && i->second == kOwnImage) { std::error_code ec; if (fs::exists(own_loading_file(l), ec)) return own_loading_file(l); }
    if (const AssetChoices c = load_asset_choices(l); id == kIcon) if (const OwnIcon* o = own_icon_in_use(c)) {
        Zip z; if (!z.init(l.apk())) return {}; const Bytes b = z.read(z.find("res/mipmap-xxxhdpi-v4/ic_launcher_" + o->id + ".webp")); std::error_code ec; fs::create_directories(l.cache(), ec); const fs::path to = l.cache() / "icon.webp"; return !b.empty() && write_file(to, b.data(), b.size()) ? to : fs::path(); }
    const auto sources = asset_sources(l); AssetKind k; k.id = id; const std::string v = version_in_use(sources, load_asset_choices(l), k); for (auto& s : sources) if (s.version == v) if (auto p = s.pictures.find(id); p != s.pictures.end()) return p->second; return {};
}
bool city_has_snow(const Layout& l, const AssetChoices& c) {
    const auto city = c.find(kCityAsset); if (city == c.end() || city->second == kWinterCity) return true;
    const auto sources = asset_sources(l); return std::none_of(sources.begin(), sources.end(), [&](const AssetSource& s) { return !s.lost && s.assets.count(city->second); });   // it can be gone
}

const std::vector<std::string>& known_city_names() { static const std::vector<std::string> v = {"Christmas", "Default", "10th Anniversary", "Chinatown", "Fall", "Halloween", "Las Vegas", "Summer of Sports", "Wild West"}; return v; }
std::vector<CityTheme> city_themes(const std::vector<AssetSource>& sources) {
    std::vector<CityTheme> out; std::set<std::string> have; for (auto& s : sources) if (!s.lost) for (auto& k : s.looks) have.insert(k.id);
    for (auto& n : known_city_names()) out.push_back({city_id(n), n, city_id(n) == kWinterCity || have.count(city_id(n)) != 0});
    for (auto& s : sources) if (!s.lost) for (auto& k : s.looks) if (k.category == "City themes" && std::none_of(out.begin(), out.end(), [&](const CityTheme& t) { return t.id == k.id; })) out.push_back({k.id, k.name, true});
    std::stable_partition(out.begin() + 1, out.end(), [](const CityTheme& t) { return t.there; }); return out;
}

std::vector<CityTheme> quest_items(const std::vector<AssetSource>& sources) {
    std::vector<CityTheme> out; auto add = [&](const std::string& id, const std::string& name, bool there) { for (auto& t : out) if (t.id == id) { t.there |= there; return; } out.push_back({id, name, there}); };
    for (auto& q : quest_sets()) { std::string id = kQuest + city_id(q.name).substr(kCity.size()); add(id, q.name, id == kWinterQuest); }
    for (auto& s : sources) if (!s.lost) for (auto& k : s.looks) if (k.category == "Quest collectibles") add(k.id, k.name, true);
    std::stable_partition(out.begin() + 1, out.end(), [](const CityTheme& t) { return t.there; }); return out;
}

bool side_world_there(const std::vector<AssetSource>& sources, const std::string& id) {
    return own_side_worlds().count(id) || std::any_of(sources.begin(), sources.end(), [&](const AssetSource& s) { return !s.lost && s.assets.count(kSideWorld + id); });
}

bool import_assets(const Layout& l, const fs::path& apk, const std::string& expected, const std::function<void(const std::string&, double)>& progress, std::string& version, std::string& error) {
    std::error_code ec; fs::create_directories(l.cache(), ec); ApkInfo info; Scenery scenery; if (!scenery.open(l.data() / "data.unity3d", error)) { error = "the game has to be installed first"; return false; } Collector c(scenery);
    try { if (!read_apk(apk, l.cache(), progress, c, info, error)) return false; } catch (const std::exception& e) { error = e.what(); return false; }
    version = info.version; if (!expected.empty() && version != expected) { error = "that is version " + version + ", not " + expected; return false; } if (c.found.empty() && c.looks.empty() && c.pictures.empty()) { error = "nothing that can be used was found in version " + version; return false; }
    const fs::path to = root(l) / version, fresh = root(l) / ".import"; fs::remove_all(fresh, ec); fs::create_directories(fresh, ec); json textures = json::object(), looks = json::array(); bool ok = true;
    for (auto& [n, t] : c.found) { textures[n] = {{"width", t.width}, {"height", t.height}, {"format", t.format}, {"mips", t.mips}}; ok = ok && write_file(fresh / (n + ".tex"), t.data.data(), t.data.size()); }
    for (auto& k : c.looks) { size_t parts = 0; if (k.category == "City themes" || k.category == "Sounds") parts = k.clips.size() + size_t(std::count_if(k.parts.begin(), k.parts.end(), [](const SceneryPart& p) { return !p.mesh.empty(); }));
        looks.push_back({{"id", k.id}, {"category", k.category}, {"name", k.name}, {"parts", parts}}); ok = ok && save_look(fresh / (k.id + ".look"), k); }
    json pictures = json::object(); Pictures own; { Zip z; if (z.init(l.apk())) read_pictures(z, own); }
    for (auto& [id, p] : c.pictures) if (auto o = own.find(id); o == own.end() || o->second.second != p.second) { pictures[id] = id + p.first; ok = ok && write_file(fresh / (id + p.first), p.second.data(), p.second.size()); }   // not if it is the same in the current game
    const std::string text = json{{"version", version}, {"pictures", pictures}, {"format", kFormat}, {"apk", text_of(fs::absolute(apk, ec))}, {"textures", textures}, {"looks", looks}}.dump(2) + "\n"; ok = ok && write_file(fresh / "assets.json", text.data(), text.size());
    if (!ok) { error = "the assets could not be saved; the disk may be full"; fs::remove_all(fresh, ec); return false; }
    fs::remove_all(to, ec); fs::rename(fresh, to, ec); if (ec) { error = "the assets could not be saved: " + ec.message(); return false; }
    fs::remove(l.cache() / "assets.json", ec);   // so that what was built from an earlier import of the same version is made again
    if (progress) progress("Done", 1); return true;
}
bool remove_assets(const Layout& l, const std::string& version, std::string& error) {
    if (!safe_name(version)) { error = "unknown version"; return false; }
    std::error_code ec; fs::remove_all(root(l) / version, ec); if (ec) { error = ec.message(); return false; } return true;
}

AssetChoices load_asset_choices(const Layout& l) {
    AssetChoices out; std::ifstream f(choices_file(l)); if (!f) return out; const json j = json::parse(f, nullptr, false); if (!j.is_object()) return out; const auto sources = asset_sources(l);
    for (auto& [id, v] : j.items()) if (v.is_string()) { std::string to = v; const bool name = id.compare(0, kNameOf.size(), kNameOf) == 0; if ((id == kIcon && to.compare(0, 4, "own:") == 0) || (id == kLoading && to == kOwnImage) || (id == kQuestAsset && to.compare(0, kQuest.size(), kQuest) == 0)) { out[id] = to; continue; }
        for (auto& s : sources) if (id == kCityAsset ? to == s.version || to.compare(0, kCity.size(), kCity) == 0 : name ? id == kNameOf + s.version : s.version == to && (s.old || s.assets.count(id))) {
            if (id == kCityAsset && to == s.version) for (auto& k : s.looks) if (k.category == "City themes") to = k.id;   // it was a version at first
            if (id != kCityAsset || to != s.version) out[id] = to; else if (s.old) out[id] = to; break; } }
    return out;
}
bool save_asset_choices(const Layout& l, const AssetChoices& c, std::string& error) {
    std::error_code ec; fs::create_directories(l.settings(), ec); const std::string text = json(c).dump(2) + "\n"; if (write_file(choices_file(l), text.data(), text.size())) return true; error = "the settings folder cannot be written to"; return false;
}

bool build_assets(const Layout& l, const AssetChoices& c, bool wide, fs::path& out, std::string& error) {
    out.clear(); std::error_code ec; const fs::path made = l.cache() / "assets.apk", note = l.cache() / "assets.json", data = l.cache() / "assets.unity3d", original = l.data() / "data.unity3d";
    const auto sources = asset_sources(l); std::vector<std::pair<AssetKind, std::string>> use; json used = json::object(); const auto city = c.find(kCityAsset), quest = c.find(kQuestAsset); const auto worlds = load_events(l).side_worlds;   // what is really changed
    for (auto& a : asset_kinds(sources)) { const bool theme = a.category == "City themes"; if (a.category == kPictures || (a.category == "Sounds" && !worlds.count("veniceworld"))) continue; if (theme && a.id != (city == c.end() ? kWinterCity : city->second)) continue; if (a.category == "Quest collectibles" && (quest == c.end() || a.id != quest->second)) continue; if (a.category == "Side worlds" && !worlds.count(a.id.substr(a.id.find('-') + 1))) continue; const std::string v = version_in_use(sources, c, a); if (v.empty()) continue;
        if (a.id.compare(0, kTunnel.size(), kTunnel) == 0) { AssetKind whole; whole.id = kSideWorld + a.id.substr(kTunnel.size()); if (!version_in_use(sources, c, whole).empty()) continue; }   // an older version of the whole world has it already
        use.push_back({a, v}); used[a.id] = v; }
    if (use.empty()) { fs::remove(made, ec); fs::remove(note, ec); return true; }
    const std::string stamp = json{{"build", kBuild}, {"wide", wide}, {"choices", used}, {"game", supported_build().version}, {"size", uint64_t(fs::file_size(original, ec))}}.dump();
    { std::ifstream f(note); std::string old((std::istreambuf_iterator<char>(f)), {}); if (old == stamp && fs::exists(made, ec)) { out = made; return true; } }
    fs::create_directories(l.cache(), ec); fs::remove(note, ec); Changes changes; auto& textures = changes.textures; std::vector<std::string> missing; std::set<std::string> needed; Scenery scenery; bool open = false;
    for (auto& [a, version] : use) {
        const std::string damaged = "the assets of version " + version + " are damaged; reload its APK on the Assets tab";
        if (a.needed.empty()) {
            SceneryLook k; k.id = a.id; std::string file = a.id; for (auto& s : sources) if (s.version == version) for (auto& x : s.looks) if (x.id == a.id && !x.named) file = kCity + version;
            if (!load_look(root(l) / version / (file + ".look"), k)) { error = damaged; return false; } if (!open && !(open = scenery.open(original, error))) return false; if (!scenery.apply(k, changes, wide)) { error = a.name + " cannot be added to this version of the game"; return false; } continue; }
        std::ifstream f(root(l) / version / "assets.json"); const json j = json::parse(f, nullptr, false); if (!j.is_object()) { error = damaged; return false; }
        auto take = [&](const std::string& n, bool must) {
            try { const json& e = j.at("textures").at(n); Texture t{n, e.at("width"), e.at("height"), e.at("format"), e.at("mips"), {}}; std::ifstream b(root(l) / version / (n + ".tex"), std::ios::binary); t.data.assign((std::istreambuf_iterator<char>(b)), {}); if (!t.data.empty()) { textures.push_back(std::move(t)); return true; } } catch (const json::exception&) {}
            return !must; };
        for (auto& n : a.needed) { needed.insert(n); if (!take(n, true)) { error = damaged; return false; } } for (auto& n : a.extra) take(n, false);
    }
    Bytes sound;
    if (!change_data(original, changes, data, sound, missing, error)) { fs::remove(data, ec); return false; }
    for (auto& n : missing) if (needed.count(n)) { error = "the current game has no " + n; fs::remove(data, ec); return false; }
    Zip game; mz_zip_archive w{}; bool ok = game.init(l.apk()) && mz_zip_writer_init_file(&w, made.string().c_str(), 0);
    if (ok) { for (mz_uint i = 0, n = mz_zip_reader_get_num_files(&game.z); ok && i < n; i++) { const std::string f = game.name(i); if (f.compare(0, 11, "assets/bin/") == 0 && f != kData + "data.unity3d") ok = mz_zip_writer_add_from_zip_reader(&w, &game.z, i); }
        ok = ok && mz_zip_writer_add_file(&w, (kData + "data.unity3d").c_str(), data.string().c_str(), nullptr, 0, MZ_NO_COMPRESSION) && (sound.empty() || mz_zip_writer_add_mem(&w, (kData + kSoundFile).c_str(), sound.data(), sound.size(), MZ_NO_COMPRESSION)) && mz_zip_writer_finalize_archive(&w); ok = mz_zip_writer_end(&w) && ok; }
    fs::remove(data, ec); if (!ok) { fs::remove(made, ec); error = "the changed game data could not be written; the disk may be full"; return false; }
    if (!write_file(note, stamp.data(), stamp.size())) { error = "the cache folder cannot be written to"; return false; } out = made; return true;
}
}  // namespace gru_launcher
