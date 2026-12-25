#include "unity_data.h"
#include <map>
#include <algorithm>
#include <cmath>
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
        Reader r{p, n}; r.text(); if (layout >= 2018) r.skip(4); if (layout == 2020 || layout == 2018 || layout == 2022) r.skip(4);   // fallback format; two switches
        x.width = r.at; x.w = r.le<int32_t>(); x.height = r.at; x.h = r.le<int32_t>(); x.bytes = r.at; const uint32_t bytes = r.le<uint32_t>(); if (layout >= 2020) r.skip(4);   // mips left out
        x.format = r.at; x.f = r.le<int32_t>(); x.mips = r.at; x.m = r.le<int32_t>(); r.skip(4); x.streaming = 0;                                                                  // switches
        if (layout >= 2022) { if (r.le<uint32_t>() > 200) return false; r.at -= 4; r.text(); x.streaming = r.at; r.skip(8); } else if (layout >= 2018) r.skip(4);
        if (r.le<int32_t>() != 1 || r.le<int32_t>() != 2) return false;   // one image, two-dimensional
        r.skip(layout == 5 ? 16 : 24); r.skip(8); if (layout >= 2020) r.skip((size_t(r.le<uint32_t>()) + 3) / 4 * 4);   // filtering, wrapping; lightmap, colour space; a platform's own data
        x.data_size = r.le<uint32_t>(); x.data_at = r.at; r.skip(x.data_size); r.align();
        x.stream_offset = r.at; const bool wide = layout >= 2020; const uint64_t off = wide ? r.le<uint64_t>() : r.le<uint32_t>(); (void)off; x.stream_size = r.at; const uint32_t stream = r.le<uint32_t>(); x.stream_file = r.text();
        return r.at <= n + 3 && r.at + 4 > n && x.w > 0 && x.w <= 8192 && x.h > 0 && x.h <= 8192 && x.m > 0 && x.m < 16 && (x.data_size ? x.data_size == bytes : stream == bytes);
    } catch (const std::runtime_error&) { return false; }
}
int layout_of(const uint8_t* p, size_t n, Fields& x) { for (int l : {6000, 2022, 2020, 2018, 5}) if (fields(p, n, l, x)) return l; return 0; }
}  // namespace

UnityFile read_unity_file(const uint8_t* file, size_t size) {
    Reader r{file, size}; r.skip(8); const uint32_t v = r.be<uint32_t>(); uint64_t data = r.be<uint32_t>(); const bool big = r.le<uint8_t>() != 0; r.skip(3);
    if (v < 14 || v > 22 || big) throw std::runtime_error("not a file of a known engine version");
    if (v >= 22) { r.skip(12); data = r.be<uint64_t>(); r.skip(8); }
    UnityFile f; f.data = data; const std::string engine = r.zero(); f.old = engine.compare(0, 2, "5.") == 0 && engine.size() > 2 && engine[2] < '5'; f.engine = std::atoi(engine.c_str()); r.skip(4);
    if (r.le<uint8_t>()) throw std::runtime_error("files with type descriptions are not supported");
    std::vector<int> types; std::vector<std::pair<int, ScriptKind>> described; const uint32_t kinds = r.le<uint32_t>(); if (kinds > 100000) throw std::runtime_error("not a file of a known engine version");
    for (uint32_t i = 0; i < kinds; i++) { const int c = r.le<int32_t>(); if (v >= 16) r.skip(1); int which = -1; if (v >= 17) which = r.le<int16_t>(); ScriptKind k; auto take = [&] { r.need(16); Bytes b(r.p + r.at, r.p + r.at + 16); r.at += 16; return b; }; if (v < 16 ? c < 0 : c == 114) k.id = take(); k.hash = take(); if (c == 114 && which >= 0) described.push_back({which, k}); types.push_back(c); }
    const uint32_t count = r.le<uint32_t>(); r.need(size_t(count) * 20); f.objects.reserve(count);
    for (uint32_t i = 0; i < count; i++) {
        UnityObject o; r.align(); o.id = r.le<int64_t>(); o.entry = r.at; o.start = data + (v >= 22 ? r.le<uint64_t>() : r.le<uint32_t>()); o.size = r.le<uint32_t>(); const int32_t t = r.le<int32_t>();
        if (v < 16) { o.type = r.le<uint16_t>(); r.skip(2); if (v == 15) r.skip(1); } else { if (t < 0 || size_t(t) >= types.size()) throw std::runtime_error("the object list is damaged"); o.type = types[size_t(t)]; if (v == 16) r.skip(3); }
        if (o.start + o.size <= size) f.objects.push_back(o);
    }
    std::vector<std::pair<int32_t, int64_t>> scripts; for (uint32_t n = r.le<uint32_t>(); n--;) { const int32_t file = r.le<int32_t>(); r.align(); scripts.push_back({file, r.le<int64_t>()}); }
    for (auto& [which, k] : described) if (size_t(which) < scripts.size()) { k.file = scripts[size_t(which)].first; k.script = scripts[size_t(which)].second; f.scripts.push_back(k); }
    for (uint32_t n = r.le<uint32_t>(); n--;) { r.zero(); r.skip(20); const std::string path = r.zero(); f.others.push_back(path.substr(path.find_last_of('/') + 1)); }
    return f;
}

