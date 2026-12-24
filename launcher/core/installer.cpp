#include "installer.h"
#include "sha256.h"
#include <miniz.h>
#include <cstdio>
#include <fstream>
#include <nlohmann/json.hpp>

namespace gru_launcher {
namespace fs = std::filesystem;
using nlohmann::json;

// Facts about the one APK build this release supports (its version and the hash of one of its libraries; no game content).
const SupportedBuild& supported_build() {
    static const SupportedBuild b = {"26.6.5.21458", "com.outfit7.talkingtomgoldrun", "1aba91e1c835066447c43872e520da9d7c209c1a4aa601fb8adc6ad9a72562c4"};
    return b;
}

namespace {
const char* kLibs[] = {"libil2cpp.so", "libmain.so", "libunity.so"};

struct Zip {
    mz_zip_archive z{}; bool open = false;
    ~Zip() { close(); }
    bool init(const fs::path& p) { close(); open = mz_zip_reader_init_file(&z, p.string().c_str(), 0); return open; }
    void close() { if (open) mz_zip_reader_end(&z); open = false; }
    int find(const std::string& name) { return mz_zip_reader_locate_file(&z, name.c_str(), nullptr, 0); }
};

struct Sink { std::ofstream out; Sha256 hash; bool ok = true; };
size_t sink_write(void* user, mz_uint64, const void* buf, size_t n) { auto* s = static_cast<Sink*>(user); s->hash.update(buf, n); s->out.write(static_cast<const char*>(buf), std::streamsize(n)); if (!s->out) s->ok = false; return n; }

// Extracts one entry to `dest`; returns its SHA-256 (empty on failure).
std::string extract(Zip& zip, int index, const fs::path& dest) {
    std::error_code ec; fs::create_directories(dest.parent_path(), ec);
    Sink s; s.out.open(dest, std::ios::binary | std::ios::trunc); if (!s.out) return {};
    if (!mz_zip_reader_extract_to_callback(&zip.z, mz_uint(index), sink_write, &s, 0) || !s.ok) return {};
    s.out.close(); return s.hash.hex();
}

std::string hash_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary); if (!f) return {};
    Sha256 h; char buf[1 << 16]; while (f) { f.read(buf, sizeof buf); h.update(buf, size_t(f.gcount())); } return h.hex();
}

bool unpack(const Layout& l, const fs::path& base, const fs::path& arm64, const Progress& progress, std::string& error) {
    std::error_code ec; fs::remove_all(l.unpacked(), ec);
    Zip lib_zip; if (!lib_zip.init(arm64)) { error = "cannot read the arm64 library package"; return false; }
    int i = 0;
    for (const char* n : kLibs) {
        if (progress) progress(std::string("Unpacking ") + n, 0.20 + 0.03 * i++);
        int idx = lib_zip.find(std::string("lib/arm64-v8a/") + n);
        if (idx < 0 || extract(lib_zip, idx, l.libs() / "arm64-v8a" / n).empty()) { error = std::string("the APK has no usable ") + n; return false; }
    }
    Zip base_zip; if (!base_zip.init(base)) { error = "cannot read the base APK"; return false; }
    const std::string prefix = "assets/bin/Data/"; const mz_uint entries = mz_zip_reader_get_num_files(&base_zip.z); mz_uint total = 0, done = 0;
    for (mz_uint k = 0; k < entries; k++) {   // count the game data first so the bar is true to the work left
        mz_zip_archive_file_stat st; if (mz_zip_reader_file_stat(&base_zip.z, k, &st) && !st.m_is_directory && std::string(st.m_filename).compare(0, prefix.size(), prefix) == 0) total++; }
    for (mz_uint k = 0; k < entries; k++) {
        mz_zip_archive_file_stat st; if (!mz_zip_reader_file_stat(&base_zip.z, k, &st) || st.m_is_directory) continue;
        std::string name = st.m_filename; if (name.compare(0, prefix.size(), prefix) != 0) continue;
        if (extract(base_zip, int(k), l.data() / name.substr(prefix.size())).empty()) { error = "could not unpack " + name; return false; }
        if (progress && (++done % 25 == 0 || done == total)) progress("Unpacking game data", 0.30 + 0.60 * double(done) / double(total ? total : 1));
    }
    if (progress) progress("Checking the files", 0.92);
    return true;
}
}  // namespace

