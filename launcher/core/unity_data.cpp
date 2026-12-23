#include "unity_data.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace gru_launcher {
namespace fs = std::filesystem;
namespace {
struct Reader {   // little-endian unless asked otherwise; throws past the end
    const uint8_t* p; size_t n, at = 0;
    void need(size_t k) const { if (k > n - std::min(at, n)) throw std::runtime_error("the file ends too early"); }
    template <class T> T le() { need(sizeof(T)); T v; std::memcpy(&v, p + at, sizeof(T)); at += sizeof(T); return v; }
    template <class T> T be() { need(sizeof(T)); uint64_t v = 0; for (size_t i = 0; i < sizeof(T); i++) v = v << 8 | p[at + i]; at += sizeof(T); return T(v); }
    void skip(size_t k) { need(k); at += k; }
    void align(size_t a = 4) { at = (at + a - 1) / a * a; }
    std::string zero() { std::string s; for (;;) { need(1); const char c = char(p[at++]); if (!c) return s; s += c; } }
    std::string text() { const uint32_t k = le<uint32_t>(); need(k); std::string s(reinterpret_cast<const char*>(p + at), k); at += k; align(); return s; }
};
void put_be(Bytes& out, uint64_t v, int bytes) { for (int i = bytes - 1; i >= 0; i--) out.push_back(uint8_t(v >> (8 * i))); }
void put_text(Bytes& out, const std::string& s) { out.insert(out.end(), s.begin(), s.end()); out.push_back(0); }

Bytes unpack_lz4(const uint8_t* s, size_t n, size_t size) {
    Bytes out; out.reserve(size); size_t i = 0; const auto bad = [] { throw std::runtime_error("a compressed block is damaged"); };
    auto more = [&](size_t len) { if (len == 15) for (uint8_t b = 255; b == 255;) { if (i >= n) bad(); b = s[i++]; len += b; } return len; };
    while (i < n) {
        const uint8_t token = s[i++]; const size_t literals = more(token >> 4); if (literals > n - i || out.size() + literals > size) bad();
        out.insert(out.end(), s + i, s + i + literals); i += literals; if (i >= n) break;
        if (n - i < 2) bad(); const size_t back = s[i] | s[i + 1] << 8; i += 2; const size_t len = more(token & 15) + 4;
        if (!back || back > out.size() || out.size() + len > size) bad(); for (size_t k = 0, from = out.size() - back; k < len; k++) out.push_back(out[from + k]);
    }
    if (out.size() != size) bad(); return out;
}

// Where the parts of a Texture2D that matter are. The engine versions differ in what stands between them, so each known arrangement is tried and has to make sense throughout.
struct Fields { size_t width, height, bytes, format, mips, streaming; size_t data_at, data_size, stream_offset, stream_size; std::string stream_file; int w, h, f, m; };
bool fields(const uint8_t* p, size_t n, int layout, Fields& x) {
    try {
        Reader r{p, n}; r.text(); if (layout >= 2020) r.skip(4); if (layout == 2020) r.skip(4);   // fallback format; two switches
        x.width = r.at; x.w = r.le<int32_t>(); x.height = r.at; x.h = r.le<int32_t>(); x.bytes = r.at; const uint32_t bytes = r.le<uint32_t>(); if (layout >= 2020) r.skip(4);   // mips left out
        x.format = r.at; x.f = r.le<int32_t>(); x.mips = r.at; x.m = r.le<int32_t>(); r.skip(4); x.streaming = 0;                                                                  // switches
        if (layout == 6000) { if (r.le<uint32_t>() > 200) return false; r.at -= 4; r.text(); x.streaming = r.at; r.skip(8); } else if (layout == 2020) r.skip(4);
        if (r.le<int32_t>() != 1 || r.le<int32_t>() != 2) return false;   // one image, two-dimensional
        r.skip(layout == 5 ? 16 : 24); r.skip(8); if (layout >= 2020) r.skip((size_t(r.le<uint32_t>()) + 3) / 4 * 4);   // filtering, wrapping; lightmap, colour space; a platform's own data
        x.data_size = r.le<uint32_t>(); x.data_at = r.at; r.skip(x.data_size); r.align();
        x.stream_offset = r.at; const bool wide = layout >= 2020; const uint64_t off = wide ? r.le<uint64_t>() : r.le<uint32_t>(); (void)off; x.stream_size = r.at; const uint32_t stream = r.le<uint32_t>(); x.stream_file = r.text();
        return r.at <= n + 3 && r.at + 4 > n && x.w > 0 && x.w <= 8192 && x.h > 0 && x.h <= 8192 && x.m > 0 && x.m < 16 && (x.data_size ? x.data_size == bytes : stream == bytes);
    } catch (const std::runtime_error&) { return false; }
}
int layout_of(const uint8_t* p, size_t n, Fields& x) { for (int l : {6000, 2020, 5}) if (fields(p, n, l, x)) return l; return 0; }
}  // namespace

