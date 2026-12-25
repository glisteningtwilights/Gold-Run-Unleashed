#include "updater.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace gru_launcher {
using nlohmann::json;

bool is_nightly_tag(const std::string& t) { return t.rfind("nightly-", 0) == 0 || (t.rfind("v", 0) == 0 && t.find("-nightly.") != std::string::npos); }
std::string channel_of(const std::string& t) {
    if (is_nightly_tag(t)) return "nightly";
    if (t.rfind("v", 0) == 0 && t.find("-pre.") != std::string::npos) return "prerelease";
    if (t.size() > 1 && t[0] == 'v' && std::isdigit(static_cast<unsigned char>(t[1]))) return "stable";
    return "dev";
}
namespace {
std::vector<long> numbers(const std::string& t) {
    std::vector<long> v; size_t i = 0;
    while (i < t.size()) { if (std::isdigit(static_cast<unsigned char>(t[i]))) { char* end = nullptr; v.push_back(std::strtol(t.c_str() + i, &end, 10)); i = size_t(end - t.c_str()); } else i++; }
    return v;
}
std::string built_at(const std::string& t) {   // when a nightly or pre-release was made, as year to second without separators
    size_t p = t.find("-nightly."); if (p == std::string::npos) p = t.find("-pre."); std::string out; for (char c : t.substr(p == std::string::npos ? 0 : p)) if (std::isdigit(static_cast<unsigned char>(c))) out += c; return out;
}
}  // namespace

bool is_newer(const std::string& c, const std::string& cur) {
    const std::string a = channel_of(c), b = channel_of(cur);
    if (a == "dev") return false;
    if (a != b) return true;
    if (a != "stable") return built_at(c) > built_at(cur);
    return numbers(c) > numbers(cur);   // lexicographic over the version numbers: 1.10.0 beats 1.9.0
}

std::vector<ReleaseInfo> parse_releases(const std::string& text) {
    std::vector<ReleaseInfo> out; json j = json::parse(text, nullptr, false);
    if (!j.is_array()) return out;
    for (const auto& r : j) {
        if (!r.is_object() || r.value("draft", false)) continue;
        ReleaseInfo i; i.tag = r.value("tag_name", ""); i.page_url = r.value("html_url", ""); i.prerelease = r.value("prerelease", false);
        if (r.contains("body") && r["body"].is_string()) i.body = r["body"].get<std::string>();
        if (r.contains("published_at") && r["published_at"].is_string()) i.published_at = r["published_at"].get<std::string>();
        if (r.contains("assets") && r["assets"].is_array()) for (const auto& a : r["assets"]) {
            std::string n = a.value("name", "");
            if (n == "GoldRunUnleashed-win64-setup.exe" || n == "GoldRunUnleashed-nightly-win64-setup.exe" || n == "GoldRunUnleashed-prerelease-win64-setup.exe" || (n.rfind("GoldRunUnleashed-Setup-", 0) == 0 && n.size() > 4 && n.compare(n.size() - 4, 4, ".exe") == 0)) {   // the older name is still recognised
                i.setup_name = n; i.setup_url = a.value("browser_download_url", ""); i.setup_size = a.value("size", 0LL);
                std::string d = a.value("digest", ""); if (d.rfind("sha256:", 0) == 0) i.setup_sha256 = d.substr(7);
            }
        }
        if (!i.tag.empty()) out.push_back(std::move(i));
    }
    return out;
}

namespace {
const char* const kNightlyFiles = "https://raw.githubusercontent.com/glisteningtwilights/Gold-Run-Unleashed/nightly-builds/";
bool plain_exe_name(const std::string& n) {   // a file name and nothing else: it is saved under this name and run
    if (n.size() < 5 || n.compare(n.size() - 4, 4, ".exe") != 0 || n[0] == '.') return false;
    return std::all_of(n.begin(), n.end(), [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-' || c == '_'; });
}
}  // namespace

std::vector<ReleaseInfo> parse_nightly(const std::string& text) {
    const json j = json::parse(text, nullptr, false); if (!j.is_object()) return {};
    auto str = [&](const char* key) { return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string(); };
    ReleaseInfo i; i.tag = str("tag"); i.body = str("body"); i.published_at = str("published_at"); i.setup_sha256 = str("sha256"); i.setup_name = str("setup");
    if (channel_of(i.tag) != "nightly" || !plain_exe_name(i.setup_name) || i.setup_sha256.empty()) return {};
    if (j.contains("size") && j["size"].is_number_integer()) i.setup_size = j["size"].get<long long>();
    i.setup_url = kNightlyFiles + i.setup_name; i.page_url = "https://github.com/glisteningtwilights/Gold-Run-Unleashed/tree/nightly-builds"; i.prerelease = true;
    return {i};
}

std::optional<ReleaseInfo> pick_update(const std::vector<ReleaseInfo>& rs, const std::string& current, const std::string& channel) {
    if (channel_of(current) == "dev") return std::nullopt;
    const ReleaseInfo* best = nullptr;
    for (const auto& r : rs) {
        if (r.setup_url.empty() || channel_of(r.tag) != channel || !is_newer(r.tag, current)) continue;
        if (!best || is_newer(r.tag, best->tag)) best = &r;
    }
    if (!best) return std::nullopt;
    return *best;
}

bool is_trusted_download(const std::string& url) {
    if (url.rfind(kNightlyFiles, 0) == 0) return plain_exe_name(url.substr(std::string(kNightlyFiles).size()));
    return url.rfind("https://github.com/glisteningtwilights/Gold-Run-Unleashed/releases/download/", 0) == 0;
}
}  // namespace gru_launcher
