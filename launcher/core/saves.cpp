#include "saves.h"
#include "installer.h"
#include <miniz.h>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <vector>

namespace gru_launcher {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {
const char* kInfoName = "backup.json"; const char* kFormat = "gold-run-unleashed-saves"; constexpr int kFormatVersion = 1;
const std::string kPrefix = "saves/";
constexpr mz_uint64 kMaxTotal = 1ull << 30;   // far more than any save; a damaged or hostile file must not fill the disk

struct File { std::string name; std::string data; };   // name: relative to the saves folder, with forward slashes, UTF-8

std::string utf8(const fs::path& p) { auto s = p.generic_u8string(); return std::string(s.begin(), s.end()); }
fs::path from_utf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

bool read_file(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary); if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {}); return !f.bad();
}
bool write_file(const fs::path& p, const void* data, size_t n) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc); f.write(static_cast<const char*>(data), std::streamsize(n)); f.close(); return !f.fail();
}

// Only plain relative names, and nothing Windows would read as another drive, stream or folder.
bool safe_name(const std::string& n) {
    if (n.empty() || n.size() > 400 || n.front() == '/' || n.back() == '/') return false;
    for (unsigned char c : n) if (c < 32 || std::string("\\:*?\"<>|").find(char(c)) != std::string::npos) return false;
    for (size_t i = 0; i <= n.size();) { size_t j = n.find('/', i); if (j == std::string::npos) j = n.size(); std::string part = n.substr(i, j - i);
        if (part.empty() || part.back() == '.' || part.back() == ' ') return false; i = j + 1; }   // covers "." and ".."
    return true;
}

bool is_progress(const std::string& name) { return name.rfind("preferences/", 0) == 0 && name.size() > 6 && name.compare(name.size() - 6, 6, ".prefs") == 0; }

bool read_backup(const fs::path& source, BackupInfo& info, std::vector<File>& files, std::string& error) {
    const char* not_ours = "This file is not a Gold Run: Unleashed save backup.";
    std::string raw; if (!read_file(source, raw)) { error = "The file could not be opened."; return false; }
    struct Reader { mz_zip_archive z{}; bool open = false; ~Reader() { if (open) mz_zip_reader_end(&z); } } r;
    r.open = mz_zip_reader_init_mem(&r.z, raw.data(), raw.size(), 0); if (!r.open) { error = not_ours; return false; }
    auto entry = [&](mz_uint i, size_t size, std::string& out) { out.resize(size); return size == 0 || mz_zip_reader_extract_to_mem(&r.z, i, out.data(), out.size(), 0); };   // also checks the entry's checksum
    mz_zip_archive_file_stat st; std::string text; const int at = mz_zip_reader_locate_file(&r.z, kInfoName, nullptr, 0);
    if (at < 0 || !mz_zip_reader_file_stat(&r.z, mz_uint(at), &st) || st.m_uncomp_size > 65536 || !entry(mz_uint(at), size_t(st.m_uncomp_size), text)) { error = not_ours; return false; }
    const json m = json::parse(text, nullptr, false);
    auto str = [&](const char* k) { return m.contains(k) && m[k].is_string() ? m[k].get<std::string>() : std::string(); };
    if (!m.is_object() || str("format") != kFormat || !m.contains("format_version") || !m["format_version"].is_number_integer()) { error = not_ours; return false; }
    if (m["format_version"].get<int>() > kFormatVersion) { error = "This backup was made by a newer version of Gold Run: Unleashed. Update first, then import it."; return false; }
    info.created = str("created"); info.game_version = str("game_version");
    mz_uint64 total = 0; bool progress = false;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&r.z); i++) {
        if (!mz_zip_reader_file_stat(&r.z, i, &st)) { error = "The backup is damaged."; return false; }
        std::string name = st.m_filename; if (st.m_is_directory || name.rfind(kPrefix, 0) != 0) continue;
        name.erase(0, kPrefix.size()); total += st.m_uncomp_size;
        if (!safe_name(name) || total > kMaxTotal) { error = "The backup contains something that does not belong in a save, so it was not used."; return false; }
        File f; f.name = name; if (!entry(i, size_t(st.m_uncomp_size), f.data)) { error = "The backup is damaged."; return false; }
        progress = progress || (is_progress(name) && !f.data.empty()); files.push_back(std::move(f));
    }
    if (!progress) { error = "The backup has no progress in it."; return false; }
    return true;
}
}  // namespace

bool has_saves(const Layout& l) {
    std::error_code ec;
    for (auto& e : fs::directory_iterator(l.saves() / "preferences", ec)) if (e.path().extension() == ".prefs" && e.file_size(ec) > 0 && !ec) return true;
    return false;
}