namespace {
void put_le(Bytes& o, uint64_t v, int bytes) { for (int i = 0; i < bytes; i++) o.push_back(uint8_t(v >> (8 * i))); }
struct MeshParts { std::string name; Bytes pieces, plain, packed, box, bones; uint32_t count = 0, usage = 0, switches = 0; size_t colours = 0; bool open = false, wide = false; std::string outside; uint64_t from = 0; uint32_t bytes = 0; };   // pieces: the sub-meshes as the current version writes them; plain: triangles and corners that are not packed; colours: where in `packed` they are; open: nothing is packed; outside, from, bytes: where the corners are if they are in another file; wide: 32-bit corner numbers
void skip_list(Reader& r, size_t each) { const uint32_t n = r.le<uint32_t>(); r.need(size_t(n) * each); r.at += size_t(n) * each; r.align(); }
bool mesh_parts(const uint8_t* p, size_t n, int layout, MeshParts& m, Bytes* bone = nullptr) {   // like textures: each arrangement is tried and must fit to the last byte
    try {
        Reader r{p, n}; m = {}; m.name = r.text(); m.count = r.le<uint32_t>(); if (!m.count || m.count > 64) return false;
        for (uint32_t i = 0; i < m.count; i++) { r.need(48); const uint8_t* s = r.p + r.at; m.pieces.insert(m.pieces.end(), s, s + 12); if (layout == 5) m.pieces.insert(m.pieces.end(), 4, 0); m.pieces.insert(m.pieces.end(), s + 12, s + (layout == 5 ? 44 : 48)); r.at += layout == 5 ? 44 : 48; }
        for (int i = 0; i < 4; i++) if (r.le<uint32_t>()) return false;   // no shapes to blend
        const uint32_t bones = bone ? 1 : 0; if (r.le<uint32_t>() != bones) return false; if (bones) { r.need(64); bone->assign(r.p + r.at, r.p + r.at + 64); r.skip(64); } if (r.le<uint32_t>() != bones) return false; r.skip(4 * bones);
        r.skip(4); if (layout >= 2019) { if (r.le<uint32_t>() != bones) return false; r.skip(24 * bones); skip_list(r, 4); } m.switches = r.le<uint32_t>(); if (layout >= 2018) { const uint32_t w = r.le<uint32_t>(); if (w > 1) return false; m.wide = w; }   // root bone; switches; 16-bit numbers
        const size_t open = r.at; if (layout == 5) {   // no bones; which kinds of data there are; the kinds: place, direction, colour, two for textures and three more, in another order than now
            skip_list(r, 1); const size_t end = r.at; if (r.le<uint32_t>()) return false; r.skip(4); const uint32_t corners = r.le<uint32_t>(), kinds = r.le<uint32_t>(); if (kinds > 8) return false; uint32_t kind[14] = {}; static const int now[8] = {0, 1, 3, 4, 5, 6, 7, 2};
            for (uint32_t i = 0; i < kinds; i++) { const uint32_t k = r.le<uint32_t>(); if (!(k >> 24)) continue; if ((k & 0xff) || (k >> 16 & 0xff) > 2) return false; kind[now[i]] = i == 0 && (k >> 24) == 4 ? (k & 0xffffff) | 0x34000000u : k; }   // one stream only; places have a fourth number that means nothing
            const size_t data = r.at; skip_list(r, 1); m.open = corners != 0; m.plain.assign(p + open, p + end); put_le(m.plain, corners, 4); put_le(m.plain, 14, 4);
            const uint32_t length = Reader{p, n, data}.le<uint32_t>(), at = kind[3] >> 8 & 0xff; if (corners && (kind[3] >> 16) == 0x400 && length % corners == 0 && at + 16 <= length / corners) {   // colours in full numbers, which take four bytes now
                kind[3] = at << 8 | 0x04020000u; for (uint32_t& k : kind) if (k >> 24 && (k >> 8 & 0xff) > at) k -= 12 << 8; for (uint32_t k : kind) put_le(m.plain, k, 4); const uint32_t each = length / corners; put_le(m.plain, (each - 12) * corners, 4);
                for (uint32_t i = 0; i < corners; i++) { const uint8_t* c = p + data + 4 + i * each; m.plain.insert(m.plain.end(), c, c + at); for (int k = 0; k < 4; k++) { float x; std::memcpy(&x, c + at + 4 * k, 4); m.plain.push_back(uint8_t(std::clamp(x, 0.f, 1.f) * 255 + 0.5f)); } m.plain.insert(m.plain.end(), c + at + 16, c + each); } while (m.plain.size() % 4) m.plain.push_back(0); }
            else { for (uint32_t k : kind) put_le(m.plain, k, 4); m.plain.insert(m.plain.end(), p + data, p + r.at); } }
        else {
            skip_list(r, 1); m.open = r.le<uint32_t>() != 0; const size_t kinds = r.at - open; skip_list(r, 4); skip_list(r, 1); m.plain.assign(p + open, p + r.at);
            if (layout == 2018) for (size_t i = kinds + 4; i + 4 <= kinds + 4 + 4 * size_t(Reader{p, n, open + kinds}.le<uint32_t>()); i += 4) if (m.plain[i + 3] && m.plain[i + 2] > 1) { if (m.plain[i + 2] == 2) m.plain[i + 3] = 4; else m.plain[i + 2]--; } }   // colours were a form of their own, so the numbers behind it were one higher
        const size_t from = r.at; auto numbers = [&](bool real) { const uint32_t k = r.le<uint32_t>(); if (real) r.skip(8); skip_list(r, 1); r.skip(1); r.align(); return k; };
        const uint32_t corners = numbers(true); numbers(true); numbers(true); numbers(true); for (int i = 0; i < 3; i++) numbers(false); m.colours = r.at - from; numbers(true); numbers(false); const uint32_t triangles = numbers(false); r.skip(4);
        if (m.open ? corners || triangles : !corners || corners % 3 || !triangles) return false; m.packed.assign(p + from, p + r.at); r.need(24); m.box.assign(p + r.at, p + r.at + 24); r.skip(24); m.usage = r.le<uint32_t>();
        if (layout == 6000) r.skip(4); skip_list(r, 1); skip_list(r, 1); if (layout >= 2018) { r.skip(8); m.from = layout >= 2020 ? r.le<uint64_t>() : r.le<uint32_t>(); m.bytes = r.le<uint32_t>(); m.outside = r.text(); if (m.outside.empty() == (m.bytes != 0)) return false; }
        return r.at <= n + 3 && r.at + 4 > n;
    } catch (const std::runtime_error&) { return false; }
}
std::string small(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
}  // namespace

namespace {
Bytes write_mesh(const MeshParts& m) {
    Bytes o; put_le(o, m.name.size(), 4); o.insert(o.end(), m.name.begin(), m.name.end()); while (o.size() % 4) o.push_back(0);
    put_le(o, m.count, 4); o.insert(o.end(), m.pieces.begin(), m.pieces.end()); for (int i = 0; i < 4; i++) put_le(o, 0, 4); if (m.bones.empty()) for (int i = 0; i < 5; i++) put_le(o, 0, 4); else o.insert(o.end(), m.bones.begin(), m.bones.end());   // no shapes; bones
    put_le(o, m.switches, 4); put_le(o, m.wide, 4); o.insert(o.end(), m.plain.begin(), m.plain.end());   // how it is packed and kept
    o.insert(o.end(), m.packed.begin(), m.packed.end()); o.insert(o.end(), m.box.begin(), m.box.end()); put_le(o, m.usage, 4); put_le(o, 30, 4); put_le(o, 0, 4); put_le(o, 0, 4);
    put_le(o, 0x3f800000, 4); put_le(o, 0x3f800000, 4); for (int i = 0; i < 4; i++) put_le(o, 0, 4); return o;
}
Bytes finish_mesh(MeshParts& m, const FindBytes& other) {   // with what is kept outside put into it
    if (m.bytes) { const Bytes b = other ? other(m.outside, m.from, m.bytes) : Bytes(); if (b.size() != m.bytes || m.plain.size() < 4 || std::any_of(m.plain.end() - 4, m.plain.end(), [](uint8_t x) { return x != 0; })) return {}; m.plain.resize(m.plain.size() - 4); put_le(m.plain, b.size(), 4); m.plain.insert(m.plain.end(), b.begin(), b.end()); while (m.plain.size() % 4) m.plain.push_back(0); }
    return write_mesh(m);
}
}  // namespace
Bytes convert_mesh(const uint8_t* p, size_t n, const FindBytes& other, Bytes& place) {
    MeshParts m; Bytes b; if (!mesh_parts(p, n, 2020, m, &b) && !mesh_parts(p, n, 2019, m, &b) && !mesh_parts(p, n, 2018, m, &b)) return {}; float f[16]; std::memcpy(f, b.data(), sizeof f); for (int i = 0; i < 12; i++) if (i % 4 != 3 && std::fabs(f[i] - (i % 5 ? 0.0f : 1.0f)) > 0.01f) return {};   // turned or sized otherwise than its bone
    const float now[10] = {0, 0, 0, 1, f[3], f[7], f[11], 1, 1, 1}; place.assign(reinterpret_cast<const uint8_t*>(now), reinterpret_cast<const uint8_t*>(now) + sizeof now); return finish_mesh(m, other); }
Bytes convert_mesh(const uint8_t* p, size_t n, const FindBytes& other) {
    MeshParts m; if (!mesh_parts(p, n, 6000, m) && !mesh_parts(p, n, 2020, m) && !mesh_parts(p, n, 2019, m) && !mesh_parts(p, n, 2018, m) && !mesh_parts(p, n, 5, m)) return {}; return finish_mesh(m, other); }
bool repeat_places(Bytes& mesh) {
    MeshParts m; if (!mesh_parts(mesh.data(), mesh.size(), 6000, m) || !m.open) return false; Reader r{m.plain.data(), m.plain.size()}; skip_list(r, 1); r.skip(4); if (r.le<uint32_t>() != 14) return false; r.need(56); uint8_t* k = m.plain.data() + r.at; if (!(k[4 * 4 + 3] & 15)) return false;
    for (int i : {5, 6}) std::memcpy(k + 4 * i, k + 4 * 4, 4); mesh = write_mesh(m); return true;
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
Matrix Matrix::operator*(const Matrix& b) const {
    Matrix o; for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) { float v = c == 3 ? m[r * 4 + 3] : 0; for (int k = 0; k < 3; k++) v += m[r * 4 + k] * b.m[k * 4 + c]; o.m[r * 4 + c] = v; } return o;
}
Matrix Matrix::inverse() const {
    auto a = [&](int r, int c) { return double(m[r * 4 + c]); }; auto minor = [&](int r, int c) { const int r1 = (r + 1) % 3, r2 = (r + 2) % 3, c1 = (c + 1) % 3, c2 = (c + 2) % 3; return a(r1, c1) * a(r2, c2) - a(r1, c2) * a(r2, c1); };
    const double d = a(0, 0) * minor(0, 0) + a(0, 1) * minor(0, 1) + a(0, 2) * minor(0, 2); if (std::abs(d) < 1e-12) return {};
    Matrix o; for (int r = 0; r < 3; r++) { for (int c = 0; c < 3; c++) o.m[r * 4 + c] = float(minor(c, r) / d); o.m[r * 4 + 3] = -(o.m[r * 4] * m[3] + o.m[r * 4 + 1] * m[7] + o.m[r * 4 + 2] * m[11]); } return o;
}
namespace {
Matrix matrix_of(const float* q) {   // turned (four numbers), moved, sized
    const float x = q[0], y = q[1], z = q[2], w = q[3]; const float t[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)};
    Matrix o; for (int r = 0; r < 3; r++) { for (int c = 0; c < 3; c++) o.m[r * 4 + c] = t[r * 3 + c] * q[7 + c]; o.m[r * 4 + 3] = q[4 + r]; } return o;
}
float half(uint16_t h) { const int e = h >> 10 & 31, m = h & 1023; const float v = e == 0 ? std::ldexp(float(m), -24) : e == 31 ? 0.0f : std::ldexp(float(m + 1024), e - 25); return h & 0x8000 ? -v : v; }
}  // namespace

