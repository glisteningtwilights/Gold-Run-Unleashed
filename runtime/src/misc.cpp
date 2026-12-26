// The debug menu's Misc tab, put into effect on the running game.
#include "gru/il2cpp_bridge.h"
#include "gru/misc.h"
#include "gru/session.h"
#include <cstdio>

namespace gru {
// Called a few times a second. The game is left alone until a switch has been used.
void Session::apply_misc(const MiscSettings& want) {
    static bool god_given = false;
    if ((!want.god && !god_given) || !in_run()) return;
    Il2cppBridge br(*machine_);
    const uint64_t game = br.call_static("Outfit7.TalkingTomGoldRun.Runner", "GameController", "get_Instance"); if (!game) return;
    // the runner's own developer switch: it runs through obstacles instead of crashing into them
    const uint64_t runner = br.field_object(game, "CharacterPathKinematics"); if (!runner) return;
    static uint64_t value = 0, name = 0; static Machine* of = nullptr;
    if (of != machine_.get()) { of = machine_.get(); value = of->alloc(8); name = of->alloc_cstr("GodMode"); }
    const uint64_t field = br.call_raw("il2cpp_class_get_field_from_name", {br.call_raw("il2cpp_object_get_class", {runner}), name}); if (!field) return;
    machine_->mem().write<uint8_t>(value, want.god ? 1 : 0); br.call_raw("il2cpp_field_set_value", {runner, field, value});
    if (want.god != god_given) std::fprintf(stderr, "[misc] god mode %s\n", want.god ? "on" : "off");
    god_given = want.god;
}
}  // namespace gru