std::vector<Backup> list_backups(const Layout& l) {
    std::vector<std::pair<fs::file_time_type, Backup>> found; std::error_code ec;
    for (fs::directory_iterator it(l.backups(), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e; Backup b{it->path(), {}}; std::string why;
        if (it->is_regular_file(e) && it->path().extension() == ".zip" && check_backup(b.file, b.info, why)) found.push_back({it->last_write_time(e), std::move(b)});
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.second.info.created != b.second.info.created ? a.second.info.created > b.second.info.created : a.first > b.first; });
    std::vector<Backup> out; for (auto& f : found) out.push_back(std::move(f.second)); return out;
}

fs::path new_backup_path(const Layout& l, const std::string& name, const std::string& fallback) {
    std::string n; for (unsigned char c : name) if (c >= 32 && std::string("/\\:*?\"<>|").find(char(c)) == std::string::npos) n += char(c);
    while (!n.empty() && (n.back() == ' ' || n.back() == '.')) n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(0, 1);
    if (n.empty()) n = fallback;
    std::error_code ec; fs::path p = l.backups() / from_utf8(n + ".zip");
    for (int i = 2; fs::exists(p, ec); i++) p = l.backups() / from_utf8(n + " (" + std::to_string(i) + ").zip");
    return p;
}

bool export_saves(const Layout& l, const fs::path& dest, const std::string& created, std::string& error) {
    if (!has_saves(l)) { error = "There are no saves yet."; return false; }
    struct Writer { mz_zip_archive z{}; bool open = false; ~Writer() { if (open) mz_zip_writer_end(&z); } } w;
    w.open = mz_zip_writer_init_heap(&w.z, 0, 1 << 20); if (!w.open) { error = "Not enough memory."; return false; }
    const std::string info = json{{"format", kFormat}, {"format_version", kFormatVersion}, {"created", created}, {"game_version", supported_build().version}}.dump(2) + "\n";
    bool ok = mz_zip_writer_add_mem(&w.z, kInfoName, info.data(), info.size(), MZ_BEST_COMPRESSION);
    std::error_code ec; fs::recursive_directory_iterator it(l.saves(), ec), end;
    for (; ok && !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file() || it->path().extension() == ".tmp") continue;
        std::string data; if (!read_file(it->path(), data)) { error = "Could not read " + utf8(it->path()) + "."; return false; }
        ok = mz_zip_writer_add_mem(&w.z, (kPrefix + utf8(it->path().lexically_relative(l.saves()))).c_str(), data.data(), data.size(), MZ_BEST_COMPRESSION);
    }
    if (ec) { error = "Could not read the saves folder: " + ec.message(); return false; }
    void* buf = nullptr; size_t size = 0; ok = ok && mz_zip_writer_finalize_heap_archive(&w.z, &buf, &size); if (!ok) { error = "The backup could not be made."; return false; }
    fs::path tmp = dest; tmp += ".tmp";   // written whole and then renamed, so an older backup of the same name is never left half replaced
    ok = write_file(tmp, buf, size); mz_free(buf);
    if (ok) { BackupInfo check; std::vector<File> files; if (!read_backup(tmp, check, files, error)) { fs::remove(tmp, ec); error = "The backup did not read back correctly, so it was not kept. " + error; return false; } }
    if (ok) { fs::rename(tmp, dest, ec); ok = !ec; }
    if (!ok) { fs::remove(tmp, ec); error = "The backup could not be written there. Check that there is space and that you can write to that folder."; return false; }
    return true;
}

bool check_backup(const fs::path& source, BackupInfo& info, std::string& error) { std::vector<File> files; return read_backup(source, info, files, error); }

bool import_saves(const Layout& l, const fs::path& source, const fs::path& safety_copy, const std::string& now, std::string& error) {
    BackupInfo info; std::vector<File> files; if (!read_backup(source, info, files, error)) return false;
    std::error_code ec;
    if (has_saves(l)) {
        fs::create_directories(safety_copy.parent_path(), ec); std::string why;
        if (!export_saves(l, safety_copy, now, why)) { error = "Your current saves could not be backed up first, so nothing was changed. " + why; return false; }
    }
    const fs::path fresh = l.root / "saves.new", old = l.root / "saves.old";
    fs::remove_all(fresh, ec); fs::remove_all(old, ec);
    for (auto& f : files) {
        const fs::path to = fresh / from_utf8(f.name); fs::create_directories(to.parent_path(), ec);
        if (!write_file(to, f.data.data(), f.data.size())) { fs::remove_all(fresh, ec); error = "The backup could not be unpacked, so nothing was changed. Check that there is space on the disk."; return false; }
    }
    const char* busy = "The saves folder is in use, so nothing was changed. Close the game and any window showing that folder, then try again.";
    if (fs::exists(l.saves(), ec)) { fs::rename(l.saves(), old, ec); if (ec) { fs::remove_all(fresh, ec); error = busy; return false; } }
    fs::rename(fresh, l.saves(), ec);
    if (ec) { fs::rename(old, l.saves(), ec); fs::remove_all(fresh, ec); error = busy; return false; }
    fs::remove_all(old, ec); return true;
}
}  // namespace gru_launcher
