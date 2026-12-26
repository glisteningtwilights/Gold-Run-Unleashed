#include "splash.h"
#include <algorithm>
#include <zlib.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#define STBIDEF static   // rlottie carries its own copy of stb_image; keep this one private
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include <stb_image.h>
#ifdef GRU_HAVE_RLOTTIE
#include <rlottie.h>
#include <memory>
#endif
#ifdef GRU_HAVE_WEBP
#include <webp/decode.h>
#endif

namespace gru_player {
namespace {
uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint32_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }

// Minimal zip reader over a file: only the end record, the central directory and the wanted entry are read.
struct Zip {
    std::ifstream f; uint64_t size = 0; std::vector<uint8_t> cd; uint32_t count = 0;
    bool read(uint64_t off, size_t n, uint8_t* dst) { f.clear(); f.seekg(std::streamoff(off)); f.read(reinterpret_cast<char*>(dst), std::streamsize(n)); return bool(f); }
    bool open(const std::string& path) {
        f.open(path, std::ios::binary); if (!f) return false;
        f.seekg(0, std::ios::end); size = uint64_t(f.tellg()); if (size < 22) return false;
        size_t tail = size_t(std::min<uint64_t>(size, 65557)); std::vector<uint8_t> t(tail); if (!read(size - tail, tail, t.data())) return false;
        for (size_t n = 22; n <= tail; n++) if (rd32(&t[tail - n]) == 0x06054b50) {
            const uint8_t* e = &t[tail - n]; count = rd16(e + 10); uint32_t cds = rd32(e + 12), cdo = rd32(e + 16);
            cd.resize(cds); return read(cdo, cds, cd.data());
        }
        return false;
    }
    bool entry(const std::string& name, std::vector<uint8_t>& out) {
        size_t p = 0;
        for (uint32_t i = 0; i < count && p + 46 <= cd.size(); i++) {
            if (rd32(&cd[p]) != 0x02014b50) return false;
            uint32_t method = rd16(&cd[p + 10]), csize = rd32(&cd[p + 20]), usize = rd32(&cd[p + 24]), nlen = rd16(&cd[p + 28]), xlen = rd16(&cd[p + 30]), clen = rd16(&cd[p + 32]), lho = rd32(&cd[p + 42]);
            std::string n(reinterpret_cast<const char*>(&cd[p + 46]), nlen);
            if (n == name) {
                uint8_t lh[30]; if (!read(lho, 30, lh)) return false;
                std::vector<uint8_t> raw(csize); if (!read(uint64_t(lho) + 30 + rd16(lh + 26) + rd16(lh + 28), csize, raw.data())) return false;
                out.resize(usize);
                if (method == 0) { out = raw; return true; }
                z_stream s{}; if (inflateInit2(&s, -15) != Z_OK) return false;
                s.next_in = raw.data(); s.avail_in = csize; s.next_out = out.data(); s.avail_out = usize;
                int r = inflate(&s, Z_FINISH); inflateEnd(&s); return r == Z_STREAM_END;
            }
            p += 46 + nlen + xlen + clen;
        }
        return false;
    }
};

bool decode(const std::vector<uint8_t>& webp, Bitmap& b) {
#ifdef GRU_HAVE_WEBP
    int w = 0, h = 0; if (!WebPGetInfo(webp.data(), webp.size(), &w, &h)) return false;
    uint8_t* px = WebPDecodeBGRA(webp.data(), webp.size(), &w, &h); if (!px) return false;
    b.w = w; b.h = h; b.bgra.assign(px, px + size_t(w) * h * 4); WebPFree(px);
    for (size_t i = 0; i < b.bgra.size(); i += 4) { uint32_t a = b.bgra[i + 3]; b.bgra[i] = uint8_t(b.bgra[i] * a / 255); b.bgra[i + 1] = uint8_t(b.bgra[i + 1] * a / 255); b.bgra[i + 2] = uint8_t(b.bgra[i + 2] * a / 255); }
    return true;
#else
    (void)webp; (void)b; return false;
#endif
}
bool decode_other(const std::vector<uint8_t>& png, Bitmap& b) {   // PNG or JPEG
    int w, h, n; uint8_t* px = stbi_load_from_memory(png.data(), int(png.size()), &w, &h, &n, 4); if (!px) return false;
    b.w = w; b.h = h; b.bgra.resize(size_t(w) * h * 4);
    for (size_t i = 0; i < b.bgra.size(); i += 4) { uint32_t a = px[i + 3]; b.bgra[i] = uint8_t(px[i + 2] * a / 255); b.bgra[i + 1] = uint8_t(px[i + 1] * a / 255); b.bgra[i + 2] = uint8_t(px[i] * a / 255); b.bgra[i + 3] = uint8_t(a); }
    stbi_image_free(px); return true;
}
}  // namespace

