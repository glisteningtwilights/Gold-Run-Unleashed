#include "unity_data.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <set>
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

UnityFile read_unity_file(const uint8_t* file, size_t size) {
    Reader r{file, size}; r.skip(8); const uint32_t v = r.be<uint32_t>(); uint64_t data = r.be<uint32_t>(); const bool big = r.le<uint8_t>() != 0; r.skip(3);
    if (v < 14 || v > 22 || big) throw std::runtime_error("not a file of a known engine version");
    if (v >= 22) { r.skip(12); data = r.be<uint64_t>(); r.skip(8); }
    UnityFile f; f.data = data; const std::string engine = r.zero(); f.old = engine.compare(0, 2, "5.") == 0 && engine.size() > 2 && engine[2] < '5'; r.skip(4);
    if (r.le<uint8_t>()) throw std::runtime_error("files with type descriptions are not supported");
    std::vector<int> types; const uint32_t kinds = r.le<uint32_t>(); if (kinds > 100000) throw std::runtime_error("not a file of a known engine version");
    for (uint32_t i = 0; i < kinds; i++) { const int c = r.le<int32_t>(); if (v >= 16) r.skip(1); if (v >= 17) r.skip(2); if (v < 16 ? c < 0 : c == 114) r.skip(16); r.skip(16); types.push_back(c); }
    const uint32_t count = r.le<uint32_t>(); r.need(size_t(count) * 20); f.objects.reserve(count);
    for (uint32_t i = 0; i < count; i++) {
        UnityObject o; r.align(); o.id = r.le<int64_t>(); o.entry = r.at; o.start = data + (v >= 22 ? r.le<uint64_t>() : r.le<uint32_t>()); o.size = r.le<uint32_t>(); const int32_t t = r.le<int32_t>();
        if (v < 16) { o.type = r.le<uint16_t>(); r.skip(2); if (v == 15) r.skip(1); } else { if (t < 0 || size_t(t) >= types.size()) throw std::runtime_error("the object list is damaged"); o.type = types[size_t(t)]; if (v == 16) r.skip(3); }
        if (o.start + o.size <= size) f.objects.push_back(o);
    }
    for (uint32_t n = r.le<uint32_t>(); n--;) { r.skip(4); r.align(); r.skip(8); }   // scripts
    for (uint32_t n = r.le<uint32_t>(); n--;) { r.zero(); r.skip(20); const std::string path = r.zero(); f.others.push_back(path.substr(path.find_last_of('/') + 1)); }
    return f;
}