bool install_game(const Layout& l, const fs::path& source, const Progress& progress, std::string& error) {
    if (!l.create(error)) return false;
    Zip top; if (!top.init(source)) { error = "that file is not a valid APK bundle"; return false; }
    fs::path base_out = l.game() / "base.apk", split_out = l.game() / "split_arm64.apk";
    int base_idx = top.find("base.apk"), split_idx = top.find("split_config.arm64_v8a.apk");
    if (base_idx < 0) base_idx = top.find(std::string(supported_build().package) + ".apk"); if (split_idx < 0) split_idx = top.find("config.arm64_v8a.apk");   // as an .xapk names them
    if (progress) progress("Copying your APK", 0.02);
    if (base_idx >= 0) {   // a bundle: base APK plus config splits
        if (split_idx < 0) { error = "this bundle has no arm64-v8a package; download the arm64 build"; return false; }
        if (extract(top, base_idx, base_out).empty() || extract(top, split_idx, split_out).empty()) { error = "could not copy the APK files into the game folder"; return false; }
    } else {   // a standalone APK that carries its own libraries
        if (top.find("lib/arm64-v8a/libil2cpp.so") < 0) { error = "this APK has no arm64-v8a libraries; use the .apkm bundle or an arm64 build"; return false; }
        top.close(); std::error_code ec; fs::copy_file(source, base_out, fs::copy_options::overwrite_existing, ec); if (ec) { error = "could not copy the APK: " + ec.message(); return false; }
        fs::copy_file(source, split_out, fs::copy_options::overwrite_existing, ec);
    }
    if (progress) progress("Copied your APK", 0.18);
    if (!unpack(l, base_out, split_out, progress, error)) return false;
    std::string il2cpp = hash_file(l.libs() / "arm64-v8a" / "libil2cpp.so");
    const SupportedBuild& sb = supported_build();
    if (il2cpp != sb.il2cpp_sha256) {
        std::error_code ec; fs::remove_all(l.unpacked(), ec); fs::remove(base_out, ec); fs::remove(split_out, ec);
        error = std::string("this is not the supported version. This release needs Talking Tom Gold Run ") + sb.version; return false;
    }
    json m = {{"version", sb.version}, {"package", sb.package}, {"libil2cpp_sha256", il2cpp}, {"base_apk_sha256", hash_file(base_out)}};
    std::ofstream(l.manifest()) << m.dump(2) << "\n";
    if (progress) progress("Done", 1.0);
    return true;
}

InstallStatus check_install(const Layout& l) {
    InstallStatus s; std::ifstream f(l.manifest()); if (!f) return s;
    json m = json::parse(f, nullptr, false); if (!m.is_object()) return s;
    s.version = m.value("version", ""); s.package = m.value("package", "");
    bool have = fs::exists(l.apk());
    for (const char* n : kLibs) have = have && fs::exists(l.libs() / "arm64-v8a" / n);
    have = have && fs::exists(l.data() / "boot.config");
    s.installed = have && s.version == supported_build().version;
    if (!s.installed && s.version != supported_build().version) s.error = "the installed game version is not supported by this release";
    return s;
}

bool repair_unpacked(const Layout& l, const Progress& progress, std::string& error) {
    fs::path split = l.game() / "split_arm64.apk";
    if (!fs::exists(l.apk()) || !fs::exists(split)) { error = "your APK is no longer in the game folder; run the install again"; return false; }
    return unpack(l, l.apk(), split, progress, error);
}
}  // namespace gru_launcher
