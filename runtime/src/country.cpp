// The player's country, picked in the game's settings. The Java side keeps it (android_java.cpp); the flag next to the player's name in races comes from elsewhere, from the server's
// settings, where it was always missing. It is put there.
#include "gru/country.h"
#include "gru/detour.h"
#include "gru/il2cpp_bridge.h"
#include "gru/machine.h"
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#endif

namespace gru {
namespace {
std::string g_country; uint64_t g_text = 0;   // the choice, and the same as a C# string
constexpr uint64_t kCode = 0x28;   // TtgrBackendHelper.ClientCountryCode
void fill(Machine& m, uint64_t helper) { if (helper && g_text) m.mem().write<uint64_t>(helper + kCode, g_text); }
}  // namespace

std::string system_country() {
#ifdef _WIN32
    wchar_t w[9] = L""; if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SISO3166CTRYNAME, w, 9) == 3 && w[0] < 128 && w[1] < 128) return {char(w[0]), char(w[1])};
#endif
    return "US";
}
void set_country(const std::string& code) { g_country = code; }

void install_country(Machine& m) {
    const ElfImage* img = m.image("libil2cpp.so"); if (!img) return; const uint64_t b = img->base;
    const bool ok = detour(m, b + 0x2dddc00, {0xF81C0FFEu, 0xA9015FF8u, 0xA90257F6u, 0xA9034FF4u}, "gru_race_flag", [](Machine& mc, const uint64_t* a) -> uint64_t { if (a[0]) fill(mc, mc.mem().read<uint64_t>(a[0] + 0xb8)); return 0; })   // RaceConsumableSelectionState.OnEnter
        && detour(m, b + 0x2aece98, {0xFC1D0FE8u, 0xF90007FEu, 0xA90157F6u, 0xA9024FF4u}, "gru_race_result_flag", [](Machine& mc, const uint64_t* a) -> uint64_t { if (a[0]) fill(mc, mc.mem().read<uint64_t>(a[0] + 0x38)); return 0; });   // RunnerManager.SetRaceOrTimeTrialResults
    if (!ok) std::fprintf(stderr, "[country] the race flag is not possible in this game build\n");
}
void country_between_frames(Machine& m) {
    static std::string made; if (made == g_country) return; made = g_country;
    Il2cppBridge il(m); if (!il.ok()) return; g_text = il.call_raw("il2cpp_string_new", {m.alloc_cstr(g_country)}); if (g_text) il.call_raw("il2cpp_gchandle_new", {g_text, 1});   // never collected
}
}  // namespace gru
