// The debug menu's "Skip a timer": each of the game's waits is ended through the game's own manager for it, on its own clock (UTC).
#include "gru/il2cpp_bridge.h"
#include "gru/timers.h"
#include <cstdio>

namespace gru {
bool skip_timer(Machine& m, Timer which) {
    Il2cppBridge br(m);
    const uint64_t game = br.call_static("Outfit7.TalkingTomGoldRun.GameState", "TtgrGameStateManager", "get_Instance"); if (!game) return false;
    static Machine* of = nullptr; static uint64_t value = 0; if (of != &m) { of = &m; value = m.alloc(8); }
    auto yes = [&](uint64_t boxed) { const uint64_t at = boxed ? br.unbox(boxed) : 0; return at && m.mem().read<uint8_t>(at) != 0; };

    if (which == Timer::Vault) {
        const uint64_t vaults = br.call_method(game, "get_VaultManager"); if (!vaults) return false;
        const uint64_t boxed = br.call_static("System", "DateTime", "get_UtcNow"), at = boxed ? br.unbox(boxed) : 0; if (!at) return false;
        m.mem().write<uint64_t>(value, m.mem().read<uint64_t>(at));
        const bool counting = yes(br.call_method(vaults, "get_IsCountingDown"));
        if (counting) br.call_method(vaults, "SetVaultCrackTime", {value});
        // the free vault has a countdown of its own: moved to now only while it is still ahead
        const uint64_t end = br.call_method(vaults, "get_FreeVaultCrackingFinishTime"), e = end ? br.unbox(end) : 0;
        constexpr uint64_t kTicks = 0x3fffffffffffffffull;
        const bool free_counting = e && (m.mem().read<uint64_t>(e) & kTicks) > (m.mem().read<uint64_t>(value) & kTicks);
        if (free_counting) br.call_method(vaults, "SetFreeVaultTime", {value});
        std::fprintf(stderr, "[timer] vault: %d, free vault: %d\n", int(counting), int(free_counting));
    } else if (which == Timer::EventAttempts) {
        const uint64_t lava = br.call_method(game, "get_FloorIsLavaManager"); if (!lava) return false;
        br.call_method(lava, "ResetFreeCharacterAttemptsDebug");
        std::fprintf(stderr, "[timer] Floor is Lava attempts\n");
    } else if (which == Timer::DailyContest) {
        const uint64_t contest = br.call_method(game, "get_DailyContestManager"); if (!contest || !br.call_method(contest, "get_ReadyOffer")) return false;   // the offer waiting for its hour
        m.mem().write<uint64_t>(value, 0);   // TimeSpan.Zero: the next race is open from now
        br.call_method(contest, "EnableOffer", {value});
        std::fprintf(stderr, "[timer] daily contest\n");
    } else if (which == Timer::DailyMissions) {
        const uint64_t missions = br.call_method(game, "get_MissionManager"); if (!missions) return false;
        br.call_method(missions, "ForceMissionsTimeout"); br.call_method(missions, "CreateNewMissionsIfTimerRunsOut");
        std::fprintf(stderr, "[timer] daily missions\n");
    } else return false;
    return true;
}
}  // namespace gru
