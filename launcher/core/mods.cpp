#include "mods.h"
#include "mods_create.h"
#include <miniz.h>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>

namespace gru_launcher {
namespace fs = std::filesystem;
using nlohmann::json;

std::string parse_manifest(const std::string& text, ModInfo& m) {
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return "mod.json is not valid JSON.";
    auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
    m.id = str("id"); m.name = str("name"); m.version = str("version"); m.author = str("author"); m.description = str("description");
    m.replaces_base = j.value("replaces_base", false);
    if (j.contains("depends") && j["depends"].is_array()) for (auto& d : j["depends"]) if (d.is_string()) m.depends.push_back(d.get<std::string>());
    if (!valid_mod_id(m.id)) return "The mod id is missing or not in the form yourname.modname.";
    if (m.name.empty()) m.name = m.id;
    if (j.value("api", 1) > 1) return "This mod needs a newer launcher.";
    return "";
}

static unsigned be32(const unsigned char* p) { return unsigned(p[0]) << 24 | unsigned(p[1]) << 16 | unsigned(p[2]) << 8 | p[3]; }

static void check_icon(ModInfo& m) {
    if (m.icon_png.empty()) return;
    const auto& b = m.icon_png; static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    if (b.size() < 24 || !std::equal(sig, sig + 8, b.begin())) { m.icon_note = "The icon is not a PNG file."; m.icon_png.clear(); return; }
    if (be32(&b[16]) < 128 || be32(&b[20]) < 128) m.icon_note = "The icon is smaller than 128x128.";
}

static std::string read_file(const fs::path& p) { std::ifstream f(p, std::ios::binary); return std::string(std::istreambuf_iterator<char>(f), {}); }

static ModInfo load_pack(const fs::path& p) {
    ModInfo m; m.path = p; m.name = p.stem().string(); mz_zip_archive z{};
    if (!mz_zip_reader_init_file(&z, p.string().c_str(), 0)) { m.problem = "This file is not a mod package."; return m; }
    size_t n = 0; void* d = mz_zip_reader_extract_file_to_heap(&z, "mod.json", &n, 0);
    if (!d) { m.problem = "There is no mod.json inside."; mz_zip_reader_end(&z); return m; }
    std::string text(static_cast<char*>(d), n); mz_free(d);
    std::string icon = "icon.png"; { json j = json::parse(text, nullptr, false); if (j.is_object() && j.contains("icon") && j["icon"].is_string()) icon = j["icon"].get<std::string>(); }
    std::string fallback = m.name; m.problem = parse_manifest(text, m); if (m.name.empty()) m.name = fallback;
    if (void* ic = mz_zip_reader_extract_file_to_heap(&z, icon.c_str(), &n, 0)) { m.icon_png.assign(static_cast<unsigned char*>(ic), static_cast<unsigned char*>(ic) + n); mz_free(ic); }
    mz_zip_reader_end(&z); check_icon(m); return m;
}

static ModInfo load_folder(const fs::path& p) {
    ModInfo m; m.path = p; m.in_development = true; m.name = p.filename().string();
    fs::path mj = p / "mod.json"; if (!fs::exists(mj)) { m.problem = "There is no mod.json in this folder."; return m; }
    std::string fallback = m.name; m.problem = parse_manifest(read_file(mj), m); if (m.name.empty()) m.name = fallback;
    std::string icon = "icon.png"; { json j = json::parse(read_file(mj), nullptr, false); if (j.is_object() && j.contains("icon") && j["icon"].is_string()) icon = j["icon"].get<std::string>(); }
    if (icon.find("..") == std::string::npos) { std::string b = read_file(p / icon); m.icon_png.assign(b.begin(), b.end()); }
    check_icon(m); return m;
}

static fs::path order_file(const Layout& l) { return l.mods() / "load_order.json"; }

std::vector<ModInfo> scan_mods(const Layout& l) {
    std::vector<ModInfo> found; std::error_code ec;
    for (auto& e : fs::directory_iterator(l.mods(), ec)) if (e.is_regular_file() && e.path().extension() == ".tompack") found.push_back(load_pack(e.path()));
    for (auto& e : fs::directory_iterator(l.mods() / "dev", ec)) if (e.is_directory()) found.push_back(load_folder(e.path()));
    std::map<std::string, int> seen;
    for (auto& m : found) if (m.problem.empty() && ++seen[m.id] > 1) m.problem = "Another mod already uses the id " + m.id + ".";

    std::vector<std::pair<std::string, bool>> saved;
    json j = json::parse(read_file(order_file(l)), nullptr, false);
    if (j.is_object() && j.contains("order") && j["order"].is_array()) for (auto& e : j["order"]) if (e.is_object() && e.contains("id") && e["id"].is_string()) saved.push_back({e["id"].get<std::string>(), e.value("enabled", false)});

    std::vector<ModInfo> out; std::vector<bool> used(found.size(), false);
    for (auto& [id, on] : saved) for (size_t i = 0; i < found.size(); i++)
        if (!used[i] && found[i].problem.empty() && found[i].id == id) { found[i].enabled = on; out.push_back(found[i]); used[i] = true; break; }
    std::vector<size_t> rest; for (size_t i = 0; i < found.size(); i++) if (!used[i]) rest.push_back(i);
    std::sort(rest.begin(), rest.end(), [&](size_t a, size_t b) { if (found[a].problem.empty() != found[b].problem.empty()) return found[a].problem.empty(); return found[a].name < found[b].name; });
    for (size_t i : rest) out.push_back(found[i]);
    check_dependencies(out); return out;
}

bool save_load_order(const Layout& l, const std::vector<ModInfo>& mods, std::string& error) {
    json order = json::array();
    for (auto& m : mods) if (m.problem.empty()) order.push_back({{"id", m.id}, {"enabled", m.enabled}});
    std::error_code ec; fs::create_directories(l.mods(), ec);
    std::ofstream f(order_file(l), std::ios::binary); if (!f) { error = "Could not write " + order_file(l).string(); return false; }
    f << json{{"order", order}}.dump(2) << "\n"; return true;
}

bool set_enabled(std::vector<ModInfo>& mods, size_t i, bool on) {
    if (i >= mods.size()) return false;
    if (on && !mods[i].problem.empty()) return false;
    mods[i].enabled = on; check_dependencies(mods); return true;
}

bool move_mod(std::vector<ModInfo>& mods, size_t i, int dir) {
    if (i >= mods.size()) return false;
    long j = long(i) + dir; if (j < 0 || j >= long(mods.size())) return false;
    if (!mods[size_t(j)].problem.empty() || !mods[i].problem.empty()) return false;   // mods that cannot load stay at the end
    std::swap(mods[i], mods[size_t(j)]); check_dependencies(mods); return true;
}

void check_dependencies(std::vector<ModInfo>& mods) {
    for (size_t i = 0; i < mods.size(); i++) {
        ModInfo& m = mods[i];
        if (!m.problem.empty()) continue;
        m.warning.clear();
        std::string missing, off, late;
        for (auto& d : m.depends) {
            if (d.compare(0, 5, "base:") == 0) continue;
            size_t at = mods.size(); for (size_t k = 0; k < mods.size(); k++) if (mods[k].problem.empty() && mods[k].id == d) at = k;
            if (at == mods.size()) missing += (missing.empty() ? "" : ", ") + d;
            else if (m.enabled && !mods[at].enabled) off += (off.empty() ? "" : ", ") + d;
            else if (at > i) late += (late.empty() ? "" : ", ") + d;
        }
        std::string w;
        if (!missing.empty()) w = "Needs a mod you do not have: " + missing + ".";
        else if (!off.empty()) w = "Needs " + off + " switched on.";
        else if (!late.empty()) w = "Move it below " + late + ", which it needs.";
        if (!w.empty()) m.warning = w;
    }
}

}  // namespace gru_launcher
