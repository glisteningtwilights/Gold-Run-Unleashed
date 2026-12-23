// Checks save backups with made-up saves in a scratch folder. usage: launcher_saves_check <folder>
#include "saves.h"
#include <miniz.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
using namespace gru_launcher; namespace fs = std::filesystem;
static int failed = 0;
static void expect(const char* what, bool ok, const std::string& note = "") { std::printf("%-46s %s %s\n", what, ok ? "ok" : "FAILED", note.c_str()); failed += !ok; }
static void put(const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; }
static std::string get(const fs::path& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static std::map<std::string, std::string> tree(const fs::path& d) { std::map<std::string, std::string> m; for (auto& e : fs::recursive_directory_iterator(d)) if (e.is_regular_file()) m[e.path().lexically_relative(d).generic_string()] = get(e.path()); return m; }
static void zip(const fs::path& p, const std::map<std::string, std::string>& files) {
    mz_zip_archive z{}; mz_zip_writer_init_heap(&z, 0, 0); for (auto& [n, d] : files) mz_zip_writer_add_mem(&z, n.c_str(), d.data(), d.size(), 6);
    void* b; size_t n; mz_zip_writer_finalize_heap_archive(&z, &b, &n); put(p, std::string(static_cast<char*>(b), n)); mz_free(b); mz_zip_writer_end(&z); }

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    fs::path top = argv[1]; fs::remove_all(top); Layout l{top / fs::path(u8"dati \u00e9\u4e2d"), {}, false}; std::string e; l.create(e);
    const fs::path a = l.root / "a.zip", safety = l.root / "backups" / "before.zip"; BackupInfo info;
    expect("nothing to export", !export_saves(l, a, "t", e) && !fs::exists(a), e);
    put(l.saves() / "preferences/game.prefs", std::string("i\tcoins\t5\n\0x", 11)); put(l.saves() / "files/empty", ""); put(l.saves() / fs::path(u8"files/\u00e9/x.bin"), std::string(300000, 'q'));
    put(l.saves() / "preferences/game.prefs.tmp", "half");
    expect("export", export_saves(l, a, "2026-12-23 14:40", e), e); fs::remove(l.saves() / "preferences/game.prefs.tmp"); auto before = tree(l.saves());
    expect("check", check_backup(a, info, e) && info.created == "2026-12-23 14:40" && info.game_version == "26.6.5.21458", e);
    put(l.saves() / "preferences/game.prefs", "i\tcoins\t9\n"); put(l.saves() / "files/later", "x"); auto later = tree(l.saves());
    expect("import", import_saves(l, a, safety, "now", e) && tree(l.saves()) == before, e);
    expect("undo with the safety copy", import_saves(l, safety, l.root / "backups/2.zip", "now", e) && tree(l.saves()) == later, e);
    expect("no leftovers", !fs::exists(l.root / "saves.new") && !fs::exists(l.root / "saves.old"));
    auto refuses = [&](const char* what, const fs::path& f) { bool r = import_saves(l, f, l.root / "never.zip", "now", e); expect(what, !r && tree(l.saves()) == later && !fs::exists(l.root / "never.zip"), e); };
    const std::string head = R"({"format":"gold-run-unleashed-saves","format_version":1})"; const fs::path b = l.root / "b.zip";
    refuses("missing file", l.root / "none.zip"); put(b, "hello"); refuses("not a zip", b); zip(b, {{"x", "y"}}); refuses("some other zip", b);
    zip(b, {{"backup.json", head}}); refuses("no progress", b); zip(b, {{"backup.json", "[1]"}}); refuses("odd header", b);
    zip(b, {{"backup.json", R"({"format":"gold-run-unleashed-saves","format_version":2})"}, {"saves/preferences/g.prefs", "x"}}); refuses("newer format", b);
    for (const char* n : {"saves/../../evil", "saves//evil", "saves/a/../b", "saves/C:evil", "saves/a. /b"}) { zip(b, {{"backup.json", head}, {n, "x"}, {"saves/preferences/g.prefs", "x"}}); refuses(n, b); }
    std::string raw = get(a); put(b, raw.substr(0, raw.size() / 2)); refuses("cut short", b);
    size_t at = raw.find("game.prefs") + 12; raw[at] ^= 0x55; put(b, raw); refuses("damaged", b);
    fs::remove_all(l.saves()); l.create(e); expect("import on a fresh install", import_saves(l, a, l.root / "none2.zip", "now", e) && tree(l.saves()) == before && !fs::exists(l.root / "none2.zip"), e);
    fs::remove_all(top); std::printf("%s\n", failed ? "FAILED" : "all ok"); return failed != 0;
}
