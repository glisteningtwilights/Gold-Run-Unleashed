#include "offers.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <nlohmann/json.hpp>

namespace gru {
Offers g_offers;
std::atomic<int> g_patch_soon{0};
namespace {
using nlohmann::json;
std::string product_name(const std::string& id) {   // "com.outfit7.talkingtomgoldrun.lava_pass" -> "Lava Pass"
    std::string out; bool up = true;
    for (char c : id.substr(id.rfind('.') == std::string::npos ? 0 : id.rfind('.') + 1)) { if (c == '_' || c == '-') { out += ' '; up = true; } else { out += up && c >= 'a' && c <= 'z' ? char(c - 32) : c; up = false; } }
    return out;
}
bool accepted(Offer mode, const char* title, const std::string& question) { return mode == Offer::Give || (mode == Offer::Ask && (!g_offers.ask || g_offers.ask(title, question))); }
// Characters the game does not sell for money, although it knows a product for them. Some are unlocked during an event. The others have a product marked as not for money: the game
// shows its price, but breaks when it is bought. Without the product they cost dynamite, as they do on a phone.
bool not_sold(const std::string& id) {
    static const char* const names[] = {"bright_angela", "god_of_war_ben", "chang_e_angela", "hanfu_angela", "mooncake_ginger", "tang_suit_ginger", "toadstool_angela",
        "captain.tom", "carnival_tom", "cyclist.angela", "goalkeeper.ginger", "pirate.angela", "xmas.ginger", "flower_becca.reward", "soldier_tom.reward"};
    const size_t at = id.find(".unlock."); return at != std::string::npos && std::find(std::begin(names), std::end(names), id.substr(at + 8)) != std::end(names);
}
constexpr int64_t kMoment = 100'000'000;   // the game expects answers after the call has returned, never during it
}  // namespace

// Without a connection the game neither shows ads nor sells anything, so it is told there is one. It can still not reach anything: sockets always fail here.
void open_offers(Machine& m) {
    if (g_offers.ads == Offer::Off && g_offers.purchases == Offer::Off) return;
    const ElfImage* img = m.image("libil2cpp.so"); if (!img) return;
    auto& mem = m.mem(); const uint64_t at = img->base + 0x30ca5cc;   // Application.get_internetReachability
    const bool ok = mem.read<uint32_t>(at) == 0xA9BF4FFEu && mem.read<uint32_t>(at + 4) == 0xF0004513u;
    if (ok) { mem.write<uint32_t>(at, 0x52800040u); mem.write<uint32_t>(at + 4, 0xD65F03C0u); m.invalidate_code(at, 8); }   // 2: over a local network
    // PurchaseManager.GetValidPurchasePacks: sells only what the settings from the server list. Ask that only of consumables (shop_packs), whose amounts are in that list; the rest
    // (characters, worlds, passes) needs nothing from it.
    const uint64_t list = img->base + 0x283e038;
    if (g_offers.purchases != Offer::Off && mem.read<uint32_t>(list) == 0x3940E268u) { mem.write<uint32_t>(list, 0x3940A288u); m.invalidate_code(list, 4); }   // RequireBackendIapPack -> IapPack.IsConsumable
    // Places that wait for the server's settings to have arrived before they offer anything. Those settings are ours, and there from the start: the shop's special offers (ShopConfigurationManager
    // .ParseBackendConfiguration) and outfit sets (ShopState.InitCharacterOfferData), and the price button below a character (CharacterSelectionState.SetGridAndStoreDataReady, twice).
    const std::pair<uint64_t, uint32_t> waits[] = {{0x2ae6ca4, 0x97FB78F0u}, {0x2de3d38, 0x97EF84CBu}, {0x2dc64e4, 0x97EFFAE0u}, {0x2dc652c, 0x97EFFACEu}};
    if (g_offers.purchases != Offer::Off) for (auto [where, was] : waits) if (const uint64_t call = img->base + where; mem.read<uint32_t>(call) == was) { mem.write<uint32_t>(call, 0x52800020u); m.invalidate_code(call, 4); }
    // PurchaseCharacterState.CanOpenMasterPopup: the full-page advert for an outfit, whose pictures were on the server. It takes the branch for "Character offer not set up properly!".
    if (const uint64_t advert = img->base + 0x2e3a714; mem.read<uint32_t>(advert) == 0x370001C0u) { mem.write<uint32_t>(advert, 0x1400000Eu); m.invalidate_code(advert, 4); }
    // RewardManager.ProcessLavaPass: ignores a purchase when the game thinks the pass is already bought. It remembers that from one event to the next without showing it, so the
    // next event's pass could not be activated. The only way to get here is the pass's buy button, so always activate it.
    if (const uint64_t skip = img->base + 0x2afe880; g_offers.purchases != Offer::Off && mem.read<uint32_t>(skip) == 0x35000068u) { mem.write<uint32_t>(skip, 0xD503201Fu); m.invalidate_code(skip, 4); }
    std::fprintf(stderr, "[offers] ads and purchases: %s\n", ok ? "on" : "not possible in this game build");
}

// What the shop's packs hold. The diamond vault is left out on purpose: without a pack it costs dynamite, as it does on a phone.
// The dynamite amounts are the game's own (it has a list for stores without payments); the others are this project's.
std::string shop_packs() {
    struct Pack { const char *id, *holds; int amount; };
    static const Pack kPacks[] = {{"dynamite.pack", "dynamite", 30}, {"dynamite.batch", "dynamite", 80}, {"dynamite.pile", "dynamite", 220}, {"dynamite.box", "dynamite", 450}, {"dynamite.crate", "dynamite", 1500},
        {"dynamite.truck", "dynamite", 5400}, {"diamonds.small", "diamond", 10}, {"diamonds.medium", "diamond", 30}, {"diamonds.large", "diamond", 80}, {"obstaclearena.tickets.small", "obstacle-arena-ticket", 3},
        {"obstaclearena.tickets.medium", "obstacle-arena-ticket", 10}, {"obstaclearena.tickets.large", "obstacle-arena-ticket", 25}, {"saveme.bonus1", "dynamite", 30}};
    json out = json::array();
    for (const Pack& p : kPacks) for (const char* kind : {"", ".upsale"}) {   // .upsale is the bigger one offered in its place. The same packs also exist at other prices, which would only show each one twice
        const std::string id = "com.outfit7.talkingtomgoldrun." + std::string(p.id) + kind; const int amount = std::string(kind) == ".upsale" ? p.amount * 3 / 2 : p.amount;
        out.push_back({{"iId", id}, {"id", id}, {"t", "IAP"}, {"pRs", {{{"t", "CURRENCY"}, {"v", p.holds}, {"a", amount}, {"c", true}}}}});
    }
    return out.dump();
}

void install_offers(Jvm& jvm, PostTask post, SendMessage send) {
    using V = Jvm::Value; using Args = std::vector<Jvm::Value>;
    const std::string ads = "com/outfit7/engine/inventory/InventoryBinding", shop = "com/outfit7/engine/billing/BillingBinding";
    auto text = [](Jvm& j, uint64_t handle) { auto* o = j.get(handle); return o ? o->s : std::string(); };
    auto tell = [post, send](const char* method, std::string payload, int64_t after = kMoment) { post(after, [send, method, payload] { send("NativeInterface", method, payload.c_str()); }); };

    // Rewarded videos: always one ready, and "watching" it is the question.
    jvm.register_method(ads, "loadRewardedAd", "()V", [tell](Jvm&, uint64_t, Args&) { if (g_offers.ads != Offer::Off) tell("_OnRewardedAdLoaded", ""); return V{}; });
    jvm.register_method(ads, "showRewardedAd", "()V", [post, tell](Jvm&, uint64_t, Args&) {
        g_patch_soon = 20; post(3 * kMoment, [tell] {   // the game's waiting page stays behind the question, so it needs a moment to be laid out for the window
            const bool yes = accepted(g_offers.ads, "Ad reward", "Claim the ad reward?");
            std::fprintf(stderr, "[offers] ad reward: %s\n", yes ? "claimed" : "declined");
            tell("_OnRewardedAdClosed", json{{"result", "success"}, {"reward", yes}, {"adProvider", "local"}}.dump()); });
        return V{}; });

    // The shop: every product exists and is free.
    jvm.register_method(shop, "isStoreAvailable", "()Z", [](Jvm&, uint64_t, Args&) { V v; v.i = 1; return v; });
    jvm.register_method(shop, "isPaidUser", "()Z", [](Jvm&, uint64_t, Args&) { return V{}; });
    jvm.register_method(shop, "startLoadingStoreDataWithType", "(Ljava/lang/String;)V", [text, tell](Jvm& j, uint64_t, Args& a) {
        if (g_offers.purchases == Offer::Off || a.empty()) return V{};
        const json asked = json::parse(text(j, a[0].i), nullptr, false); json list = json::array();
        if (asked.is_array()) for (auto& p : asked) if (p.is_object() && p.contains("id") && p["id"].is_string() && !not_sold(p["id"].get<std::string>())) list.push_back({{"id", p["id"]}, {"formattedPrice", "FREE"}, {"price", 0.0}, {"currencyId", "USD"}, {"subscribed", false}, {"pending", false}});
        std::fprintf(stderr, "[offers] shop: %d items, all free\n", int(list.size())); tell("_OnStoreDataLoad", list.dump()); return V{}; });
    auto buy = [text, post, tell](Jvm& j, uint64_t, Args& a) {
        const std::string id = a.empty() ? "" : text(j, a[0].i);
        post(kMoment, [id, tell] {
            const bool yes = accepted(g_offers.purchases, "Purchase", "Claim \"" + product_name(id) + "\" for free?");
            std::fprintf(stderr, "[offers] %s: %s\n", id.c_str(), yes ? "claimed" : "declined");
            const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
            if (yes) tell("_OnBuyComplete", json{{"id", id}, {"transactionId", "local-" + std::to_string(stamp)}, {"price", 0.0}, {"currencyId", "USD"}}.dump());
            else tell("_OnBuyFail", json{{id, "CANCELED"}}.dump()); });
        return V{}; };
    for (const char* sig : {"(Ljava/lang/String;)V", "(Ljava/lang/String;Ljava/lang/String;)V", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V"}) jvm.register_method(shop, "startBuying", sig, buy);
    for (const char* sig : {"(Ljava/lang/String;)V", "(Ljava/lang/String;Ljava/lang/String;)V"}) jvm.register_method(shop, "confirmPurchaseProcessed", sig, [text](Jvm& j, uint64_t, Args& a) { std::fprintf(stderr, "[offers] delivered: %s\n", a.empty() ? "" : text(j, a[0].i).c_str()); return V{}; });
}
}  // namespace gru