bool read_shape(const Bytes& mesh, Shape& out, bool any) {
    out = {}; MeshParts m; if (!mesh_parts(mesh.data(), mesh.size(), 6000, m)) return false;
    try {
        std::vector<uint32_t> index;
        if (m.open) {
            Reader r{m.plain.data(), m.plain.size()}; const uint32_t held = r.le<uint32_t>(); r.need(held); const uint8_t* tri = r.p + r.at; r.skip(held); r.align(); const uint32_t n = r.le<uint32_t>(); if (r.le<uint32_t>() != 14) return false; const uint8_t* k = r.p + r.at; r.skip(56); const uint32_t bytes = r.le<uint32_t>(); r.need(bytes); const uint8_t* d = r.p + r.at;
            if (!n || bytes % n || k[0] || k[2] > 1 || (k[3] & 15) < 3) return false; const bool painted = !k[12] && k[14] == 2 && (k[15] & 15) == 4, mapped = !k[16] && k[18] <= 1 && (k[19] & 15) >= 2; if (!painted && (!any || (k[15] & 15))) return false; const size_t each = bytes / n; if (k[1] + (k[2] ? 6u : 12u) > each || (painted && k[13] + 4u > each) || (mapped && k[17] + (k[18] ? 4u : 8u) > each)) return false;
            out.places.resize(size_t(n) * 3); out.colours.resize(n, 0xffffffffu); if (mapped) out.picture.resize(size_t(n) * 2); for (size_t i = 0; i < n; i++) { if (!k[2]) std::memcpy(&out.places[i * 3], d + i * each + k[1], 12); else for (size_t c = 0; c < 3; c++) out.places[i * 3 + c] = half(uint16_t(d[i * each + k[1] + c * 2] | d[i * each + k[1] + c * 2 + 1] << 8)); if (painted) std::memcpy(&out.colours[i], d + i * each + k[13], 4);
                if (mapped) for (size_t c = 0; c < 2; c++) { const uint8_t* q = d + i * each + k[17]; if (k[18]) out.picture[i * 2 + c] = half(uint16_t(q[c * 2] | q[c * 2 + 1] << 8)); else std::memcpy(&out.picture[i * 2 + c], q + c * 4, 4); } }
            Reader s{m.pieces.data(), m.pieces.size()}; const uint32_t wide = m.wide ? 4 : 2; for (uint32_t i = 0; i < m.count; i++) { const uint32_t from = s.le<uint32_t>(), count = s.le<uint32_t>(), kind = s.le<uint32_t>(), base = s.le<uint32_t>(); s.skip(32); if (kind || uint64_t(from) + uint64_t(count) * wide > held) return false;
                for (uint32_t c = 0; c < count; c++) { uint32_t v = 0; std::memcpy(&v, tri + from + c * wide, wide); index.push_back(v + base); } }
        } else {
            Reader r{m.packed.data(), m.packed.size()};
            auto list = [&](bool real, std::vector<float>* f, std::vector<uint32_t>* u) { const uint32_t n = r.le<uint32_t>(); float range = 0, start = 0; if (real) { range = r.le<float>(); start = r.le<float>(); } const uint32_t bytes = r.le<uint32_t>(); r.need(bytes); const uint8_t* d = r.p + r.at; r.skip(bytes); r.align(); const uint32_t bits = r.le<uint8_t>(); r.align();
                if ((!f && !u) || !n) return; if (bits > 32 || uint64_t(n) * bits > uint64_t(bytes) * 8) throw std::runtime_error("packed numbers"); const double most = bits ? double((uint64_t(1) << bits) - 1) : 1;
                for (uint64_t i = 0; i < n; i++) { uint64_t v = 0; for (uint32_t b = 0; b < bits; b++) { const uint64_t at = i * bits + b; v |= uint64_t(d[at / 8] >> (at % 8) & 1) << b; } if (f) f->push_back(float(double(v) / most * range + start)); else u->push_back(uint32_t(v)); } };
            std::vector<float> colour, laid; list(true, &out.places, nullptr); list(true, &laid, nullptr); for (int i = 0; i < 2; i++) list(true, nullptr, nullptr); for (int i = 0; i < 3; i++) list(false, nullptr, nullptr); list(true, &colour, nullptr); list(false, nullptr, nullptr); list(false, nullptr, &index);
            const size_t n = out.places.size() / 3; if (any && colour.empty()) colour.assign(n * 4, 1.0f); if (const uint32_t how = r.le<uint32_t>(); laid.size() >= n * 2) { const size_t each = how & 4 ? (how & 3) + 1 : 2; if (each >= 2 && laid.size() >= n * each) for (size_t i = 0; i < n; i++) out.picture.insert(out.picture.end(), {laid[i * each], laid[i * each + 1]}); }
            if (colour.size() != n * 4) return false; for (size_t i = 0; i < colour.size(); i += 4) { uint32_t v = 0; for (int c = 0; c < 4; c++) v |= uint32_t(std::clamp(int(colour[i + size_t(c)] * 255 + 0.5f), 0, 255)) << (8 * c); out.colours.push_back(v); }
        }
        for (uint32_t i : index) if (i >= out.colours.size()) return false; if (index.size() % 3) return false; out.corners = std::move(index); return !out.corners.empty();
    } catch (const std::runtime_error&) { return false; }
}
std::vector<Shape> read_layers(const Bytes& mesh) {
    Shape all; MeshParts m; if (!read_shape(mesh, all, true) || !mesh_parts(mesh.data(), mesh.size(), 6000, m)) return {}; std::vector<Shape> out; Reader r{m.pieces.data(), m.pieces.size()}; size_t from = 0;
    for (uint32_t i = 0; i < m.count; i++) {
        r.skip(4); const size_t count = r.le<uint32_t>(); r.skip(40); if (from + count > all.corners.size()) return {}; Shape s; std::map<uint32_t, uint32_t> place;
        for (size_t c = from; c < from + count; c++) { const uint32_t v = all.corners[c]; const auto [at, fresh] = place.emplace(v, uint32_t(s.colours.size())); s.corners.push_back(at->second); if (!fresh) continue; s.colours.push_back(all.colours[v]); s.places.insert(s.places.end(), &all.places[v * 3], &all.places[v * 3] + 3); if (!all.picture.empty()) s.picture.insert(s.picture.end(), &all.picture[v * 2], &all.picture[v * 2] + 2); }
        from += count; out.push_back(std::move(s)); }
    return out;
}
void add_shape(Shape& to, const Shape& s, const Matrix& w) {
    if (!s.picture.empty() || !to.picture.empty()) { to.picture.resize(to.colours.size() * 2); to.picture.insert(to.picture.end(), s.picture.begin(), s.picture.end()); to.picture.resize((to.colours.size() + s.colours.size()) * 2); }
    const uint32_t first = uint32_t(to.colours.size()); const float* m = w.m; for (size_t i = 0; i < s.places.size(); i += 3) { const float x = s.places[i], y = s.places[i + 1], z = s.places[i + 2]; for (int r = 0; r < 3; r++) to.places.push_back(m[r * 4] * x + m[r * 4 + 1] * y + m[r * 4 + 2] * z + m[r * 4 + 3]); }
    to.colours.insert(to.colours.end(), s.colours.begin(), s.colours.end()); const bool turned = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]) < 0;   // mirrored: the triangles would show their backs
    for (size_t i = 0; i < s.corners.size(); i += 3) { to.corners.push_back(first + s.corners[i]); to.corners.push_back(first + s.corners[i + (turned ? 2 : 1)]); to.corners.push_back(first + s.corners[i + (turned ? 1 : 2)]); }
}
Bytes make_mesh(const std::string& name, const std::vector<Shape>& layers) {
    Shape s; std::vector<size_t> ends; for (auto& l : layers) { add_shape(s, l, Matrix()); ends.push_back(s.corners.size()); }
    float low[3], high[3]; for (int c = 0; c < 3; c++) { low[c] = high[c] = s.places.empty() ? 0 : s.places[size_t(c)]; } for (size_t i = 0; i < s.places.size(); i++) { low[i % 3] = std::min(low[i % 3], s.places[i]); high[i % 3] = std::max(high[i % 3], s.places[i]); }
    auto real = [](Bytes& o, float v) { uint32_t b; std::memcpy(&b, &v, 4); put_le(o, b, 4); }; Bytes box; for (int c = 0; c < 3; c++) real(box, (low[c] + high[c]) / 2); for (int c = 0; c < 3; c++) real(box, (high[c] - low[c]) / 2);
    const bool mapped = !s.picture.empty(); const uint32_t n = uint32_t(s.colours.size()); const int wide = n > 65535 ? 4 : 2; MeshParts m; m.name = name; m.count = uint32_t(layers.size());
    for (size_t l = 0, from = 0; l < ends.size(); from = ends[l++]) { put_le(m.pieces, from * size_t(wide), 4); put_le(m.pieces, ends[l] - from, 4); for (int i = 0; i < 3; i++) put_le(m.pieces, 0, 4); put_le(m.pieces, n, 4); m.pieces.insert(m.pieces.end(), box.begin(), box.end()); }
    put_le(m.plain, s.corners.size() * size_t(wide), 4); for (uint32_t i : s.corners) put_le(m.plain, i, wide); while (m.plain.size() % 4) m.plain.push_back(0);
    put_le(m.plain, n, 4); put_le(m.plain, 14, 4); for (int k = 0; k < 14; k++) put_le(m.plain, k == 0 ? 0x03000000u : k == 3 ? 0x04020c00u : k == 4 && mapped ? 0x02001000u : 0, 4); put_le(m.plain, size_t(n) * (mapped ? 24 : 16), 4); for (size_t i = 0; i < n; i++) { for (size_t c = 0; c < 3; c++) real(m.plain, s.places[i * 3 + c]); put_le(m.plain, s.colours[i], 4); if (mapped) { real(m.plain, s.picture[i * 2]); real(m.plain, s.picture[i * 2 + 1]); } }
    m.packed.assign(164, 0); m.box = box; m.wide = wide == 4; return write_mesh(m);
}