bool load_picture(const std::string& path, Bitmap& out) {
    std::ifstream f(path, std::ios::binary); const std::vector<uint8_t> own((std::istreambuf_iterator<char>(f)), {}); return !own.empty() && (decode(own, out) || decode_other(own, out));
}

LoadingScreen load_loading_screen(const std::string& apk_path, const std::string& picture) {
    LoadingScreen s; Zip zip; if (!zip.open(apk_path)) return s;
    std::vector<uint8_t> raw;
    if (!zip.entry("res/drawable-hdpi-v4/loading_screen_background.webp", raw) || !decode(raw, s.background)) return s;
    if (!picture.empty()) { Bitmap b; if (load_picture(picture, b)) { s.background = std::move(b); s.chosen = true; } else std::fprintf(stderr, "[loading screen] %s cannot be used\n", picture.c_str()); }
    auto bar = [&](const char* leaf, Bitmap& b) { return zip.entry(std::string("res/drawable-xxxhdpi-v4/loading_screen_progress_") + leaf + ".png", raw) && decode_other(raw, b); };
    s.ok = bar("background", s.bar_back) && bar("fill", s.bar_fill) && bar("alpha", s.bar_mask) && bar("overlay", s.bar_overlay);
    return s;
}

Splash load_splash(const std::string& apk_path) {
    Splash s; Zip zip; if (!zip.open(apk_path)) return s;
    const char* dirs[] = {"xxxhdpi", "xxhdpi", "xhdpi"};
    auto get = [&](const char* leaf, Bitmap& b) {
        for (auto d : dirs) { std::vector<uint8_t> raw; if (zip.entry(std::string("res/drawable-") + d + "-v4/felis_splash_screen_foreground_logo_" + leaf + ".webp", raw) && decode(raw, b)) return true; }
        return false; };
    s.ok = get("center", s.center) && get("bottom", s.bottom);
    std::vector<uint8_t> raw; if (zip.entry("res/raw/felis_splash_screen_lottie_animation.json", raw)) s.lottie.assign(raw.begin(), raw.end());
    zip.entry("res/raw/felis_splash_screen_audio.mp3", s.sound);
    return s;
}

Bitmap resized_cover(const Bitmap& in, int w, int h) {
    double s = std::max(double(w) / in.w, double(h) / in.h); int sw = std::max(w, int(in.w * s + 0.5)), sh = std::max(h, int(in.h * s + 0.5));
    Bitmap big = resized(in, sw, sh), out; out.w = w; out.h = h; out.bgra.resize(size_t(w) * h * 4);
    int x0 = (sw - w) / 2, y0 = (sh - h) / 2;
    for (int y = 0; y < h; y++) std::memcpy(&out.bgra[size_t(y) * w * 4], &big.bgra[(size_t(y + y0) * sw + x0) * 4], size_t(w) * 4);
    return out;
}

