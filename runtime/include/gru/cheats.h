// The debug menu's cheats: balances and the score multiplier, changed through the game's own code.
#pragma once
#include <array>

namespace gru {
// id_field: where TtgrCurrencyManager keeps the currency's id. The others are numbers in the player's data (TtgrUser): the field's name, its size and its range.
struct CheatItem { const char* name; const char* id_field; const char* user_field = nullptr; bool wide = false; long long least = 0, most = 999999999; };
inline constexpr std::array<CheatItem, 10> kCheatItems{{
    {"金条", "GoldBarCurrencyId"}, {"钻石", "DiamondCurrencyId"}, {"炸药", "DynamiteCurrencyId"}, {"活动代币", "TokenCurrencyId"},
    {"磁铁代币", "MagnetCurrencyId"}, {"头盔代币", "HelmetCurrencyId"}, {"飞机代币", "PlaneCurrencyId"}, {"双倍金条代币", "DoublerCurrencyId"}, 
    {"分数倍率", nullptr, "Multiplier", false, 1, 9999}, {"最高分", nullptr, "HighScore", true, 0, 999999999999}}};
struct CheatGroup { const char* name; int first, count; };   // how the Statistics tab lists them
inline constexpr std::array<CheatGroup, 3> kCheatGroups{{{"货币", 0, 4}, {"升级道具", 4, 4}, {"其他", 8, 2}}};
using CheatValues = std::array<long long, kCheatItems.size()>;   // -1: not readable (the game is still starting, or has no such thing)
}  // namespace gru