bool read_bent(const uint8_t* p, size_t n, const FindBytes& other, Shape& out, Bend& bend) {
    out = {}; bend = {}; try {
        Reader r{p, n}; r.text(); const uint32_t layers = r.le<uint32_t>(); if (!layers || layers > 64) return false; r.skip(48 * layers); for (int i = 0; i < 4; i++) if (r.le<uint32_t>()) return false; const size_t from = r.at;   // its bones are taken out, and what is left is read like any other
        const uint32_t bones = r.le<uint32_t>(); if (!bones || bones > 200) return false; r.skip(64 * bones); if (r.le<uint32_t>() != bones) return false; r.skip(4 * bones + 4); if (r.le<uint32_t>() != bones) return false; r.skip(24 * bones); if (r.le<uint32_t>()) return false; bend.bones.assign(p + from, p + r.at);
        Bytes plain(p, p + from); plain.insert(plain.end(), 20, 0); plain.insert(plain.end(), p + r.at, p + n); MeshParts m; if ((!mesh_parts(plain.data(), plain.size(), 6000, m) && !mesh_parts(plain.data(), plain.size(), 2020, m)) || !m.open) return false; const Bytes whole = finish_mesh(m, other); if (whole.empty() || !mesh_parts(whole.data(), whole.size(), 6000, m)) return false; bend.switches = m.switches;
        Reader v{m.plain.data(), m.plain.size()}; const uint32_t held = v.le<uint32_t>(); v.need(held); const uint8_t* tri = v.p + v.at; v.skip(held); v.align(); const uint32_t points = v.le<uint32_t>(); if (v.le<uint32_t>() != 14) return false; const uint8_t* k = v.p + v.at; v.skip(56); const uint32_t bytes = v.le<uint32_t>(); v.need(bytes); const uint8_t* d = v.p + v.at;
        static const int sizes[12] = {4, 2, 1, 1, 2, 2, 1, 1, 2, 2, 4, 4}; size_t each[4] = {}, start[4] = {}; for (int i = 0; i < 14; i++) if (const int many = k[4 * i + 3] & 15) { if (k[4 * i] > 3 || k[4 * i + 2] > 11) return false; each[k[4 * i]] = std::max(each[k[4 * i]], k[4 * i + 1] + size_t(many * sizes[k[4 * i + 2]])); } size_t end = 0; for (int s = 0; s < 4; s++) { start[s] = end = (end + 15) / 16 * 16; end += each[s] * points; }   // several rows of data, one behind the other
        auto kind = [&](int i, int format, int many) { return (k[4 * i + 3] & 15) == many && k[4 * i + 2] == format; }; auto at = [&](int i, size_t point) { return d + start[k[4 * i]] + point * each[k[4 * i]] + k[4 * i + 1]; };
        if (!points || end > bytes || !kind(0, 0, 3) || (!kind(4, 0, 2) && !kind(4, 1, 2)) || !kind(12, 0, 2) || !kind(13, 10, 2)) return false; out.places.resize(size_t(points) * 3); out.colours.resize(points, 0xffffffffu); out.picture.resize(size_t(points) * 2); bend.share.resize(size_t(points) * 2); bend.which.resize(size_t(points) * 2);
        for (size_t i = 0; i < points; i++) { std::memcpy(&out.places[i * 3], at(0, i), 12); if (kind(4, 0, 2)) std::memcpy(&out.picture[i * 2], at(4, i), 8); else for (size_t c = 0; c < 2; c++) out.picture[i * 2 + c] = half(uint16_t(at(4, i)[c * 2] | at(4, i)[c * 2 + 1] << 8)); std::memcpy(&bend.share[i * 2], at(12, i), 8); std::memcpy(&bend.which[i * 2], at(13, i), 8); if (kind(3, 2, 4)) std::memcpy(&out.colours[i], at(3, i), 4); if (bend.which[i * 2] >= bones || bend.which[i * 2 + 1] >= bones) return false; }
        Reader s{m.pieces.data(), m.pieces.size()}; const uint32_t wide = m.wide ? 4 : 2; for (uint32_t i = 0; i < m.count; i++) { const uint32_t first = s.le<uint32_t>(), count = s.le<uint32_t>(), type = s.le<uint32_t>(), base = s.le<uint32_t>(); s.skip(32); if (type || count % 3 || uint64_t(first) + uint64_t(count) * wide > held) return false; for (uint32_t c = 0; c < count; c++) { uint32_t x = 0; std::memcpy(&x, tri + first + c * wide, wide); if (x + base >= points) return false; out.corners.push_back(x + base); } }
        return !out.corners.empty();
    } catch (const std::runtime_error&) { return false; }
}
Bytes make_bent(const std::string& name, const std::vector<Shape>& layers, const Bend& bend) {
    const Bytes plain = make_mesh(name, layers); MeshParts m; if (!mesh_parts(plain.data(), plain.size(), 6000, m)) return {}; Shape s; for (auto& l : layers) add_shape(s, l, Matrix()); const size_t n = s.colours.size(); if (s.picture.size() != n * 2 || bend.share.size() != n * 2 || bend.which.size() != n * 2) return {};
    Reader r{m.plain.data(), m.plain.size()}; skip_list(r, 1); m.plain.resize(r.at); put_le(m.plain, n, 4); put_le(m.plain, 14, 4); for (int k = 0; k < 14; k++) put_le(m.plain, k == 0 ? 0x03000000u : k == 3 ? 0x04020001u : k == 4 ? 0x02000401u : k == 12 ? 0x02000002u : k == 13 ? 0x020a0802u : 0, 4);   // three rows: places; colours and the picture; bones
    Bytes d; auto add = [&](const void* x, size_t size) { const auto* b = static_cast<const uint8_t*>(x); d.insert(d.end(), b, b + size); }; add(s.places.data(), n * 12); while (d.size() % 16) d.push_back(0); for (size_t i = 0; i < n; i++) { add(&s.colours[i], 4); add(&s.picture[i * 2], 8); } while (d.size() % 16) d.push_back(0); for (size_t i = 0; i < n; i++) { add(&bend.share[i * 2], 8); add(&bend.which[i * 2], 8); }
    put_le(m.plain, d.size(), 4); m.plain.insert(m.plain.end(), d.begin(), d.end()); while (m.plain.size() % 4) m.plain.push_back(0); m.bones = bend.bones; m.switches = bend.switches; return write_mesh(m);
}

