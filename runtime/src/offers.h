// Stand-ins for the game's ad and shop plugins on the Java side (InventoryBinding, BillingBinding).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include "gru/android_java.h"

namespace gru {
using PostTask = std::function<void(int64_t delay_ns, std::function<void()>)>;
using SendMessage = std::function<void(const char* object, const char* method, const char* payload)>;
void install_offers(Jvm& jvm, PostTask post, SendMessage send);
std::string shop_packs();   // for the game's settings: what each pack that can be bought again and again holds
}  // namespace gru