namespace {
struct MeshParts { std::string name; Bytes pieces, plain, packed, box; uint32_t count = 0, usage = 0, switches = 0; size_t colours = 0; bool open = false; };   // pieces: the sub-meshes as the current version writes them; plain: triangles and corners that are not packed; colours: where in `packed` they are; open: nothing is packed
void put_empty(Bytes& o) { o.insert(o.end(), 4, 0); o.push_back(14); o.insert(o.end(), 3 + 14 * 4 + 4, 0); }   // no corners, 14 unused kinds of data about them
void skip_list(Reader& r, size_t each) { const uint32_t n = r.le<uint32_t>(); r.need(size_t(n) * each); r.at += size_t(n) * each; r.align(); }
bool mesh_parts(const uint8_t* p, size_t n, int layout, MeshParts& m) {   // like textures: each arrangement is tried and must fit to the last byte
    try {
        Reader r{p, n}; m = {}; m.name = r.text(); m.count = r.le<uint32_t>(); if (!m.count || m.count > 64) return false;
        for (uint32_t i = 0; i < m.count; i++) { r.need(48); const uint8_t* s = r.p + r.at; m.pieces.insert(m.pieces.end(), s, s + 12); if (layout == 5) m.pieces.insert(m.pieces.end(), 4, 0); m.pieces.insert(m.pieces.end(), s + 12, s + (layout == 5 ? 44 : 48)); r.at += layout == 5 ? 44 : 48; }
        for (int i = 0; i < 6; i++) if (r.le<uint32_t>()) return false;   // no shapes to blend and no bones
        r.skip(4); if (layout >= 2020) { if (r.le<uint32_t>() || r.le<uint32_t>()) return false; } m.switches = r.le<uint32_t>(); if (layout >= 2020 && r.le<uint32_t>()) return false;   // root bone; switches; 16-bit numbers
        const size_t open = r.at; if (layout == 5) { if (r.le<uint32_t>() || r.le<uint32_t>()) return false; r.skip(4); if (r.le<uint32_t>()) return false; skip_list(r, 4); if (r.le<uint32_t>()) return false; m.plain.assign(4, 0); put_empty(m.plain); }   // packed only
        else { skip_list(r, 1); m.open = r.le<uint32_t>() != 0; skip_list(r, 4); skip_list(r, 1); m.plain.assign(p + open, p + r.at); }
        const size_t from = r.at; auto numbers = [&](bool real) { const uint32_t k = r.le<uint32_t>(); if (real) r.skip(8); skip_list(r, 1); r.skip(1); r.align(); return k; };
        const uint32_t corners = numbers(true); numbers(true); numbers(true); numbers(true); for (int i = 0; i < 3; i++) numbers(false); m.colours = r.at - from; numbers(true); numbers(false); const uint32_t triangles = numbers(false); r.skip(4);
        if (m.open ? corners || triangles : !corners || corners % 3 || !triangles) return false; m.packed.assign(p + from, p + r.at); r.need(24); m.box.assign(p + r.at, p + r.at + 24); r.skip(24); m.usage = r.le<uint32_t>();
        if (layout == 6000) r.skip(4); skip_list(r, 1); skip_list(r, 1); if (layout >= 2020) { r.skip(8); r.skip(8); if (r.le<uint32_t>()) return false; r.text(); }
        return r.at <= n + 3 && r.at + 4 > n;
    } catch (const std::runtime_error&) { return false; }
}
void put_le(Bytes& o, uint64_t v, int bytes) { for (int i = 0; i < bytes; i++) o.push_back(uint8_t(v >> (8 * i))); }
std::string small(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
}  // namespace

Bytes convert_mesh(const uint8_t* p, size_t n) {
    MeshParts m; Bytes o; if (!mesh_parts(p, n, 6000, m) && !mesh_parts(p, n, 2020, m) && !mesh_parts(p, n, 5, m)) return o;
    put_le(o, m.name.size(), 4); o.insert(o.end(), m.name.begin(), m.name.end()); while (o.size() % 4) o.push_back(0);
    put_le(o, m.count, 4); o.insert(o.end(), m.pieces.begin(), m.pieces.end()); for (int i = 0; i < 9; i++) put_le(o, 0, 4);   // no shapes, no bones
    put_le(o, m.switches, 4); put_le(o, 0, 4); o.insert(o.end(), m.plain.begin(), m.plain.end());   // how it is packed and kept; 16-bit numbers
    o.insert(o.end(), m.packed.begin(), m.packed.end()); o.insert(o.end(), m.box.begin(), m.box.end()); put_le(o, m.usage, 4); put_le(o, 30, 4); put_le(o, 0, 4); put_le(o, 0, 4);
    put_le(o, 0x3f800000, 4); put_le(o, 0x3f800000, 4); for (int i = 0; i < 4; i++) put_le(o, 0, 4); return o;
}
double mesh_share(const Bytes& mesh, const std::function<bool(int, int, int)>& test) {
    MeshParts m; if (!mesh_parts(mesh.data(), mesh.size(), 6000, m)) return 0;
    if (m.open) {   // all about one corner together, the colour being the fourth kind of data: 4 numbers of 8 bits
        Reader r{m.plain.data(), m.plain.size()}; skip_list(r, 1); const uint32_t n = r.le<uint32_t>(), kinds = r.le<uint32_t>(); if (kinds != 14) return 0; const uint8_t* k = r.p + r.at; r.skip(56); const uint32_t bytes = r.le<uint32_t>(); r.need(bytes);
        if (!n || bytes % n || k[12] || k[14] != 2 || (k[15] & 15) != 4) return 0; const size_t each = bytes / n; if (k[13] + 4u > each) return 0; size_t hits = 0; for (size_t i = 0; i < n; i++) { const uint8_t* c = r.p + r.at + i * each + k[13]; hits += test(c[0], c[1], c[2]); } return double(hits) / n;
    }
    Reader r{m.packed.data(), m.packed.size(), m.colours}; const uint32_t n = r.le<uint32_t>() / 4; const float range = r.le<float>(), start = r.le<float>(); const uint32_t bytes = r.le<uint32_t>(); const uint8_t* data = r.p + r.at; r.skip(bytes); r.align(); const uint32_t bits = r.le<uint8_t>();
    if (!n || !bits || bits > 16 || uint64_t(n) * 4 * bits > uint64_t(bytes) * 8) return 0; size_t hits = 0;
    auto c = [&](size_t i) { uint32_t v = 0; for (uint32_t b = 0; b < bits; b++) { const size_t at = i * bits + b; v |= uint32_t(data[at / 8] >> (at % 8) & 1) << b; } return int((float(v) / float((1u << bits) - 1) * range + start) * 255 + 0.5f); };
    for (size_t i = 0; i < n; i++) hits += test(c(4 * i), c(4 * i + 1), c(4 * i + 2)); return double(hits) / double(n);
}
namespace {
// The objects with one of these names, in small letters: "name", or "outer/name" for one directly in another. Object's id -> the name it was found by, and where in the file it is switched on or off.
struct Place { std::string name; uint64_t active; };
std::map<int64_t, Place> places(const Bytes& file, const UnityFile& f, const std::set<std::string>& names) {
    std::set<std::string> parts; for (auto& n : names) { const size_t cut = n.find('/'); parts.insert(n.substr(cut + 1)); if (cut != std::string::npos) parts.insert(n.substr(0, cut)); }
    std::map<int64_t, Place> found, out; std::map<int64_t, std::pair<int64_t, int64_t>> in;   // in: transform -> object, the transform it is in
    for (auto& o : f.objects) if (o.type == 1) try {   // its components, a layer, the name, a tag, whether it is on
        Reader r{file.data() + o.start, o.size}; const uint32_t n = r.le<uint32_t>(); r.need(size_t(n) * 12); r.at += size_t(n) * (f.old ? 16 : 12); r.skip(4); const std::string name = small(r.text()); r.skip(2); if (parts.count(name)) found[o.id] = {name, o.start + r.at}; } catch (const std::runtime_error&) {}
    if (found.empty()) return out; for (auto& [id, p] : found) if (names.count(p.name)) out[id] = p;
    for (auto& o : f.objects) if (o.type == 4) try {
        Reader r{file.data() + o.start, o.size}; r.skip(4); const int64_t whose = r.le<int64_t>(); if (!found.count(whose)) continue; r.skip(40); const uint32_t n = r.le<uint32_t>(); r.need(size_t(n) * 12); r.skip(size_t(n) * 12 + 4); in[o.id] = {whose, r.le<int64_t>()}; } catch (const std::runtime_error&) {}
    for (auto& [t, p] : in) if (auto up = in.find(p.second); up != in.end()) { const Place& x = found[p.first]; const std::string name = found[up->second.first].name + "/" + x.name; if (names.count(name)) out[p.first] = {name, x.active}; }
    return out;
}
}  // namespace
std::map<std::string, MeshRef> shown_meshes(const Bytes& file, const UnityFile& f, const std::set<std::string>& names) {
    const auto named = places(file, f, names); std::map<std::string, MeshRef> out;
    if (!named.empty()) for (auto& o : f.objects) if (o.type == 33) try {   // MeshFilter: whose, and which mesh
        Reader r{file.data() + o.start, o.size}; if (r.le<int32_t>()) continue; const auto g = named.find(r.le<int64_t>()); const int32_t where = r.le<int32_t>(); const int64_t id = r.le<int64_t>(); if (g == named.end() || !id || where < 0 || size_t(where) > f.others.size()) continue;
        out.emplace(g->second.name, MeshRef{where ? f.others[size_t(where) - 1] : "", id}); } catch (const std::runtime_error&) {}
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
uint64_t DataFile::append(const Bytes& data, uint64_t base) {
    const uint64_t end = total_ + tail_.size(); std::vector<Node*> last; for (auto& n : nodes_) if (n.start + n.size == end) last.push_back(&n);
    if (last.empty()) throw std::runtime_error("the data file is laid out differently than expected");
    const size_t before = tail_.size(); while ((total_ + tail_.size() - base) % 16) tail_.push_back(0); const uint64_t at = total_ + tail_.size(); tail_.insert(tail_.end(), data.begin(), data.end()); for (Node* n : last) n->size += tail_.size() - before; return at;
}
void DataFile::stretch(const std::string& name) { for (auto& n : nodes_) if (n.name == name) n.size = total_ + tail_.size() - n.start; }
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

bool change_data(const fs::path& original, const Changes& changes, const fs::path& out, std::vector<std::string>& missing, std::string& error) {
    try {
        const auto& [textures, meshes, hide, links] = changes; DataFile d; if (!d.open(original, error)) return false; const std::string main = "resources.assets", stream = "resources.assets.resS"; DataFile::Node file{}, side{};
        for (auto& n : d.nodes()) { if (n.name == main) file = n; if (n.name == stream) side = n; }
        if (!file.size || side.start != file.start + file.size) { error = "the game's data is laid out differently than expected"; return false; }
        std::map<std::string, const Texture*> wanted; for (auto& t : textures) wanted[t.name] = &t;
        const Bytes all = d.read(file.start, file.size); const UnityFile f = read_unity_file(all.data(), all.size());
        auto put = [](Bytes& e, size_t at, uint64_t v, int n) { for (int i = 0; i < n; i++) e[at + size_t(i)] = uint8_t(v >> (8 * i)); };
        for (auto& o : f.objects) {
            if (o.type != 28) continue; const uint8_t* p = all.data() + o.start; const auto want = wanted.find(texture_name(p, o.size)); if (want == wanted.end() || !want->second) continue;
            Fields x; if (!fields(p, o.size, 6000, x) || x.data_size || x.stream_file != stream) continue;   // kept in the file next to it, like all large ones: then the entry's length stays the same
            const Texture& t = *want->second; Bytes e(p, p + o.size);
            put(e, x.width, uint64_t(t.width), 4); put(e, x.height, uint64_t(t.height), 4); put(e, x.bytes, t.data.size(), 4); put(e, x.format, uint64_t(t.format), 4); put(e, x.mips, uint64_t(t.mips), 4); put(e, x.streaming, 0, 4);
            put(e, x.stream_offset, d.append(t.data, side.start) - side.start, 8); put(e, x.stream_size, t.data.size(), 4); d.write(file.start + o.start, e); want->second = nullptr;
        }
        for (auto& [name, t] : wanted) if (t) missing.push_back(name);
        if (!meshes.empty()) {   // a mesh can be longer than the one it replaces: it goes to the end, and the list of objects is told so
            std::set<std::string> names; for (auto& [n, m] : meshes) names.insert(n); const auto shown = shown_meshes(all, f, names); std::map<int64_t, const UnityObject*> by_id; for (auto& o : f.objects) by_id[o.id] = &o;
            for (auto& [name, mesh] : meshes) {
                const auto s = shown.find(name); const auto o = s == shown.end() || !s->second.file.empty() ? by_id.end() : by_id.find(s->second.id); if (o == by_id.end() || o->second->type != 43) { missing.push_back(name); continue; }
                Bytes e(12); put(e, 0, d.append(mesh, file.start + f.data) - file.start - f.data, 8); put(e, 8, mesh.size(), 4); d.write(file.start + o->second->entry, e);
            }
            d.stretch(main); for (auto& n : d.nodes()) if (n.name == main) { Bytes size; put_be(size, n.size, 8); d.write(file.start + 24, size); }   // the file's own idea of its length
        }
        if (!hide.empty()) { std::set<std::string> left(hide.begin(), hide.end()); for (auto& [id, p] : places(all, f, left)) { d.write(file.start + p.active, Bytes{0}); left.erase(p.name); } missing.insert(missing.end(), left.begin(), left.end()); }
        if (!links.empty()) {
            std::set<std::string> names; for (auto& k : links) names.insert({k.in, k.from, k.to}); std::map<std::string, const UnityObject*> found;
            for (auto& o : f.objects) if (o.type == 114 && o.size > 32) try { Reader r{all.data() + o.start, o.size, 28}; const std::string n = r.text(); if (names.count(n)) found[n] = &o; } catch (const std::runtime_error&) {}
            for (auto& k : links) {
                bool done = false; if (found.count(k.in) && found.count(k.from) && found.count(k.to)) { const UnityObject& o = *found[k.in];
                    for (size_t i = 32; i + 12 <= o.size; i += 4) { Reader r{all.data() + o.start, o.size, i}; if (r.le<int32_t>() || r.le<int64_t>() != found[k.from]->id) continue; Bytes e(8); put(e, 0, uint64_t(found[k.to]->id), 8); d.write(file.start + o.start + i + 4, e); done = true; } }
                if (!done) missing.push_back(k.in); }
        }
        return d.save(out, error);
    } catch (const std::exception& e) { error = e.what(); return false; }
}
}  // namespace gru_launcher