Bitmap resized(const Bitmap& in, int w, int h) {
    Bitmap out; out.w = w; out.h = h; out.bgra.assign(size_t(w) * h * 4, 0);
    if (in.w <= 0 || w <= 0 || h <= 0) return out;
    for (int y = 0; y < h; y++) {
        double y0 = double(y) * in.h / h, y1 = double(y + 1) * in.h / h;
        for (int x = 0; x < w; x++) {
            double x0 = double(x) * in.w / w, x1 = double(x + 1) * in.w / w, acc[4] = {0, 0, 0, 0}, wt = 0;
            for (int sy = int(y0); sy < std::min<int>(in.h, int(y1) + 1); sy++) {
                double wy = std::min<double>(sy + 1, y1) - std::max<double>(sy, y0); if (wy <= 0) continue;
                for (int sx = int(x0); sx < std::min<int>(in.w, int(x1) + 1); sx++) {
                    double wx = std::min<double>(sx + 1, x1) - std::max<double>(sx, x0); if (wx <= 0) continue;
                    const uint8_t* p = &in.bgra[(size_t(sy) * in.w + sx) * 4]; double k = wx * wy;
                    for (int c = 0; c < 4; c++) acc[c] += p[c] * k; wt += k;
                }
            }
            uint8_t* o = &out.bgra[(size_t(y) * w + x) * 4]; if (wt > 0) for (int c = 0; c < 4; c++) o[c] = uint8_t(acc[c] / wt + 0.5);
        }
    }
    return out;
}

double splash_dp(int w, int h) { return w > h ? h / 640.0 : w / 360.0; }
int loading_panel_width(int w, int h) { return w > h ? h : w; }

Bitmap enlarged_smooth(const Bitmap& in, int w, int h) {   // bilinear, for blowing a small picture up without visible blocks
    Bitmap out; out.w = w; out.h = h; out.bgra.resize(size_t(w) * h * 4);
    for (int y = 0; y < h; y++) {
        const double fy = std::min<double>(in.h - 1, std::max(0.0, (y + 0.5) * in.h / h - 0.5)); const int y0 = int(fy), y1 = std::min(in.h - 1, y0 + 1); const double ty = fy - y0;
        for (int x = 0; x < w; x++) {
            const double fx = std::min<double>(in.w - 1, std::max(0.0, (x + 0.5) * in.w / w - 0.5)); const int x0 = int(fx), x1 = std::min(in.w - 1, x0 + 1); const double tx = fx - x0;
            for (int c = 0; c < 4; c++) {
                const double a = in.bgra[(size_t(y0) * in.w + x0) * 4 + c] * (1 - tx) + in.bgra[(size_t(y0) * in.w + x1) * 4 + c] * tx, b = in.bgra[(size_t(y1) * in.w + x0) * 4 + c] * (1 - tx) + in.bgra[(size_t(y1) * in.w + x1) * 4 + c] * tx;
                out.bgra[(size_t(y) * w + x) * 4 + c] = uint8_t(a * (1 - ty) + b * ty + 0.5);
            }
        }
    }
    return out;
}

Bitmap compose_splash(const Splash& sp, int w, int h) {
    // Layout values come from the APK's resources: background #FF0050, centre logo 288 dp, bottom logo 200x80 dp sitting 60 dp above the bottom edge.
    // A phone is taken as 360 dp wide so the proportions match it at any window size.
    Bitmap c; c.w = w; c.h = h; c.bgra.resize(size_t(w) * h * 4);
    for (size_t i = 0; i < c.bgra.size(); i += 4) { c.bgra[i] = 0x50; c.bgra[i + 1] = 0x00; c.bgra[i + 2] = 0xFF; c.bgra[i + 3] = 0xFF; }
    if (!sp.ok) return c;
    const double dp = splash_dp(w, h);
    auto put = [&](const Bitmap& src, double wdp, double hdp, bool from_bottom, double gap_dp) {
        int lw = std::max(1, int(wdp * dp + 0.5)), lh = std::max(1, int(hdp * dp + 0.5));
        Bitmap b = resized(src, lw, lh);
        int x0 = (w - lw) / 2, y0 = from_bottom ? h - int(gap_dp * dp + 0.5) - lh : (h - lh) / 2;
        for (int y = 0; y < lh; y++) for (int x = 0; x < lw; x++) {
            int X = x0 + x, Y = y0 + y; if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
            const uint8_t* s = &b.bgra[(size_t(y) * lw + x) * 4]; uint8_t* d = &c.bgra[(size_t(Y) * w + X) * 4]; int inv = 255 - s[3];
            for (int k = 0; k < 3; k++) d[k] = uint8_t(std::min(255, s[k] + d[k] * inv / 255));
        }
    };
    put(sp.center, 288, 288, false, 0);
    put(sp.bottom, 200, 80, true, 60);
    return c;
}

