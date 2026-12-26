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
    if (t.rfind("pre-v", 0) == 0 || (t.rfind("v", 0) == 0 && t.find("-prerelease.") != std::string::npos)) return "prerelease";   // the second form: the first pre-release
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
    size_t p = t.find("-nightly."); if (p == std::string::npos) p = t.rfind('-'); std::string out; for (char c : t.substr(p == std::string::npos ? 0 : p)) if (std::isdigit(static_cast<unsigned char>(c))) out += c; return out;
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
            if (n == "GoldRunUnleashed-win64-setup.exe" || (n.rfind("GoldRunUnleashed-Setup-", 0) == 0 && n.size() > 4 && n.compare(n.size() - 4, 4, ".exe") == 0)) {   // the older name is still recognised
                i.setup_name = n; i.setup_url = a.value("browser_download_url", ""); i.setup_size = a.value("size", 0LL);
                std::string d = a.value("digest", ""); if (d.rfind("sha256:", 0) == 0) i.setup_sha256 = d.substr(7);
            }
        }
        if (!i.tag.empty()) out.push_back(std::move(i));
    }
    return out;
}

std::optional<ReleaseInfo> parse_nightly(const std::string& release_json, const std::string& ref_json) {
    const json ref = json::parse(ref_json, nullptr, false);
    if (!ref.is_object() || !ref.contains("object") || !ref["object"].is_object() || !ref["object"].contains("sha") || !ref["object"]["sha"].is_string()) return std::nullopt;
    const std::string commit = ref["object"]["sha"].get<std::string>(); if (commit.size() < 7) return std::nullopt;
    const std::vector<ReleaseInfo> one = parse_releases("[" + release_json + "]");
    if (one.size() != 1 || one[0].setup_url.empty() || one[0].setup_sha256.empty()) return std::nullopt;
    ReleaseInfo i = one[0]; i.commit = commit; i.tag = "nightly " + commit.substr(0, 7);
    // The release itself keeps the date it was first made; the installer's date is this build's.
    const json rel = json::parse(release_json, nullptr, false);
    for (const auto& a : rel["assets"]) if (a.value("name", "") == i.setup_name && a.contains("updated_at") && a["updated_at"].is_string()) i.published_at = a["updated_at"].get<std::string>();
    return i;
}

std::optional<ReleaseInfo> pick_nightly(const std::optional<ReleaseInfo>& nightly, const std::string& current, const std::string& current_commit) {
    if (!nightly || channel_of(current) == "dev" || (!current_commit.empty() && nightly->commit.rfind(current_commit, 0) == 0)) return std::nullopt;
    return nightly;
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
    return url.rfind("https://github.com/glisteningtwilights/Gold-Run-Unleashed/releases/download/", 0) == 0;
}
}  // namespace gru_launcher
