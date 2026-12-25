#pragma once
// Vulkan pass-through: the engine's Vulkan calls go straight to the host's Vulkan driver (vulkan-1.dll on Windows).
// The guest (ARM64) and host (x86-64) lay Vulkan structs out identically, so only the pointer values inside them need rewriting.
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <unordered_set>
#include <vector>
#include "gru/gles.h"
#include "gru/varargs.h"
#include <vulkan/vulkan_core.h>

namespace gru {

// Rewrites guest pointers inside structs to host pointers for the length of one call, then puts the guest values back.
// Guest memory is host-backed, so data the driver writes lands in guest memory directly; only pointers need translating.
class VkCtx {
public:
    explicit VkCtx(Machine& mm) : m(mm) {}
    ~VkCtx() { for (auto it = undo_.rbegin(); it != undo_.rend(); ++it) std::memcpy(it->addr, &it->old, it->size); }
    VkCtx(const VkCtx&) = delete; VkCtx& operator=(const VkCtx&) = delete;
    Machine& m;

    // The 8-byte pointer stored at `slot` becomes a host pointer (restored on destruction). Returns it.
    void* tr_slot(const void* const* slot) {
        auto* p = reinterpret_cast<uint64_t*>(const_cast<void*>(reinterpret_cast<const void*>(slot)));
        uint64_t g = *p; if (!g) return nullptr;
        if (!done_.insert(p).second) return reinterpret_cast<void*>(g);
        void* h = host_ptr(m, g); patch(p, reinterpret_cast<uint64_t>(h)); return h;
    }
    template <class T> T* tr(T* const& member) { return static_cast<T*>(tr_slot(reinterpret_cast<const void* const*>(&member))); }
    template <class T> void patch(T* addr, std::type_identity_t<T> value) {
        static_assert(sizeof(T) <= 8, "patch is for scalars and pointers");
        Undo u{addr, sizeof(T), 0}; std::memcpy(&u.old, addr, sizeof(T)); undo_.push_back(u); std::memcpy(addr, &value, sizeof(T));
    }
    void missing(const char* name);
    void unknown_struct(int stype);
private:
    struct Undo { void* addr; size_t size; uint64_t old; };
    std::vector<Undo> undo_; std::unordered_set<uint64_t*> done_;
};

bool vk_trace_on();   // GRU_VKLOG=1 logs every Vulkan call and its result
void vk_trace(const char* name, uint64_t ret, const uint64_t* args);
void* vk_host_proc(const char* name);   // host command by name (through the loader), or null

template <class F> struct VkProc {
    F f = nullptr;
    bool get(const char* name) { if (!f) f = reinterpret_cast<F>(vk_host_proc(name)); return f != nullptr; }
};

VKAPI_ATTR VkBool32 VKAPI_CALL gru_vk_debug_utils_cb(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT*, void*);
VKAPI_ATTR VkBool32 VKAPI_CALL gru_vk_debug_report_cb(VkDebugReportFlagsEXT, VkDebugReportObjectTypeEXT, uint64_t, size_t, int32_t, const char*, const char*, void*);

void vk_fix_chain(VkCtx& c, const void* const* slot);   // rewrites the struct at *slot and its pNext chain
const uint8_t* vk_mapped_buffer_data(uint64_t buffer, uint64_t offset);   // host pointer to byte `offset` of a buffer whose memory is mapped, else null
VkDevice vk_device();
VkPhysicalDevice vk_physical_device();
void gpu_time_start_os_counters();   // debug mode, Windows: logs what Windows itself reports for this process
void install_gpu_time_vk(Machine& M);   // debug mode: GPU time per frame from timestamps (gpu_time.cpp)
void install_vk_scale(Machine& M, bool has_window);   // render quality: the game draws larger and the host shrinks it (vk_scale.cpp)
void set_vulkan_present(int pref);   // frame-rate limit above the display rate: 1 = mailbox (else immediate), 2 = immediate (else mailbox), 0 = what the game asks for
void set_vulkan_render_scale(float scale);   // 1 = off; before the Vulkan shims are installed
void install_vk_astc(Machine& M);   // ASTC textures decoded on the host (vk_astc.cpp)
void install_vk_generated(Machine& M);   // generated from vk.xml
void install_vulkan(Machine& M);         // generated shims plus the hand-written ones (instance, surface, mapped memory)
bool vulkan_wanted();                    // true when the Vulkan renderer was chosen (GRU_GRAPHICS=vulkan)
void set_outline(float x0, float y0, float x1, float y1, bool on);   // a thin rectangle drawn on the finished frame, around what has the keyboard's or gamepad's focus; coordinates 0..1 from the top left
bool outline_box(int width, int height, int box[4], int& thick);     // where it goes on a picture of that size (left, top, right, bottom), for every renderer; false: there is none
void set_vulkan_window_size(int width, int height);   // the window was resized
void set_vulkan_window(void* hwnd, int width, int height);   // Windows: the launcher's window; headless otherwise

}  // namespace gru
