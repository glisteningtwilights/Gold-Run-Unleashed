// Shadow-sampler safety. A shader that samples a sampler2DShadow (or array / cube shadow) while a colour texture is bound there gives undefined results on
// desktop drivers (NVIDIA returns black; Android drivers happen to return something harmless). The engine does this when it has no shadow map to bind.
// Before a draw whose program has shadow samplers, any such unit holding a texture that is not a depth texture temporarily gets a 1x1 fully lit depth texture.
#include "gru/gles.h"
#include "gru/machine.h"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace gru {
namespace {
using Shim = std::function<uint64_t(Machine&, const uint64_t*)>;
constexpr unsigned kTex2D = 0x0DE1, kTexArray = 0x8C1A, kTexCube = 0x8513;
bool is_depth_format(unsigned f) { return f == 0x1902 || f == 0x81A5 || f == 0x81A6 || f == 0x81A7 || f == 0x8CAC || f == 0x88F0 || f == 0x8CAD; }
int target_slot(unsigned t) { return t == kTex2D ? 0 : t == kTexArray ? 1 : t == kTexCube ? 2 : -1; }

struct State {
    int active = 0; unsigned bound[32][3] = {};
    std::unordered_map<unsigned, bool> depth;   // texture name -> created with a depth format
    unsigned program = 0; std::unordered_map<unsigned, std::vector<std::pair<int, int>>> shadow_samplers;   // program -> (uniform location, target slot)
    unsigned fallback[3] = {};
    bool logged = false;
};
State& st() { static State s; return s; }
}  // namespace