Bitmap compose_loading(const LoadingScreen& ls, int w, int h, double progress) {
    // The bar is 202 x 32 dp (808 x 128 pixels at four times density), 24 dp above the bottom edge and centred; a phone is taken as 360 dp wide.
    // In a window wider than it is tall the game's picture is a square panel as tall as the window, centred, with a darkened, blurred copy of the picture filling the sides.
    static int cw = 0, ch = 0; static Bitmap bg, side, back, fill, mask, over;
    const int pw = loading_panel_width(w, h), px = (w - pw) / 2;
    // the game's picture covers the square panel; one the player chose is shown whole, as large as the window allows
    int picture_w = pw, picture_h = h;
    if (ls.chosen && ls.background.w > 0 && ls.background.h > 0) {
        picture_w = int(int64_t(h) * ls.background.w / ls.background.h); picture_h = h;
        if (picture_w > w) { picture_w = w; picture_h = int(int64_t(w) * ls.background.h / ls.background.w); }
        picture_w = std::max(1, picture_w); picture_h = std::max(1, picture_h);
    }
    const int picture_x = (w - picture_w) / 2, picture_y = (h - picture_h) / 2;
    const bool around = picture_w < w || picture_h < h;   // something of the window is left beside or above it
    if (cw != w || ch != h) {
        cw = w; ch = h; const double dp = std::min(pw, picture_w) / 360.0;   // the bar is never wider than the picture
        int bw = std::max(1, int(202 * dp + 0.5)), bh = std::max(1, int(32 * dp + 0.5));
        bg = resized_cover(ls.background, picture_w, picture_h); back = resized(ls.bar_back, bw, bh); fill = resized(ls.bar_fill, bw, bh); mask = resized(ls.bar_mask, bw, bh); over = resized(ls.bar_overlay, bw, bh);
        side = Bitmap{};
        if (around) {
            Bitmap small = resized(resized_cover(ls.background, w, h), std::max(2, w / 24), std::max(2, h / 24)); side = enlarged_smooth(small, w, h);   // shrinking and enlarging again blurs it
            for (size_t i = 0; i < side.bgra.size(); i += 4) for (int k = 0; k < 3; k++) side.bgra[i + k] = uint8_t(side.bgra[i + k] * 45 / 100);
        }
    }
    Bitmap out; if (around) { out = side; for (int y = 0; y < picture_h; y++) std::memcpy(&out.bgra[(size_t(y + picture_y) * w + picture_x) * 4], &bg.bgra[size_t(y) * picture_w * 4], size_t(picture_w) * 4); } else out = bg;
    const double dp = std::min(pw, picture_w) / 360.0; const int bw = back.w, bh = back.h, x0 = px + (pw - bw) / 2, y0 = h - int(24 * dp + 0.5) - bh;
    progress = std::min(1.0, std::max(0.0, progress));
    const int shift = -int(bw * (1.0 - progress) + 0.5);   // the fill image slides in from the left
    auto over_px = [&](uint8_t* d, const uint8_t* s, int a) { int inv = 255 - a; for (int k = 0; k < 3; k++) d[k] = uint8_t(std::min(255, s[k] + d[k] * inv / 255)); };
    for (int y = 0; y < bh; y++) for (int x = 0; x < bw; x++) {
        int X = x0 + x, Y = y0 + y; if (X < 0 || Y < 0 || X >= w || Y >= h) continue; uint8_t* d = &out.bgra[(size_t(Y) * w + X) * 4];
        const uint8_t* b = &back.bgra[(size_t(y) * bw + x) * 4]; over_px(d, b, b[3]);
        int fx = x - shift; if (fx >= 0 && fx < bw) {   // the shifted fill, kept only where the mask image has pixels
            const uint8_t* f = &fill.bgra[(size_t(y) * bw + fx) * 4]; int m = mask.bgra[(size_t(y) * bw + x) * 4 + 3]; uint8_t fp[4]; for (int k = 0; k < 4; k++) fp[k] = uint8_t(f[k] * m / 255); over_px(d, fp, fp[3]);
        }
        const uint8_t* o = &over.bgra[(size_t(y) * bw + x) * 4]; over_px(d, o, o[3]);
    }
    return out;
}

