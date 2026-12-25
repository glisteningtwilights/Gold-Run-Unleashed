// The debug menu's cheats: balances and the score multiplier, changed through the game's own code.
#pragma once
#include <array>

namespace gru {
struct CheatItem { const char* name; const char* id_field; };   // id_field: where TtgrCurrencyManager keeps the currency's id; none for the multiplier
inline constexpr std::array<CheatItem, 9> kCheatItems{{
    {"Gold bars", "GoldBarCurrencyId"}, {"Diamonds", "DiamondCurrencyId"}, {"Dynamite", "DynamiteCurrencyId"}, {"Event tokens", "TokenCurrencyId"},
    {"Magnets", "MagnetCurrencyId"}, {"Helmets", "HelmetCurrencyId"}, {"Planes", "PlaneCurrencyId"}, {"2x gold", "DoublerCurrencyId"}, {"Multiplier", nullptr}}};
using CheatValues = std::array<long long, kCheatItems.size()>;   // -1: not readable (the game is still starting, or has no such thing)
}  // namespace gru