std::map<std::string, std::vector<Part>> prefabs(const Bytes& file, const UnityFile& f, const std::function<bool(const std::string&)>& wanted) {
    struct Thing { std::string name; uint64_t active = 0; bool on = true; Ref mesh, material; uint64_t painted = 0; int64_t bent = 0; }; struct Place { int64_t thing = 0, in = 0; std::vector<int64_t> parts; Matrix at; };
    std::map<int64_t, Thing> things; std::map<int64_t, Place> places; std::set<int64_t> materials; for (auto& o : f.objects) if (o.type == 21) materials.insert(o.id);
    for (auto& o : f.objects) try {
        Reader r{file.data() + o.start, o.size};
        if (o.type == 1) {   // its components, a layer, the name, a tag, whether it is on
            const uint32_t n = r.le<uint32_t>(); r.need(size_t(n) * 12); r.at += size_t(n) * (f.old ? 16 : 12); r.skip(4); Thing& t = things[o.id]; t.name = small(r.text()); r.skip(2); t.active = o.start + r.at; t.on = r.le<uint8_t>() != 0;
        } else if (o.type == 4) {   // whose, turned, moved, sized, what is in it, what it is in
            r.skip(4); Place p; p.thing = r.le<int64_t>(); float q[10]; for (float& x : q) x = r.le<float>(); p.at = matrix_of(q); const uint32_t n = r.le<uint32_t>(); r.need(size_t(n) * 12); for (uint32_t i = 0; i < n; i++) { r.skip(4); p.parts.push_back(r.le<int64_t>()); } r.skip(4); p.in = r.le<int64_t>(); places[o.id] = std::move(p); }
    } catch (const std::runtime_error&) {}
    for (auto& o : f.objects) if (o.type == 23) {   // MeshRenderer: its first material, which every version has somewhere else
        for (const size_t at : {f.old ? size_t(56) : size_t(72), size_t(68), size_t(64), size_t(60), size_t(56)}) try {
            Reader r{file.data() + o.start, o.size}; r.skip(4); const auto t = things.find(r.le<int64_t>()); if (t == things.end()) break; r.at = at; const uint32_t n = r.le<uint32_t>(); const int32_t where = r.le<int32_t>(); const int64_t id = r.le<int64_t>();
            if (!n || n > 8 || !id || where < 0 || size_t(where) > f.others.size() || (!where && !materials.count(id))) continue; t->second.material = {where ? f.others[size_t(where) - 1] : "", id}; t->second.painted = where ? 0 : o.start + at + 8; break; } catch (const std::runtime_error&) {}
    } else if (o.type == 137) { if (o.size > 12) if (const auto t = things.find(Reader{file.data() + o.start + 4, 8}.le<int64_t>()); t != things.end()) t->second.bent = o.id;
    } else if (o.type == 33) try {   // MeshFilter: whose, and which mesh
        Reader r{file.data() + o.start, o.size}; if (r.le<int32_t>()) continue; const auto t = things.find(r.le<int64_t>()); const int32_t where = r.le<int32_t>(); const int64_t id = r.le<int64_t>(); if (t == things.end() || !id || where < 0 || size_t(where) > f.others.size()) continue;
        t->second.mesh = {where ? f.others[size_t(where) - 1] : "", id}; } catch (const std::runtime_error&) {}
    std::map<std::string, std::vector<Part>> out;
    for (auto& [id, p] : places) if (!p.in) if (const auto t = things.find(p.thing); t != things.end() && wanted(t->second.name)) {
        std::vector<Part> parts; std::function<void(int64_t, const std::string&, const Matrix&, int)> walk = [&](int64_t at, const std::string& path, const Matrix& in, int deep) {
            const auto q = places.find(at); if (q == places.end() || deep > 40) return; const auto x = things.find(q->second.thing); if (x == things.end()) return;
            const Matrix here = deep ? in * q->second.at : Matrix(); parts.push_back({path, q->second.thing, x->second.active, x->second.on, x->second.mesh, x->second.material, x->second.painted, here, x->second.bent}); std::map<std::string, int> seen;
            for (int64_t c : q->second.parts) { const auto cp = places.find(c); const auto ct = cp == places.end() ? things.end() : things.find(cp->second.thing); if (ct == things.end()) continue; const int n = seen[ct->second.name]++;
                walk(c, path + "/" + ct->second.name + (n ? "#" + std::to_string(n) : ""), here, deep + 1); } };
        walk(id, "", Matrix(), 0); std::string name = t->second.name; for (int n = 2; out.count(name); n++) name = t->second.name + "~" + std::to_string(n); out[name] = std::move(parts); }
    return out;
}