Bitmap compose_splash_animated(const Splash& sp, int w, int h, double seconds) {
#ifdef GRU_HAVE_RLOTTIE
    if (sp.ok && !sp.lottie.empty()) {
        static std::unique_ptr<rlottie::Animation> anim; static bool tried = false;
        if (!tried) { tried = true; anim = rlottie::Animation::loadFromData(sp.lottie, "launch"); }
        if (anim) {
            // The 1100-unit animation is shown 333 dp wide, which makes its finished logo the same size as the still logo it hands over to (288 dp image).
            Bitmap c; c.w = w; c.h = h; c.bgra.resize(size_t(w) * h * 4);
            for (size_t i = 0; i < c.bgra.size(); i += 4) { c.bgra[i] = 0x50; c.bgra[i + 1] = 0x00; c.bgra[i + 2] = 0xFF; c.bgra[i + 3] = 0xFF; }
            const double dp = splash_dp(w, h); const int L = std::max(1, int(333 * dp + 0.5)); const int x0 = (w - L) / 2, y0 = (h - L) / 2;
            std::vector<uint32_t> px(size_t(L) * L, 0); rlottie::Surface surf(px.data(), size_t(L), size_t(L), size_t(L) * 4);
            size_t frame = std::min<size_t>(anim->totalFrame() - 1, size_t(std::max(0.0, seconds) * anim->frameRate())); anim->renderSync(frame, surf);
            for (int y = 0; y < L; y++) for (int x = 0; x < L; x++) {
                int X = x0 + x, Y = y0 + y; if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                uint32_t p = px[size_t(y) * L + x], a = p >> 24, inv = 255 - a; uint8_t* d = &c.bgra[(size_t(Y) * w + X) * 4];
                d[0] = uint8_t(std::min<uint32_t>(255, (p & 255) + d[0] * inv / 255)); d[1] = uint8_t(std::min<uint32_t>(255, ((p >> 8) & 255) + d[1] * inv / 255)); d[2] = uint8_t(std::min<uint32_t>(255, ((p >> 16) & 255) + d[2] * inv / 255));
            }
            const double dp2 = dp; Bitmap bl = resized(sp.bottom, std::max(1, int(200 * dp2 + 0.5)), std::max(1, int(80 * dp2 + 0.5)));
            int bx = (w - bl.w) / 2, by = h - int(60 * dp2 + 0.5) - bl.h;
            for (int y = 0; y < bl.h; y++) for (int x = 0; x < bl.w; x++) {
                int X = bx + x, Y = by + y; if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                const uint8_t* s = &bl.bgra[(size_t(y) * bl.w + x) * 4]; uint8_t* d = &c.bgra[(size_t(Y) * w + X) * 4]; int inv = 255 - s[3];
                for (int k = 0; k < 3; k++) d[k] = uint8_t(std::min(255, s[k] + d[k] * inv / 255));
            }
            return c;
        }
    }
#else
    (void)seconds;
#endif
    return compose_splash(sp, w, h);
}
}  // namespace gru_player