void install_gl_shadow(Machine& M, GlHost& host) {
    if (std::getenv("GRU_NO_SHADOW_FIX")) return;
    using V1 = void (*)(unsigned); using Bt = void (*)(unsigned, unsigned); using Gt = void (*)(int, unsigned*); using Gi = void (*)(unsigned, int*);
    auto track = [&M](const char* name, std::function<void(Machine&, const uint64_t*)> before) {
        Shim inner = M.shim(name); if (!inner) return;
        M.add_shim(name, [inner, before](Machine& m, const uint64_t* a) { before(m, a); return inner(m, a); });
    };
    track("glActiveTexture", [](Machine&, const uint64_t* a) { const int u = int(a[0]) - 0x84C0; if (u >= 0 && u < 32) st().active = u; });
    track("glBindTexture", [](Machine&, const uint64_t* a) { const int s = target_slot(unsigned(a[0])); if (s >= 0) st().bound[st().active][s] = unsigned(a[1]); });
    track("glDeleteTextures", [](Machine& m, const uint64_t* a) {
        const int n = int(a[0]); const uint32_t* p = n > 0 ? reinterpret_cast<const uint32_t*>(m.mem().ptr(a[1], size_t(n) * 4)) : nullptr; if (!p) return;
        for (int i = 0; i < n; i++) { st().depth.erase(p[i]); for (auto& u : st().bound) for (unsigned& b : u) if (b == p[i]) b = 0; } });
    for (const char* n : {"glTexStorage2D", "glTexStorage3D", "glTexImage2D", "glTexImage3D"})
        track(n, [](Machine&, const uint64_t* a) { const int s = target_slot(unsigned(a[0])); if (s < 0) return; const unsigned tex = st().bound[st().active][s]; if (tex) st().depth[tex] = is_depth_format(unsigned(a[2])); });
    track("glUseProgram", [](Machine&, const uint64_t* a) { st().program = unsigned(a[0]); });

    // the fallback textures are made on first use, in whatever context is current
    auto make_fallback = [&host](int slot) -> unsigned {
        State& S = st(); if (S.fallback[slot]) return S.fallback[slot];
        using Gen = void (*)(int, unsigned*); using Bind = void (*)(unsigned, unsigned); using Img2 = void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
        using Img3 = void (*)(unsigned, int, int, int, int, int, int, unsigned, unsigned, const void*); using Pi = void (*)(unsigned, unsigned, int);
        static auto gen = reinterpret_cast<Gen>(host.proc("glGenTextures")); static auto bind = reinterpret_cast<Bind>(host.proc("glBindTexture")); static auto img2 = reinterpret_cast<Img2>(host.proc("glTexImage2D"));
        static auto img3 = reinterpret_cast<Img3>(host.proc("glTexImage3D")); static auto pi = reinterpret_cast<Pi>(host.proc("glTexParameteri")); static auto act = reinterpret_cast<V1>(host.proc("glActiveTexture"));
        if (!gen || !bind || !img2 || !pi || !act) return 0;
        const unsigned target = slot == 0 ? kTex2D : slot == 1 ? kTexArray : kTexCube; const float one = 1.0f;
        unsigned t = 0; gen(1, &t); if (!t) return 0;
        act(0x84C0 + 31); const unsigned prev = S.bound[31][slot]; bind(target, t);
        if (slot == 0) img2(target, 0, 0x8CAC, 1, 1, 0, 0x1902, 0x1406, &one);
        else if (slot == 1) { if (!img3) return 0; img3(target, 0, 0x8CAC, 1, 1, 1, 0, 0x1902, 0x1406, &one); }
        else for (unsigned f = 0; f < 6; f++) img2(0x8515 + f, 0, 0x8CAC, 1, 1, 0, 0x1902, 0x1406, &one);
        pi(target, 0x8B48 /*COMPARE_MODE*/, 0x884E /*COMPARE_REF_TO_TEXTURE*/); pi(target, 0x884D /*COMPARE_FUNC*/, 0x0203 /*LEQUAL*/);
        pi(target, 0x2801, 0x2600); pi(target, 0x2800, 0x2600); pi(target, 0x2802, 0x812F); pi(target, 0x2803, 0x812F);
        bind(target, prev); act(0x84C0 + S.active); S.depth[t] = true; S.fallback[slot] = t; return t;
    };

    for (const std::string& name : M.shim_names()) {
        if (name.rfind("glDraw", 0) != 0 || name == "glDrawBuffers") continue;
        Shim inner = M.shim(name);
        M.add_shim(name, [inner, &host, make_fallback](Machine& m, const uint64_t* a) -> uint64_t {
            State& S = st(); const unsigned prog = S.program; if (!prog) return inner(m, a);
            static auto gp = reinterpret_cast<void (*)(unsigned, unsigned, int*)>(host.proc("glGetProgramiv"));
            static auto gau = reinterpret_cast<void (*)(unsigned, unsigned, int, int*, int*, unsigned*, char*)>(host.proc("glGetActiveUniform"));
            static auto gul = reinterpret_cast<int (*)(unsigned, const char*)>(host.proc("glGetUniformLocation"));
            static auto guv = reinterpret_cast<void (*)(unsigned, int, int*)>(host.proc("glGetUniformiv"));
            static auto act = reinterpret_cast<V1>(host.proc("glActiveTexture")); static auto bind = reinterpret_cast<Bt>(host.proc("glBindTexture"));
            if (!gp || !gau || !gul || !guv || !act || !bind) return inner(m, a);
            auto it = S.shadow_samplers.find(prog);
            if (it == S.shadow_samplers.end()) {
                std::vector<std::pair<int, int>> list; int n = 0; gp(prog, 0x8B86 /*ACTIVE_UNIFORMS*/, &n);
                for (int i = 0; i < n; i++) { char nm[128] = {}; int len = 0, size = 0; unsigned ty = 0; gau(prog, unsigned(i), 127, &len, &size, &ty, nm);
                    const int slot = ty == 0x8B62 ? 0 : ty == 0x8DC4 ? 1 : ty == 0x8DC5 ? 2 : -1; if (slot < 0) continue; const int loc = gul(prog, nm); if (loc >= 0) list.push_back({loc, slot}); }
                it = S.shadow_samplers.emplace(prog, std::move(list)).first;
            }
            if (it->second.empty()) return inner(m, a);
            struct Swap { int unit; unsigned target; unsigned orig; }; Swap swaps[8]; int ns = 0;
            for (auto& [loc, slot] : it->second) {
                int unit = 0; guv(prog, loc, &unit); if (unit < 0 || unit >= 32 || ns >= 8) continue;
                const unsigned tex = S.bound[unit][slot];
                if (tex) { auto d = S.depth.find(tex); if (d == S.depth.end() || d->second) continue; }   // a depth texture, or one we cannot tell about, stays
                const unsigned fb = make_fallback(slot); if (!fb) continue;
                const unsigned target = slot == 0 ? kTex2D : slot == 1 ? kTexArray : kTexCube;
                act(0x84C0 + unsigned(unit)); bind(target, fb); swaps[ns++] = {unit, target, tex};
                if (!S.logged) { S.logged = true; std::fprintf(stderr, "[gru] a shader samples a colour texture as a shadow map; a fully lit depth texture is used for those draws\n"); }
            }
            if (ns) act(0x84C0 + unsigned(S.active));
            const uint64_t r = inner(m, a);
            if (ns) { for (int i = 0; i < ns; i++) { act(0x84C0 + unsigned(swaps[i].unit)); bind(swaps[i].target, swaps[i].orig); } act(0x84C0 + unsigned(S.active)); }
            return r; });
    }
}
}  // namespace gru
