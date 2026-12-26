// The debug menu: a Dear ImGui panel drawn into the game's own finished frame (F1), for giving yourself currency and setting the multiplier.
// The drawing code asks for nothing from the game itself: the player feeds it input and picks up what was asked for.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "gru/cheats.h"
#include "gru/items.h"
#include "gru/misc.h"
#include "gru/summon.h"
#include <vulkan/vulkan_core.h>

namespace gru {
class GlHost;
namespace overlay {

struct Change { int item; long long amount; bool set; };
enum class Key { Backspace, Delete, Left, Right, Home, End, Enter, Tab };

void set_open(bool open);
bool open();
// Input, in the game's own picture coordinates. Any thread.
void mouse_move(float x, float y);
void mouse_button(bool down);
void wheel(float steps);
void character(uint32_t codepoint);
void key(Key k);
bool over(float x, float y);    // is that point on the menu?
bool wants_text();              // is a number being typed?
// What was asked for since the last call, and the balances to show.
std::vector<Change> changes();
void show(const CheatValues& now);
struct SummonRequest { Summon what; int world; };
std::vector<SummonRequest> summons();
void show_summon(const SummonState& now);
struct ItemRequest { int kind; std::string id; };
std::vector<ItemRequest> gifts();
void show_items(const ItemState& now);
MiscSettings misc();   // the Misc tab's switches as they are now

// Drawing, on the thread that presents. Does nothing while the menu is closed.
void draw_gl(GlHost& host, int width, int height);
struct VulkanFrame {
    VkInstance instance; VkPhysicalDevice physical; VkDevice device; VkQueue queue; uint32_t family;
    VkSwapchainKHR swapchain; VkFormat format; VkExtent2D extent; const std::vector<VkImage>* images; uint32_t index;
    const VkSemaphore* waits; uint32_t wait_count;   // the present's semaphores: waited on and signalled again, so the present still waits for them
};
void draw_vulkan(const VulkanFrame& f);

// Shared by the two renderers (overlay.cpp).
// Surface pixels per window pixel (the render quality). The menu is sized by the window, so that setting does not change it.
void set_render_scale(float scale);

namespace detail {
void init_context();
bool prepare(int width, int height);       // sizes the menu for the surface; true if the font was remade and needs uploading again
void begin_frame(int width, int height);   // takes the queued input, builds the menu
// The Diagnostics tab (diagnostics.cpp).
void diagnostics_renderer(const std::string& gpu, const std::string& api);
void diagnostics_window(int width, int height);   // the window's own size, which the picture being drawn can be larger than
void diagnostics_frame();   // once for every frame the menu is drawn on
void diagnostics_tab();
}  // namespace detail
}  // namespace overlay
}  // namespace gru
