// The debug menu's Items tab, through the game's own managers: what there is, what the player has, and unlocking one.
#include "gru/il2cpp_bridge.h"
#include "gru/items.h"
#include "gru/session.h"
#include <cstdio>

namespace gru {
namespace {
struct Game {
    Machine& m; Il2cppBridge br; uint64_t characters = 0, rides = 0;
    explicit Game(Machine& machine) : m(machine), br(machine) {
        const uint64_t mgr = br.call_static("Outfit7.TalkingTomGoldRun.GameState", "TtgrGameStateManager", "get_Instance"); if (!mgr) return;
        characters = br.call_method(mgr, "get_CharacterManager"); rides = br.call_method(mgr, "get_TransportMetaCollectionManager");
    }
    std::string text(uint64_t s) {   // a managed string as UTF-8
        std::string out; if (!s) return out;
        const int n = m.mem().read<int32_t>(s + 0x10);
        for (int i = 0; i < n && i < 200; i++) {
            const uint32_t c = m.mem().read<uint16_t>(s + 0x14 + 2 * uint64_t(i));
            if (c < 0x80) out += char(c);
            else if (c < 0x800) { out += char(0xc0 | c >> 6); out += char(0x80 | (c & 63)); }
            else { out += char(0xe0 | c >> 12); out += char(0x80 | (c >> 6 & 63)); out += char(0x80 | (c & 63)); }
        }
        return out;
    }
    int value(uint64_t boxed) { const uint64_t p = boxed ? br.unbox(boxed) : 0; return p ? m.mem().read<int32_t>(p) : 0; }
    bool yes(uint64_t boxed) { return value(boxed) & 255; }
    std::vector<uint64_t> entries(uint64_t list) {   // a managed List<T>
        std::vector<uint64_t> out; const uint64_t array = list ? m.mem().read<uint64_t>(list + 0x10) : 0;
        for (int i = 0, n = array ? m.mem().read<int32_t>(list + 0x18) : 0; i < n && i < 1000; i++) out.push_back(m.mem().read<uint64_t>(array + 0x20 + 8 * uint64_t(i)));
        return out;
    }
    uint64_t string(const std::string& s) { return br.call_raw("il2cpp_string_new", {m.alloc_cstr(s.c_str())}); }
    std::string localized(const std::string& key) {   // the game's own name for something
        static uint64_t off = 0; if (!off) { off = m.alloc(8); m.mem().write<uint64_t>(off, 0); }
        std::string name = text(br.call_static("Outfit7.Localization", "L10n", "GetText", {string(key), off}));
        while (!name.empty() && name.back() == ' ') name.pop_back();
        for (char& c : name) { if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A'); else if (c == '\n') c = ' '; }
        return name == key ? std::string() : name;
    }
};
}  // namespace

ItemState Session::item_state() {
    ItemState out; Game game(*machine_); Il2cppBridge& br = game.br;
    if (!game.characters || !game.rides) return out;
    const uint64_t list = br.call_method(game.characters, "get_CharacterList");
    for (uint64_t data : game.entries(list ? br.call_method(list, "get_List") : 0)) {
        const uint64_t custom = br.call_method(data, "get_Customization"), id = custom ? br.call_method(custom, "get_Id") : 0; if (!id) continue;
        const bool owned = game.yes(br.call_method(game.characters, "IsCharacterUnlocked", {id}));
        if (!owned && game.yes(br.call_method(data, "get_IsHidden"))) continue;   // the game never shows these
        const std::string key = game.text(id), name = game.localized("customization." + key);
        out[0].push_back({key, name.empty() ? key : name, owned});
    }
    for (uint64_t ride : game.entries(br.call_method(game.rides, "get_Transports"))) {
        const int type = game.value(br.call_method(ride, "get_TransportType"));   // 1 bike, 2 skateboard, 0 "no transport"
        if (type != 1 && type != 2) continue;
        const std::string key = game.text(br.call_method(ride, "get_Id")), name = game.localized(game.text(br.call_method(ride, "get_LocalizationKey")));
        out[size_t(type)].push_back({key, name.empty() ? key : name, game.value(br.call_method(ride, "get_State")) != 0});   // 0 is locked
    }
    return out;
}

bool Session::give_item(int kind, const std::string& id) {
    Game game(*machine_);
    const uint64_t manager = kind == 0 ? game.characters : game.rides;
    if (!manager) return false;
    bool found = false;
    game.br.call_method(manager, kind == 0 ? "UnlockCharacterCustomization" : "UnlockTransport", {game.string(id)}, &found);
    std::fprintf(stderr, "[items] %s %s\n", found ? "unlocked" : "could not unlock", id.c_str());
    return found;
}
}  // namespace gru