MeshLook mesh_look(const Bytes& mesh) {
    MeshLook l; if (mesh.empty()) return l; std::map<int, double> bins; double n = 0;
    mesh_share(mesh, [&](int r, int g, int b) { bins[(std::clamp(r, 0, 255) >> 5) << 6 | (std::clamp(g, 0, 255) >> 5) << 3 | (std::clamp(b, 0, 255) >> 5)]++; n++; return false; }); for (auto& [k, v] : bins) l.colours[k] = v / n;
    MeshParts m; if (mesh_parts(mesh.data(), mesh.size(), 6000, m)) std::memcpy(l.box, m.box.data(), sizeof l.box); return l;
}
double colour_difference(const MeshLook& a, const MeshLook& b) {   // neighbouring shades count as nearly the same
    auto blur = [](const MeshLook& l) { std::map<int, double> o; for (auto& [k, v] : l.colours) for (int d = -1; d <= 1; d++) for (int s : {6, 3, 0}) { const int c = (k >> s & 7) + d; if (c >= 0 && c < 8) o[(k & ~(7 << s)) | c << s] += v / 9; } return o; };
    auto x = blur(a), y = blur(b); double d = 0; for (auto& [k, v] : x) d += std::abs(v - (y.count(k) ? y[k] : 0)); for (auto& [k, v] : y) if (!x.count(k)) d += v; return d / 2;
}

bool read_clip(const uint8_t* p, size_t n, const FindBytes& other, Clip& c) {
    try { Reader r{p, n}; r.text(); r.skip(20); r.skip(4); r.align(); r.skip(4); r.skip(3); r.align(); const std::string from = r.text(); const uint64_t at = r.le<uint64_t>(), size = r.le<uint64_t>(); r.skip(4); if (r.at != n || !size || size > (64u << 20)) return false;
        c.object.assign(p, p + n); c.sound = other(from, at, size); return c.sound.size() == size; } catch (const std::runtime_error&) { return false; }
}
namespace {
std::vector<std::pair<size_t, std::string>> music_at(const uint8_t* p, size_t n) {   // where the texts with a folder in them are
    std::vector<std::pair<size_t, std::string>> out; for (size_t i = 0; i + 8 <= n; i += 4) { uint32_t k; std::memcpy(&k, p + i, 4); if (k < 10 || k > 200 || k > n - i - 4) continue; const std::string s(reinterpret_cast<const char*>(p + i + 4), k);
        if (s.find('/') == std::string::npos || std::any_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c > 126; })) continue; out.push_back({i, s}); i += (k + 3) / 4 * 4; } return out;
}
Bytes clip_object(const Clip& c, uint64_t at) {   // the same with the place its recording has now
    Reader r{c.object.data(), c.object.size()}; r.text(); r.skip(24); r.align(); r.skip(7); r.align(); Bytes o(c.object.begin(), c.object.begin() + std::ptrdiff_t(r.at)); put_le(o, kSoundFile.size(), 4); o.insert(o.end(), kSoundFile.begin(), kSoundFile.end()); while (o.size() % 4) o.push_back(0);
    put_le(o, at, 8); put_le(o, c.sound.size(), 8); r.text(); r.skip(16); o.insert(o.end(), c.object.begin() + std::ptrdiff_t(r.at), c.object.end()); return o;
}
}  // namespace
std::vector<std::string> music_paths(const uint8_t* p, size_t n) { std::vector<std::string> o; for (auto& [at, s] : music_at(p, n)) o.push_back(s); return o; }
Bytes with_music(const uint8_t* p, size_t n, const std::vector<std::string>& paths) {
    Bytes o; size_t done = 0, i = 0; const auto now = music_at(p, n); if (now.empty() || paths.empty()) return o;
    for (auto& [at, s] : now) { const std::string& w = paths[std::min(i++, paths.size() - 1)]; o.insert(o.end(), p + done, p + at); put_le(o, w.size(), 4); o.insert(o.end(), w.begin(), w.end()); while (o.size() % 4) o.push_back(0); done = at + 4 + (s.size() + 3) / 4 * 4; }
    o.insert(o.end(), p + done, p + n); return o;
}

std::string texture_name(const uint8_t* p, size_t n) { try { Reader r{p, n}; return r.text(); } catch (const std::runtime_error&) { return {}; } }