std::vector<UnityObject> list_objects(const uint8_t* file, size_t size) {
    Reader r{file, size}; r.skip(8); const uint32_t v = r.be<uint32_t>(); uint64_t data = r.be<uint32_t>(); const bool big = r.le<uint8_t>() != 0; r.skip(3);
    if (v < 14 || v > 22 || big) throw std::runtime_error("not a file of a known engine version");
    if (v >= 22) { r.skip(4); r.skip(8); data = r.be<uint64_t>(); r.skip(8); }
    r.zero(); r.skip(4); if (r.le<uint8_t>()) throw std::runtime_error("files with type descriptions are not supported");
    std::vector<int> types; const uint32_t kinds = r.le<uint32_t>(); if (kinds > 100000) throw std::runtime_error("not a file of a known engine version");
    for (uint32_t i = 0; i < kinds; i++) { const int c = r.le<int32_t>(); if (v >= 16) r.skip(1); if (v >= 17) r.skip(2); if (v < 16 ? c < 0 : c == 114) r.skip(16); r.skip(16); types.push_back(c); }
    std::vector<UnityObject> out; const uint32_t count = r.le<uint32_t>(); r.need(size_t(count) * 20); out.reserve(count);
    for (uint32_t i = 0; i < count; i++) {
        UnityObject o; r.align(); o.id = r.le<int64_t>(); o.start = data + (v >= 22 ? r.le<uint64_t>() : r.le<uint32_t>()); o.size = r.le<uint32_t>(); const int32_t t = r.le<int32_t>();
        if (v < 16) { o.type = r.le<uint16_t>(); r.skip(2); if (v == 15) r.skip(1); } else { if (t < 0 || size_t(t) >= types.size()) throw std::runtime_error("the object list is damaged"); o.type = types[size_t(t)]; if (v == 16) r.skip(3); }
        out.push_back(o);
    }
    return out;
}

std::string texture_name(const uint8_t* p, size_t n) { try { Reader r{p, n}; return r.text(); } catch (const std::runtime_error&) { return {}; } }

bool read_texture(const uint8_t* p, size_t n, const std::function<Bytes(const std::string&, uint64_t, uint64_t)>& other, Texture& t) {
    Fields x; const int layout = layout_of(p, n, x); if (!layout) return false;
    t = {texture_name(p, n), x.w, x.h, x.f, x.m, {}}; if (x.data_size) { t.data.assign(p + x.data_at, p + x.data_at + x.data_size); return true; }
    Reader r{p, n, x.stream_offset}; const uint64_t off = layout == 5 ? r.le<uint32_t>() : r.le<uint64_t>(); const uint32_t size = r.le<uint32_t>(); t.data = other(x.stream_file, off, size); return t.data.size() == size && size;
}

