// The debug menu's cheats: balances and the score multiplier, changed through the game's own code.
#pragma once
#include <array>

namespace gru {
struct CheatItem { const char* name; const char* id_field; };   // id_field: where TtgrCurrencyManager keeps the currency's id; none for the multiplier
inline constexpr std::array<CheatItem, 9> kCheatItems{{
    {"Gold Bars", "GoldBarCurrencyId"}, {"Diamonds", "DiamondCurrencyId"}, {"Dynamite", "DynamiteCurrencyId"}, {"Event Tokens", "TokenCurrencyId"},
    {"Magnet Tokens", "MagnetCurrencyId"}, {"Helmet Tokens", "HelmetCurrencyId"}, {"Plane Tokens", "PlaneCurrencyId"}, {"Double Bar Tokens", "DoublerCurrencyId"}, {"Multiplier", nullptr}}};
struct CheatGroup { const char* name; int first, count; };   // how the Statistics tab lists them
inline constexpr std::array<CheatGroup, 3> kCheatGroups{{{"Currency", 0, 4}, {"Upgrades", 4, 4}, {"Other", 8, 1}}};
using CheatValues = std::array<long long, kCheatItems.size()>;   // -1: not readable (the game is still starting, or has no such thing)
}  // namespace gru