bool read_texture(const uint8_t* p, size_t n, const FindBytes& other, Texture& t) {
    Fields x; const int layout = layout_of(p, n, x); if (!layout) return false;
    t = {texture_name(p, n), x.w, x.h, x.f, x.m, {}}; if (x.data_size) { t.data.assign(p + x.data_at, p + x.data_at + x.data_size); return true; }
    Reader r{p, n, x.stream_offset}; const uint64_t off = layout < 2020 ? r.le<uint32_t>() : r.le<uint64_t>(); const uint32_t size = r.le<uint32_t>(); t.data = other(x.stream_file, off, size); return t.data.size() == size && size;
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
void DataFile::place(const std::string& name, const Bytes& data) {
    while ((total_ + tail_.size()) % 16) tail_.push_back(0); const Node n{total_ + tail_.size(), data.size(), 4, name}; tail_.insert(tail_.end(), data.begin(), data.end());
    for (auto& o : nodes_) if (o.name == name) { const uint32_t flags = o.flags; o = n; o.flags = flags; return; } nodes_.push_back(n);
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

namespace {
// Adds a reference to another file (if there is one) and swaps one object, which makes everything move.
Bytes with_reference(const Bytes& file, const std::string& other, int64_t id, const Bytes& object) {
    Reader r{file.data(), file.size()}; r.skip(8); if (r.be<uint32_t>() != 22) throw std::runtime_error("the game's data is laid out differently than expected"); const UnityFile f = read_unity_file(file.data(), file.size());
    r.at = 48; r.zero(); r.skip(5); const uint32_t kinds = r.le<uint32_t>(); for (uint32_t i = 0; i < kinds; i++) { const int c = r.le<int32_t>(); r.skip(3); if (c == 114) r.skip(16); r.skip(16); }
    const uint32_t count = r.le<uint32_t>(); r.align(); r.skip(size_t(count) * 24); for (uint32_t n = r.le<uint32_t>(); n--;) { r.skip(4); r.align(); r.skip(8); }
    const size_t list = r.at; const uint32_t others = r.le<uint32_t>(); for (uint32_t i = 0; i < others; i++) { r.zero(); r.skip(20); r.zero(); }
    Bytes head(file.begin(), file.begin() + std::ptrdiff_t(r.at)), rest(file.begin() + std::ptrdiff_t(r.at), file.begin() + std::ptrdiff_t(48 + size_t(file[20]) * 16777216 + size_t(file[21]) * 65536 + size_t(file[22]) * 256 + file[23]));
    if (!other.empty()) { head[list] = uint8_t(others + 1); head[list + 1] = uint8_t((others + 1) >> 8); head.push_back(0); head.insert(head.end(), 20, 0); put_text(head, other); } head.insert(head.end(), rest.begin(), rest.end()); const size_t info = head.size() - 48; while (head.size() % 16) head.push_back(0);
    Bytes data(file.begin() + std::ptrdiff_t(f.data), file.end()); while (data.size() % 16) data.push_back(0); const UnityObject* o = nullptr; for (auto& x : f.objects) if (x.id == id) o = &x; if (!o) throw std::runtime_error("the game's data is laid out differently than expected");
    Bytes e; put_le(e, data.size(), 8); put_le(e, object.size(), 4); std::copy(e.begin(), e.end(), head.begin() + std::ptrdiff_t(o->entry)); data.insert(data.end(), object.begin(), object.end());
    Bytes sizes; put_be(sizes, info, 4); put_be(sizes, head.size() + data.size(), 8); put_be(sizes, head.size(), 8); std::copy(sizes.begin(), sizes.end(), head.begin() + 20); head.insert(head.end(), data.begin(), data.end()); return head;
}
// The start of a file with more objects in its list. `start`: where each of them is, counted from where the objects begin now. The objects then begin `later` bytes further on, which is what the
// list takes up; what was in that place has to have moved away.
Bytes longer_list(const Bytes& was, const UnityFile& old, const std::vector<ScriptKind>& kinds, const std::vector<Changes::Fresh>& fresh, const std::vector<uint64_t>& start, uint64_t& later) {
    Bytes head = was; UnityFile f = old; uint32_t first_kind = 0; if (!kinds.empty()) {   // more kinds of scripts: at the end of the list of kinds, and at the end of the list of scripts, which comes after the objects
        Reader r{was.data(), was.size(), 48}; r.zero(); r.skip(5); const size_t number = r.at; first_kind = r.le<uint32_t>(); for (uint32_t i = 0; i < first_kind; i++) { const int c = r.le<int32_t>(); r.skip(3); if (c == 114) r.skip(16); r.skip(16); } const size_t end = r.at; const uint32_t count = r.le<uint32_t>(); r.align(); const size_t list = r.at; r.skip(size_t(count) * 24);
        const size_t scripts = r.at; const uint32_t have = r.le<uint32_t>(); r.skip(size_t(have) * 12); const size_t info = 48 + (size_t(was[20]) << 24 | size_t(was[21]) << 16 | size_t(was[22]) << 8 | was[23]); if (r.at > info) throw std::runtime_error("the game's data is laid out differently than expected");
        Bytes o(was.begin(), was.begin() + std::ptrdiff_t(end)), n; put_le(n, first_kind + kinds.size(), 4); std::copy(n.begin(), n.end(), o.begin() + std::ptrdiff_t(number)); for (size_t i = 0; i < kinds.size(); i++) { put_le(o, 114, 4); o.push_back(0); put_le(o, have + i, 2); o.insert(o.end(), kinds[i].id.begin(), kinds[i].id.end()); o.insert(o.end(), kinds[i].hash.begin(), kinds[i].hash.end()); }
        put_le(o, count, 4); while (o.size() % 4) o.push_back(0); const size_t moved = o.size(); o.insert(o.end(), was.begin() + std::ptrdiff_t(list), was.begin() + std::ptrdiff_t(scripts)); put_le(o, have + kinds.size(), 4); o.insert(o.end(), was.begin() + std::ptrdiff_t(scripts + 4), was.begin() + std::ptrdiff_t(r.at)); for (auto& k : kinds) { put_le(o, uint32_t(k.file), 4); put_le(o, uint64_t(k.script), 8); }
        o.insert(o.end(), was.begin() + std::ptrdiff_t(r.at), was.begin() + std::ptrdiff_t(info)); n.clear(); put_be(n, o.size() - 48, 4); std::copy(n.begin(), n.end(), o.begin() + 20); for (auto& x : f.objects) x.entry += moved - list; head = std::move(o); }
    if (f.objects.empty()) throw std::runtime_error("the game's data is laid out differently than expected"); size_t first = head.size(), last = 0; std::map<int64_t, size_t> entry; for (auto& o : f.objects) { first = std::min<size_t>(first, o.entry); last = std::max<size_t>(last, o.entry); entry[o.id] = o.entry; }
    first -= 8; last += 16; const size_t info = size_t(head[20]) << 24 | size_t(head[21]) << 16 | size_t(head[22]) << 8 | head[23], count = (last - first) / 24; size_t number = 0; for (size_t gap = 0; gap < 4 && !number; gap++) { Reader n{head.data(), head.size(), first - 4 - gap}; if (n.le<uint32_t>() == count) number = first - 4 - gap; }   // up to three unused bytes behind it
    if (!number || 48 + info > head.size()) throw std::runtime_error("the game's data is laid out differently than expected");
    Bytes o(head.begin(), head.begin() + std::ptrdiff_t(last)); for (size_t i = 0; i < fresh.size(); i++) { uint32_t kind = first_kind + uint32_t(fresh[i].kind); if (fresh[i].kind < 0) { const auto like = entry.find(fresh[i].like); if (like == entry.end()) throw std::runtime_error("the game's data is laid out differently than expected"); Reader k{head.data(), head.size(), like->second + 12}; kind = k.le<uint32_t>(); } put_le(o, uint64_t(fresh[i].id), 8); put_le(o, start[i], 8); put_le(o, fresh[i].object.size(), 4); put_le(o, kind, 4); }
    o.insert(o.end(), head.begin() + std::ptrdiff_t(last), head.begin() + std::ptrdiff_t(48 + info)); const size_t length = o.size() - 48; while (o.size() % 16) o.push_back(0); while (o.size() < f.data) o.push_back(0); later = o.size() - f.data;
    for (size_t at = first; at < first + (count + fresh.size()) * 24; at += 24) { Reader k{o.data(), o.size(), at + 8}; Bytes b; put_le(b, k.le<uint64_t>() - later, 8); std::copy(b.begin(), b.end(), o.begin() + std::ptrdiff_t(at + 8)); }
    Bytes sizes; put_le(sizes, count + fresh.size(), 4); std::copy(sizes.begin(), sizes.end(), o.begin() + std::ptrdiff_t(number)); sizes.clear(); put_be(sizes, length, 4); std::copy(sizes.begin(), sizes.end(), o.begin() + 20); sizes.clear(); put_be(sizes, o.size(), 8); std::copy(sizes.begin(), sizes.end(), o.begin() + 32); return o;
}
// A file with nothing but recordings, numbered from 1. The description of their type is copied from the game.
Bytes clip_file(const Bytes& like, const std::vector<Bytes>& clips) {
    Reader r{like.data(), like.size()}; r.at = 48; const std::string engine = r.zero(); const uint32_t system = r.le<uint32_t>(); r.skip(1); Bytes kind; for (uint32_t n = r.le<uint32_t>(); n--;) { const size_t from = r.at; const int c = r.le<int32_t>(); r.skip(3); if (c == 114) r.skip(16); r.skip(16); if (c == 83) kind.assign(like.begin() + std::ptrdiff_t(from), like.begin() + std::ptrdiff_t(r.at)); }
    if (kind.empty()) throw std::runtime_error("the game's data is laid out differently than expected");
    Bytes o(48, 0), data; put_text(o, engine); put_le(o, system, 4); o.push_back(0); put_le(o, 1, 4); o.insert(o.end(), kind.begin(), kind.end()); put_le(o, clips.size(), 4); while (o.size() % 4) o.push_back(0);
    for (size_t i = 0; i < clips.size(); i++) { while (data.size() % 16) data.push_back(0); put_le(o, i + 1, 8); put_le(o, data.size(), 8); put_le(o, clips[i].size(), 4); put_le(o, 0, 4); data.insert(data.end(), clips[i].begin(), clips[i].end()); }
    put_le(o, 0, 4); put_le(o, 0, 4); put_le(o, 0, 4); o.push_back(0); const size_t info = o.size() - 48; while (o.size() % 16) o.push_back(0);   // no scripts, no other files, nothing referred to
    Bytes h(8, 0); put_be(h, 22, 4); put_be(h, 0, 4); h.insert(h.end(), 4, 0); put_be(h, info, 4); put_be(h, o.size() + data.size(), 8); put_be(h, o.size(), 8); h.insert(h.end(), 8, 0); std::copy(h.begin(), h.end(), o.begin()); o.insert(o.end(), data.begin(), data.end()); return o;
}
}  // namespace

bool change_data(const fs::path& original, const Changes& changes, const fs::path& out, Bytes& sound, std::vector<std::string>& missing, std::string& error) {
    try {
        DataFile d; if (!d.open(original, error)) return false; const std::string main = "resources.assets", stream = "resources.assets.resS", first = "globalgamemanagers", added = "unleashed.assets"; DataFile::Node file{}, side{}, start{};
        for (auto& n : d.nodes()) { if (n.name == main) file = n; if (n.name == stream) side = n; if (n.name == first) start = n; }
        if (!file.size || side.start != file.start + file.size) { error = "the game's data is laid out differently than expected"; return false; }
        std::map<std::string, const Texture*> wanted; for (auto& t : changes.textures) wanted[t.name] = &t;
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
        std::vector<Changes::Fresh> fresh = changes.fresh; std::sort(fresh.begin(), fresh.end(), [](auto& x, auto& y) { return x.id < y.id; });   // the engine finds them by halving
        for (auto& n : fresh) if (!n.picture.data.empty()) {
            Fields x; Bytes& e = n.object; const Texture& t = n.picture; if (!fields(e.data(), e.size(), 6000, x) || x.data_size || x.stream_file != stream) throw std::runtime_error("a new picture does not fit the current game");
            put(e, x.width, uint64_t(t.width), 4); put(e, x.height, uint64_t(t.height), 4); put(e, x.bytes, t.data.size(), 4); put(e, x.format, uint64_t(t.format), 4); put(e, x.mips, uint64_t(t.mips), 4); put(e, x.streaming, 0, 4); put(e, x.stream_offset, d.append(t.data, side.start) - side.start, 8); put(e, x.stream_size, t.data.size(), 4); }
        if (!changes.links.empty()) {   // before whole objects are swapped: it changes them where they are
            std::set<std::string> names; for (auto& k : changes.links) names.insert({k.in, k.from, k.to}); std::map<std::string, const UnityObject*> found;
            for (auto& o : f.objects) if (o.type == 114 && o.size > 32) try { Reader r{all.data() + o.start, o.size, 28}; const std::string n = r.text(); if (names.count(n)) found[n] = &o; } catch (const std::runtime_error&) {}
            for (auto& k : changes.links) {
                bool done = false; if (found.count(k.in) && found.count(k.from) && found.count(k.to)) { const UnityObject& o = *found[k.in];
                    for (size_t i = 32; i + 12 <= o.size; i += 4) { Reader r{all.data() + o.start, o.size, i}; if (r.le<int32_t>() || r.le<int64_t>() != found[k.from]->id) continue; Bytes e(8); put(e, 0, uint64_t(found[k.to]->id), 8); d.write(file.start + o.start + i + 4, e); done = true; } }
                if (!done) missing.push_back(k.in); }
        }
        for (auto& [at, b] : changes.spots) d.write(file.start + at, b);
        for (uint64_t at : changes.off) d.write(file.start + at, Bytes{0});
        const uint64_t objects_at = file.start + f.data; std::set<int64_t> moved;
        if (!changes.objects.empty()) {   // these can be longer than what they replace: they go to the end, and the list of objects is told so
            for (auto& o : f.objects) if (const auto n = changes.objects.find(o.id); n != changes.objects.end()) { Bytes e(12); put(e, 0, d.append(n->second, file.start + f.data) - file.start - f.data, 8); put(e, 8, n->second.size(), 4); d.write(file.start + o.entry, e); moved.insert(o.id); }
        }
        if (!fresh.empty()) {   // the list of objects gets longer, so the first few objects make room for it
            std::vector<uint64_t> start; for (auto& n : fresh) start.push_back(d.append(n.object, objects_at) - objects_at); uint64_t later = 0; longer_list(d.read(file.start, f.data), f, changes.kinds, fresh, start, later);
            for (auto& o : f.objects) if (o.start - f.data < later && !moved.count(o.id)) { Bytes e(8); put(e, 0, d.append(d.read(file.start + o.start, o.size), objects_at) - objects_at, 8); d.write(file.start + o.entry, e); }
            const Bytes head = longer_list(d.read(file.start, f.data), f, changes.kinds, fresh, start, later); d.write(file.start, head);
        }
        if (!changes.objects.empty() || !fresh.empty()) { d.stretch(main); for (auto& n : d.nodes()) if (n.name == main) { Bytes size; put_be(size, n.size, 8); d.write(file.start + 24, size); } }   // the file's own idea of its length
        if (!changes.clips.empty() || !changes.paths.empty()) {   // a file of their own, and the game's list of what it can load by path has to know them
            const Bytes list = d.read(start.start, start.size); const UnityFile g = read_unity_file(list.data(), list.size()); const UnityObject* paths = nullptr; for (auto& o : g.objects) if (o.type == 147) paths = &o; if (!paths) throw std::runtime_error("the game's list of assets was not found");
            uint32_t ours = 0; for (size_t i = 0; i < g.others.size(); i++) if (g.others[i] == main) ours = uint32_t(i + 1); if (!ours) throw std::runtime_error("the game's data is laid out differently than expected");
            std::vector<Bytes> objects; std::map<std::string, std::pair<uint32_t, int64_t>> more; for (auto& [path, id] : changes.paths) more[small(path)] = {ours, id}; for (auto& [path, c] : changes.clips) { while (sound.size() % 32) sound.push_back(0); objects.push_back(clip_object(c, sound.size())); sound.insert(sound.end(), c.sound.begin(), c.sound.end()); more[small(path)] = {uint32_t(g.others.size() + 1), int64_t(objects.size())}; }
            Reader r{list.data() + paths->start, paths->size}; const uint32_t n = r.le<uint32_t>(); Bytes o; put_le(o, n + more.size(), 4); auto next = more.begin(); auto add = [&] { put_le(o, next->first.size(), 4); o.insert(o.end(), next->first.begin(), next->first.end()); while (o.size() % 4) o.push_back(0); put_le(o, next->second.first, 4); put_le(o, uint64_t(next->second.second), 8); ++next; };
            for (uint32_t i = 0; i < n; i++) { const size_t from = r.at; const std::string name = r.text(); r.skip(12); while (next != more.end() && next->first < name) add(); o.insert(o.end(), r.p + from, r.p + r.at); } while (next != more.end()) add(); o.insert(o.end(), r.p + r.at, r.p + r.n);
            if (!objects.empty()) d.place(added, clip_file(all, objects)); d.place(first, with_reference(list, objects.empty() ? "" : added, paths->id, o));
        }
        return d.save(out, error);
    } catch (const std::exception& e) { error = e.what(); return false; }
}
}  // namespace gru_launcher