bool DataFile::open(const fs::path& file, std::string& error) {
    try {
        path_ = file; std::ifstream f(file, std::ios::binary); Bytes head(4096); f.read(reinterpret_cast<char*>(head.data()), std::streamsize(head.size())); head.resize(size_t(f.gcount())); f.clear();
        Reader r{head.data(), head.size()}; if (r.zero() != "UnityFS") throw std::runtime_error("not a Unity data file");
        format_ = r.be<uint32_t>(); version_ = r.zero(); engine_ = r.zero(); const uint64_t size = r.be<uint64_t>(); const uint32_t packed = r.be<uint32_t>(), unpacked = r.be<uint32_t>(); flags_ = r.be<uint32_t>();
        if (format_ >= 7) r.align(16); if (packed > (64u << 20) || unpacked > (64u << 20) || size != fs::file_size(file)) throw std::runtime_error("the data file is damaged");
        const bool at_end = flags_ & 0x80; Bytes info(packed); f.seekg(std::streamoff(at_end ? size - packed : r.at)); f.read(reinterpret_cast<char*>(info.data()), packed); if (!f) throw std::runtime_error("the data file is damaged");
        uint64_t at = r.at + (at_end ? 0 : packed); if (flags_ & 0x200) at = (at + 15) / 16 * 16;
        const uint32_t how = flags_ & 0x3f; if (how == 2 || how == 3) info = unpack_lz4(info.data(), info.size(), unpacked); else if (how) throw std::runtime_error("the data file uses an unknown compression");
        Reader i{info.data(), info.size()}; i.skip(16); blocks_.clear(); nodes_.clear(); total_ = 0;
        for (uint32_t k = i.be<uint32_t>(); k--;) { Block b{total_, at, 0, 0, 0}; b.size = i.be<uint32_t>(); b.packed = i.be<uint32_t>(); b.flags = i.be<uint16_t>(); total_ += b.size; at += b.packed; blocks_.push_back(b); }
        for (uint32_t k = i.be<uint32_t>(); k--;) { Node d; d.start = i.be<uint64_t>(); d.size = i.be<uint64_t>(); d.flags = i.be<uint32_t>(); d.name = i.zero(); if (d.start + d.size > total_) throw std::runtime_error("the data file is damaged"); nodes_.push_back(d); }
        if (blocks_.empty() || nodes_.empty()) throw std::runtime_error("the data file is empty"); return true;
    } catch (const std::exception& e) { error = e.what(); return false; }
}
size_t DataFile::block_of(uint64_t at) const { return size_t(std::upper_bound(blocks_.begin(), blocks_.end(), at, [](uint64_t v, const Block& b) { return v < b.start; }) - blocks_.begin()) - 1; }
const Bytes& DataFile::block(size_t i) {
    if (auto c = changed_.find(i); c != changed_.end()) return c->second;
    if (cached_at_ == i) return cached_;
    const Block& b = blocks_[i]; std::ifstream f(path_, std::ios::binary); Bytes raw(b.packed); f.seekg(std::streamoff(b.at)); f.read(reinterpret_cast<char*>(raw.data()), b.packed); if (!f) throw std::runtime_error("the data file cannot be read");
    const int how = b.flags & 0x3f; if (how && how != 2 && how != 3) throw std::runtime_error("the data file uses an unknown compression");
    cached_ = how ? unpack_lz4(raw.data(), raw.size(), b.size) : raw; cached_at_ = i; return cached_;
}
Bytes DataFile::read(uint64_t start, uint64_t size) {
    if (start + size > total_) throw std::runtime_error("the data file is damaged"); Bytes out; out.reserve(size);
    while (size) { const size_t i = block_of(start); const Bytes& b = block(i); const uint64_t in = start - blocks_[i].start, k = std::min<uint64_t>(size, b.size() - in); out.insert(out.end(), b.begin() + std::ptrdiff_t(in), b.begin() + std::ptrdiff_t(in + k)); start += k; size -= k; }
    return out;
}
void DataFile::write(uint64_t start, const Bytes& data) {
    for (uint64_t done = 0; done < data.size();) {
        const size_t i = block_of(start + done); if (!changed_.count(i)) { Bytes b = block(i); changed_[i] = std::move(b); } Bytes& b = changed_[i];
        const uint64_t in = start + done - blocks_[i].start, k = std::min<uint64_t>(data.size() - done, b.size() - in); std::copy_n(data.begin() + std::ptrdiff_t(done), k, b.begin() + std::ptrdiff_t(in)); done += k;
    }
}
uint64_t DataFile::append_to_last(const Bytes& data) {
    auto last = std::max_element(nodes_.begin(), nodes_.end(), [](const Node& a, const Node& b) { return a.start + a.size < b.start + b.size; });
    if (last->start + last->size != total_ + tail_.size()) throw std::runtime_error("the data file is laid out differently than expected");
    while (last->size % 16) { tail_.push_back(0); last->size++; } const uint64_t at = last->size; tail_.insert(tail_.end(), data.begin(), data.end()); last->size += data.size(); return at;
}
bool DataFile::save(const fs::path& file, std::string& error) {
    try {
        const uint32_t whole = 131072; std::vector<Block> list = blocks_; std::vector<Bytes> added;
        if (!tail_.empty()) {   // fill the last block up first: all but the last one are the same size
            const size_t i = blocks_.size() - 1; Bytes rest = block(i); rest.insert(rest.end(), tail_.begin(), tail_.end()); list.pop_back();
            for (size_t p = 0; p < rest.size(); p += whole) { added.emplace_back(rest.begin() + std::ptrdiff_t(p), rest.begin() + std::ptrdiff_t(std::min(rest.size(), p + whole))); }
        }
        Bytes info(16, 0); put_be(info, list.size() + added.size(), 4); uint64_t bytes = 0;
        for (size_t i = 0; i < list.size(); i++) { const bool c = changed_.count(i) != 0; const uint32_t packed = c ? list[i].size : list[i].packed; put_be(info, list[i].size, 4); put_be(info, packed, 4); put_be(info, c ? list[i].flags & ~0x3f : list[i].flags, 2); bytes += packed; }
        for (auto& b : added) { put_be(info, b.size(), 4); put_be(info, b.size(), 4); put_be(info, blocks_[0].flags & ~0x3f, 2); bytes += b.size(); }
        put_be(info, nodes_.size(), 4); for (auto& n : nodes_) { put_be(info, n.start, 8); put_be(info, n.size, 8); put_be(info, n.flags, 4); put_text(info, n.name); }
        const uint32_t flags = flags_ & ~uint32_t(0xbf);   // the list goes at the front, uncompressed
        Bytes head; put_text(head, "UnityFS"); put_be(head, format_, 4); put_text(head, version_); put_text(head, engine_); const size_t size_at = head.size(); put_be(head, 0, 8); put_be(head, info.size(), 4); put_be(head, info.size(), 4); put_be(head, flags, 4);
        if (format_ >= 7) while (head.size() % 16) head.push_back(0); head.insert(head.end(), info.begin(), info.end()); if (flags & 0x200) while (head.size() % 16) head.push_back(0);
        const uint64_t size = head.size() + bytes; for (int i = 0; i < 8; i++) head[size_at + size_t(i)] = uint8_t(size >> (56 - 8 * i));
        std::ofstream o(file, std::ios::binary | std::ios::trunc); std::ifstream f(path_, std::ios::binary); Bytes buffer; auto put = [&](const Bytes& b) { o.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size())); }; put(head);
        for (size_t i = 0; i < list.size();) {
            if (auto c = changed_.find(i); c != changed_.end()) { put(c->second); i++; continue; }
            const uint64_t from = list[i].at; uint64_t run = 0; while (i < list.size() && !changed_.count(i) && run < (8u << 20)) run += list[i++].packed;   // many at a time
            buffer.resize(size_t(run)); f.seekg(std::streamoff(from)); f.read(reinterpret_cast<char*>(buffer.data()), std::streamsize(run)); if (!f) throw std::runtime_error("the data file cannot be read"); put(buffer);
        }
        for (auto& b : added) put(b); o.close(); if (!o) throw std::runtime_error("the disk may be full"); return true;
    } catch (const std::exception& e) { error = e.what(); return false; }
}

