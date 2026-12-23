// Links the game opens (its settings page: legal terms, privacy policy, help). On a phone they go to the browser or to a page of the app's Java side; here the player is asked
// first, with the address, and nothing opens without a yes.
#include "gru/detour.h"
#include "gru/links.h"
#include "gru/machine.h"
#include <algorithm>
#include <cstdio>

namespace gru {
std::function<void(const std::string&)> g_open_link;
namespace {
std::string text(Machine& m, uint64_t s) {   // a C# string; addresses are plain ASCII
    std::string out; auto& g = m.mem(); if (!s) return out;
    for (int i = 0, n = std::min(g.read<int32_t>(s + 0x10), 2000); i < n; i++) { const uint16_t c = g.read<uint16_t>(s + 0x14 + 2 * i); if (c < 33 || c > 126) return {}; out += char(c); }
    return out;
}
void open(const std::string& url) {
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) { std::fprintf(stderr, "[links] not a web address: \"%s\"\n", url.c_str()); return; }
    std::fprintf(stderr, "[links] %s\n", url.c_str()); if (g_open_link) g_open_link(url);
}
}  // namespace

void install_links(Machine& m) {
    const ElfImage* img = m.image("libil2cpp.so"); if (!img) return; const uint64_t b = img->base;
    const bool ok = detour(m, b + 0x30ca300, {0xD10143FFu, 0xF9001BFEu, 0xA9044FF4u, 0xF0004514u}, "gru_open_url", [](Machine& mc, const uint64_t* a) -> uint64_t { open(text(mc, a[0])); return 1; })   // Application.OpenURL
        && detour(m, b + 0x29b0934, {0xA9BE57FEu, 0xA9014FF4u, 0x90007DD5u, 0x90006C54u}, "gru_open_page", [](Machine& mc, const uint64_t* a) -> uint64_t {   // AppPlugin.ShowNativeHtml: an address, or the name of a page inside the app
            const std::string page = text(mc, a[0]); open(page.find("privacy") != std::string::npos && page.find("://") == std::string::npos ? "https://talkingtomandfriends.com/privacy-policy-games/" : page); return 1; })
        && detour(m, b + 0x298a684, {0xD100C3FFu, 0xA90157FEu, 0xA9024FF4u, 0xD0007EF5u}, "gru_open_support", [](Machine&, const uint64_t*) -> uint64_t { open("https://talkingtomandfriends.com/support"); return 1; });   // UserSupportManager.ShowCenter
    if (!ok) std::fprintf(stderr, "[links] not possible in this game build\n");
}
}  // namespace gru
