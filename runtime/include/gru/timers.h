// The waits the debug menu can end early.
#pragma once

namespace gru {
class Machine;
enum class Timer { Vault, EventAttempts, DailyContest, DailyMissions };
bool skip_timer(Machine& m, Timer which);
}  // namespace gru
