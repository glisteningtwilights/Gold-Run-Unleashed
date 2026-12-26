// The debug menu's cheats. Balances go through the developers' own CurrencyDebug, which is still in the released game; the multiplier and high score are numbers in the player's data.
#include "gru/cheats.h"
#include "gru/il2cpp_bridge.h"
#include "gru/session.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace gru {
namespace {
constexpr long long kMostCurrency = 999999999;
struct Game {
    Il2cppBridge br; Machine& m; uint64_t currencies = 0, user = 0, scratch = 0;
    explicit Game(Machine& machine) : br(machine), m(machine) {
        const uint64_t mgr = br.call_static("Outfit7.TalkingTomGoldRun.GameState", "TtgrGameStateManager", "get_Instance"); if (!mgr) return;
        currencies = br.call_method(mgr, "get_CurrencyManager");
        if (const uint64_t pm = br.call_method(mgr, "get_PersistenceManager")) user = br.call_method(pm, "get_UserEntity");
        static uint64_t buf = 0; static Machine* of = nullptr; if (of != &m) { of = &m; buf = m.alloc(64); } scratch = buf;
    }
    uint64_t field(const char* ns, const char* cls, const char* name) { const uint64_t k = br.klass(ns, cls); return k ? br.call_raw("il2cpp_class_get_field_from_name", {k, m.alloc_cstr(name)}) : 0; }
    uint64_t id_of(const char* id_field) {
        const uint64_t f = field("Outfit7.TalkingTomGoldRun.Managers.Currencies", "TtgrCurrencyManager", id_field); if (!f) return 0;
        m.mem().write<uint64_t>(scratch, 0); br.call_raw("il2cpp_field_static_get_value", {f, scratch}); return m.mem().read<uint64_t>(scratch);
    }
    long long balance(uint64_t id) {
        const uint64_t state = currencies ? br.call_method(currencies, "get_CurrencyState") : 0, account = state && id ? br.call_method(state, "GetAccount", {id}) : 0;
        const uint64_t boxed = account ? br.call_method(account, "get_Balance") : 0, p = boxed ? br.unbox(boxed) : 0;
        return p ? m.mem().read<int32_t>(p) : -1;
    }
    void debug_currency(uint64_t id, int32_t value) {   // above 0 adds, 0 empties the account
        m.mem().write<int32_t>(scratch + 16, value); m.mem().write<uint8_t>(scratch + 24, 1);   // 1: write the change to the save
        br.call_method(currencies, "CurrencyDebug", {id, scratch + 16, scratch + 24});
    }
    uint64_t user_field(const CheatItem& c) { return user ? field("Outfit7.TalkingTomGoldRun.Models.User", "TtgrUser", c.user_field) : 0; }
    long long read_user(const CheatItem& c, uint64_t f) {
        br.call_raw("il2cpp_field_get_value", {user, f, scratch}); return c.wide ? m.mem().read<int64_t>(scratch) : m.mem().read<int32_t>(scratch);
    }
};
}  // namespace

CheatValues Session::cheat_values() {
    CheatValues out; out.fill(-1); Game g(*machine_); if (!g.scratch) return out;
    for (size_t i = 0; i < kCheatItems.size(); i++) {
        if (kCheatItems[i].id_field) { out[i] = g.balance(g.id_of(kCheatItems[i].id_field)); continue; }
        if (const uint64_t f = g.user_field(kCheatItems[i])) out[i] = g.read_user(kCheatItems[i], f);
    }
    return out;
}

bool Session::cheat(int item, long long amount, bool set) {
    if (item < 0 || item >= int(kCheatItems.size())) return false;
    Game g(*machine_); if (!g.scratch) return false;
    const CheatItem& c = kCheatItems[size_t(item)];
    if (!c.id_field) {
        const uint64_t f = g.user_field(c); if (!f) return false;
        const long long to = std::clamp<long long>(set ? amount : g.read_user(c, f) + amount, c.least, c.most);
        if (c.wide) g.m.mem().write<int64_t>(g.scratch, to); else g.m.mem().write<int32_t>(g.scratch, int32_t(to));
        g.br.call_raw("il2cpp_field_set_value", {g.user, f, g.scratch});
        std::fprintf(stderr, "[cheat] %s set to %lld\n", c.name, to); return true;
    }
    const uint64_t id = g.id_of(c.id_field); const long long had = g.balance(id); if (had < 0 || !g.currencies) return false;
    const long long to = std::clamp<long long>(set ? amount : had + amount, 0, kMostCurrency); if (to == had) return true;
    if (to < had) { g.debug_currency(id, 0); if (to > 0) g.debug_currency(id, int32_t(to)); }
    else g.debug_currency(id, int32_t(to - had));
    std::fprintf(stderr, "[cheat] %s: %lld -> %lld\n", c.name, had, g.balance(id)); return true;
}
}  // namespace gru