bool swap_textures(const fs::path& original, const std::vector<Texture>& textures, const fs::path& out, std::vector<std::string>& missing, std::string& error) {
    try {
        DataFile d; if (!d.open(original, error)) return false;
        auto file = std::find_if(d.nodes().begin(), d.nodes().end(), [](const DataFile::Node& n) { return n.name == "resources.assets"; }); const std::string stream = "resources.assets.resS";
        if (file == d.nodes().end() || std::max_element(d.nodes().begin(), d.nodes().end(), [](auto& a, auto& b) { return a.start < b.start; })->name != stream) { error = "the game's data is laid out differently than expected"; return false; }
        std::map<std::string, const Texture*> wanted; for (auto& t : textures) wanted[t.name] = &t;
        const uint64_t base = file->start; Bytes all = d.read(base, file->size); const auto objects = list_objects(all.data(), all.size());
        for (auto& o : objects) {
            if (o.type != 28 || o.start + o.size > all.size()) continue; const uint8_t* p = all.data() + o.start; const auto want = wanted.find(texture_name(p, o.size)); if (want == wanted.end() || !want->second) continue;
            Fields x; if (!fields(p, o.size, 6000, x) || x.data_size || x.stream_file != stream) continue;   // kept in the file next to it, like all large ones: then the entry's length stays the same
            const Texture& t = *want->second; Bytes e(p, p + o.size); auto put = [&](size_t at, uint64_t v, int n) { for (int i = 0; i < n; i++) e[at + size_t(i)] = uint8_t(v >> (8 * i)); };
            put(x.width, uint64_t(t.width), 4); put(x.height, uint64_t(t.height), 4); put(x.bytes, t.data.size(), 4); put(x.format, uint64_t(t.format), 4); put(x.mips, uint64_t(t.mips), 4); put(x.streaming, 0, 4);
            put(x.stream_offset, d.append_to_last(t.data), 8); put(x.stream_size, t.data.size(), 4); d.write(base + o.start, e); want->second = nullptr;
        }
        for (auto& [name, t] : wanted) if (t) missing.push_back(name);
        return d.save(out, error);
    } catch (const std::exception& e) { error = e.what(); return false; }
}
}  // namespace gru_launcher
