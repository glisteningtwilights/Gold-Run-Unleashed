#include "assets.h"
#include "installer.h"
#include "unity_data.h"
#include <miniz.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>

namespace gru_launcher {
namespace fs = std::filesystem;
using nlohmann::json;

const std::vector<AssetKind>& asset_kinds() {   // of the characters, only these six have changed between versions so far
    static const std::vector<AssetKind> v = [] {
        std::vector<AssetKind> out;
        for (const char* n : {"Tom", "Angela", "Ginger", "Ben", "Hank", "Becca"}) { const std::string s = n; std::string id = s; id[0] = char(id[0] + 32);
            out.push_back({"character-" + id, "Characters", "Talking " + s, {s + "_Default_Body_TEX_RGB"}, s == "Tom" ? std::vector<std::string>{"Tom_UI_TEX"} : std::vector<std::string>{s + "_TEX_RGB", s + "_TEX_A"}}); }   // extra: their portraits
        return out; }();
    return v;
}

namespace {
constexpr int kBuild = 1;   // raise when build_assets makes something different from the same choices
const std::string kData = "assets/bin/Data/";
fs::path root(const Layout& l) { return l.root / "assets"; }
fs::path choices_file(const Layout& l) { return l.settings() / "assets.json"; }

struct Zip {
    mz_zip_archive z{}; bool open = false;
    ~Zip() { if (open) mz_zip_reader_end(&z); }
    bool init(const fs::path& p) { open = mz_zip_reader_init_file(&z, p.string().c_str(), 0); return open; }
    int find(const std::string& n) { return mz_zip_reader_locate_file(&z, n.c_str(), nullptr, 0); }
    std::string name(mz_uint i) { mz_zip_archive_file_stat s; return mz_zip_reader_file_stat(&z, i, &s) && !s.m_is_directory ? s.m_filename : ""; }
    Bytes read(int i) { size_t n = 0; Bytes b; if (i < 0) return b; if (void* p = mz_zip_reader_extract_to_heap(&z, mz_uint(i), &n, 0)) { b.assign(static_cast<uint8_t*>(p), static_cast<uint8_t*>(p) + n); mz_free(p); } return b; }
};

// Keeps the textures an asset consists of, out of everything the APK has.
struct Collector {
    std::map<std::string, Texture> found; std::set<std::string> wanted;
    Collector() { for (auto& a : asset_kinds()) { wanted.insert(a.needed.begin(), a.needed.end()); wanted.insert(a.extra.begin(), a.extra.end()); } }
    void look(const Bytes& file, const std::function<Bytes(const std::string&, uint64_t, uint64_t)>& other) {
        std::vector<UnityObject> objects; try { objects = list_objects(file.data(), file.size()); } catch (const std::exception&) { return; }   // sounds and the like
        for (auto& o : objects) if (o.type == 28 && o.start + o.size <= file.size()) {
            const uint8_t* p = file.data() + o.start; const std::string n = texture_name(p, o.size); if (!wanted.count(n) || found.count(n)) continue;
            Texture t; if (read_texture(p, o.size, other, t)) found[n] = std::move(t); }
    }
};

bool write_file(const fs::path& p, const void* data, size_t n) { std::ofstream o(p, std::ios::binary | std::ios::trunc); o.write(static_cast<const char*>(data), std::streamsize(n)); o.close(); return bool(o); }
std::string last_part(const std::string& s) { const size_t p = s.find_last_of('/'); return p == std::string::npos ? s : s.substr(p + 1); }
bool safe_name(const std::string& s) { return !s.empty() && s.size() < 80 && s[0] != '.' && s.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._-") == std::string::npos; }

bool read_apk(const fs::path& apk, const fs::path& scratch, const std::function<void(const std::string&, double)>& progress, Collector& c, ApkInfo& info, std::string& error) {
    Zip z; if (!z.init(apk)) { error = "that file is not an APK"; return false; }
    if (const int base = z.find("base.apk"); base >= 0) {   // a bundle
        if (progress) progress("Unpacking the bundle", 0.02);
        const fs::path inner = scratch / "import.apk"; const bool ok = mz_zip_reader_extract_to_file(&z.z, mz_uint(base), inner.string().c_str(), 0) && read_apk(inner, scratch, progress, c, info, error);
        if (!ok && error.empty()) error = "the bundle could not be unpacked"; std::error_code ec; fs::remove(inner, ec); return ok;
    }
    info = read_manifest(z.read(z.find("AndroidManifest.xml")));
    if (info.package != supported_build().package) { error = "that is not Talking Tom Gold Run"; return false; }
    if (!safe_name(info.version)) { error = "its version number could not be read"; return false; }
    if (info.version == supported_build().version) { error = "that is the version you are already playing"; return false; }
    if (const int packed = z.find(kData + "data.unity3d"); packed >= 0) {   // newer versions: one large file
        if (progress) progress("Reading the game's data", 0.1);
        const fs::path file = scratch / "import.unity3d"; bool ok = mz_zip_reader_extract_to_file(&z.z, mz_uint(packed), file.string().c_str(), 0);
        if (ok) try {
            DataFile d; ok = d.open(file, error); size_t i = 0;
            auto other = [&](const std::string& n, uint64_t at, uint64_t size) { for (auto& e : d.nodes()) if (e.name == last_part(n) && at + size <= e.size) return d.read(e.start + at, size); return Bytes(); };
            if (ok) for (auto& n : d.nodes()) { if (progress) progress("Looking for assets", 0.2 + 0.7 * double(i++) / double(d.nodes().size())); if (n.flags & 4) c.look(d.read(n.start, n.size), other); }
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
    size_t i = 0; for (auto& [n, parts] : files) { if (progress && i % 50 == 0) progress("Looking for assets", 0.05 + 0.9 * double(i) / double(files.size())); i++; if (n.find(".res") == std::string::npos) c.look(whole(n), other); }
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
    std::vector<AssetSource> out; std::error_code ec;
    for (auto& e : fs::directory_iterator(root(l), ec)) {
        std::ifstream f(e.path() / "assets.json"); if (!f) continue; const json j = json::parse(f, nullptr, false); if (!j.is_object() || !j.contains("textures") || !j["textures"].is_object()) continue;
        AssetSource s{e.path().filename().string(), {}};
        for (auto& a : asset_kinds()) if (std::all_of(a.needed.begin(), a.needed.end(), [&](const std::string& n) { return j["textures"].contains(n) && fs::exists(e.path() / (n + ".tex"), ec); })) s.assets.insert(a.id);
        out.push_back(s);
    }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return version_newer(a.version, b.version); }); return out;
}

bool import_assets(const Layout& l, const fs::path& apk, const std::function<void(const std::string&, double)>& progress, std::string& version, std::string& error) {
    std::error_code ec; fs::create_directories(l.cache(), ec); Collector c; ApkInfo info;
    try { if (!read_apk(apk, l.cache(), progress, c, info, error)) return false; } catch (const std::exception& e) { error = e.what(); return false; }
    version = info.version; if (c.found.empty()) { error = "nothing that can be used was found in version " + version; return false; }
    const fs::path to = root(l) / version, fresh = root(l) / ".import"; fs::remove_all(fresh, ec); fs::create_directories(fresh, ec); json textures = json::object();
    for (auto& [n, t] : c.found) { textures[n] = {{"width", t.width}, {"height", t.height}, {"format", t.format}, {"mips", t.mips}}; if (!write_file(fresh / (n + ".tex"), t.data.data(), t.data.size())) { error = "the assets could not be saved; the disk may be full"; fs::remove_all(fresh, ec); return false; } }
    const std::string text = json{{"version", version}, {"textures", textures}}.dump(2) + "\n"; if (!write_file(fresh / "assets.json", text.data(), text.size())) { error = "the assets could not be saved; the disk may be full"; return false; }
    fs::remove_all(to, ec); fs::rename(fresh, to, ec); if (ec) { error = "the assets could not be saved: " + ec.message(); return false; }
    fs::remove(l.cache() / "assets.json", ec);   // so that what was built from an earlier import of the same version is made again
    if (progress) progress("Done", 1); return true;
}
bool remove_assets(const Layout& l, const std::string& version, std::string& error) {
    if (!safe_name(version)) { error = "unknown version"; return false; }
    std::error_code ec; fs::remove_all(root(l) / version, ec); if (ec) { error = ec.message(); return false; } return true;
}

AssetChoices load_asset_choices(const Layout& l) {
    AssetChoices out; std::ifstream f(choices_file(l)); if (!f) return out; const json j = json::parse(f, nullptr, false); if (!j.is_object()) return out;
    const auto sources = asset_sources(l); for (auto& [id, v] : j.items()) if (v.is_string()) for (auto& s : sources) if (s.version == v.get<std::string>() && s.assets.count(id)) out[id] = s.version;
    return out;
}
bool save_asset_choices(const Layout& l, const AssetChoices& c, std::string& error) {
    std::error_code ec; fs::create_directories(l.settings(), ec); const std::string text = json(c).dump(2) + "\n"; if (write_file(choices_file(l), text.data(), text.size())) return true; error = "the settings folder cannot be written to"; return false;
}

bool build_assets(const Layout& l, const AssetChoices& c, fs::path& out, std::string& error) {
    out.clear(); std::error_code ec; const fs::path made = l.cache() / "assets.apk", note = l.cache() / "assets.json", data = l.cache() / "assets.unity3d", original = l.data() / "data.unity3d";
    if (c.empty()) { fs::remove(made, ec); fs::remove(note, ec); return true; }
    const std::string stamp = json{{"build", kBuild}, {"choices", c}, {"game", supported_build().version}, {"size", uint64_t(fs::file_size(original, ec))}}.dump();
    { std::ifstream f(note); std::string old((std::istreambuf_iterator<char>(f)), {}); if (old == stamp && fs::exists(made, ec)) { out = made; return true; } }
    fs::create_directories(l.cache(), ec); fs::remove(note, ec); std::vector<Texture> textures; std::vector<std::string> missing; std::set<std::string> needed;
    for (auto& a : asset_kinds()) if (auto v = c.find(a.id); v != c.end()) {
        std::ifstream f(root(l) / v->second / "assets.json"); const json j = json::parse(f, nullptr, false); if (!j.is_object()) { error = "the assets of version " + v->second + " are damaged; add its APK again"; return false; }
        auto take = [&](const std::string& n, bool must) {
            try { const json& e = j.at("textures").at(n); Texture t{n, e.at("width"), e.at("height"), e.at("format"), e.at("mips"), {}}; std::ifstream b(root(l) / v->second / (n + ".tex"), std::ios::binary); t.data.assign((std::istreambuf_iterator<char>(b)), {}); if (!t.data.empty()) { textures.push_back(std::move(t)); return true; } } catch (const json::exception&) {}
            return !must; };
        for (auto& n : a.needed) { needed.insert(n); if (!take(n, true)) { error = "the assets of version " + v->second + " are damaged; add its APK again"; return false; } } for (auto& n : a.extra) take(n, false);
    }
    if (!swap_textures(original, textures, data, missing, error)) { fs::remove(data, ec); return false; }
    for (auto& n : missing) if (needed.count(n)) { error = "the current game has no " + n; fs::remove(data, ec); return false; }
    Zip game; mz_zip_archive w{}; bool ok = game.init(l.apk()) && mz_zip_writer_init_file(&w, made.string().c_str(), 0);
    if (ok) { for (mz_uint i = 0, n = mz_zip_reader_get_num_files(&game.z); ok && i < n; i++) { const std::string f = game.name(i); if (f.compare(0, 11, "assets/bin/") == 0 && f != kData + "data.unity3d") ok = mz_zip_writer_add_from_zip_reader(&w, &game.z, i); }
        ok = ok && mz_zip_writer_add_file(&w, (kData + "data.unity3d").c_str(), data.string().c_str(), nullptr, 0, MZ_NO_COMPRESSION) && mz_zip_writer_finalize_archive(&w); ok = mz_zip_writer_end(&w) && ok; }
    fs::remove(data, ec); if (!ok) { fs::remove(made, ec); error = "the changed game data could not be written; the disk may be full"; return false; }
    if (!write_file(note, stamp.data(), stamp.size())) { error = "the cache folder cannot be written to"; return false; } out = made; return true;
}
}  // namespace gru_launcher
