// Vulkan pass-through: the hand-written parts. The commands themselves are generated (vk_generated.cpp); what lives here is what cannot be a plain forward:
// finding the host driver, the Android surface becoming a window surface, extension lists, mapped memory, and the loader's proc-address calls.
#include "gru/vk.h"
#include "gru/android_java.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <xmmintrin.h>
#include <algorithm>
#include <map>
#include <utility>
#include <string>
#include <unordered_map>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <vulkan/vulkan_win32.h>
#else
#include <dlfcn.h>
#endif

namespace gru {

namespace {
void* g_lib = nullptr;
PFN_vkGetInstanceProcAddr g_gipa = nullptr;
VkInstance g_instance = VK_NULL_HANDLE;
void* g_child_window = nullptr; int g_win_w = 540, g_win_h = 960;
constexpr uint64_t kOk = 0;

bool load_host() {
    if (g_gipa) return true;
#ifdef _WIN32
    g_lib = reinterpret_cast<void*>(LoadLibraryA("vulkan-1.dll"));
    if (g_lib) g_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(reinterpret_cast<HMODULE>(g_lib), "vkGetInstanceProcAddr"));
#else
    g_lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (g_lib) g_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(g_lib, "vkGetInstanceProcAddr"));
#endif
    if (!g_gipa) std::fprintf(stderr, "[vk] the host has no Vulkan loader\n");
    return g_gipa != nullptr;
}

// The surface extension the host offers in place of Android's.
const char* host_surface_ext() {
#ifdef _WIN32
    return "VK_KHR_win32_surface";
#else
    return "VK_EXT_headless_surface";
#endif
}

uint64_t ret32(VkResult r) { return uint64_t(uint32_t(r)); }

// The two-call enumeration idiom over a list we built ourselves.
template <class T> VkResult give(Machine& m, const std::vector<T>& list, uint64_t g_count, uint64_t g_props) {
    auto* count = static_cast<uint32_t*>(host_ptr(m, g_count)); auto* props = static_cast<T*>(host_ptr(m, g_props));
    if (!count) return VK_ERROR_INITIALIZATION_FAILED;
    if (!props) { *count = uint32_t(list.size()); return VK_SUCCESS; }
    uint32_t n = std::min<uint32_t>(*count, uint32_t(list.size())); for (uint32_t i = 0; i < n; i++) props[i] = list[i];
    VkResult r = n < list.size() ? VK_INCOMPLETE : VK_SUCCESS; *count = n; return r;
}

std::vector<VkExtensionProperties> host_extensions(const char* layer, VkPhysicalDevice pd) {
    std::vector<VkExtensionProperties> v; uint32_t n = 0;
    if (pd) {
        VkProc<PFN_vkEnumerateDeviceExtensionProperties> f; if (!f.get("vkEnumerateDeviceExtensionProperties")) return v;
        if (f.f(pd, layer, &n, nullptr) != VK_SUCCESS) return v; v.resize(n); f.f(pd, layer, &n, v.data());
    } else {
        VkProc<PFN_vkEnumerateInstanceExtensionProperties> f; if (!f.get("vkEnumerateInstanceExtensionProperties")) return v;
        if (f.f(layer, &n, nullptr) != VK_SUCCESS) return v; v.resize(n); f.f(layer, &n, v.data());
    }
    v.resize(n); return v;
}

struct MemInfo { uint64_t size = 0, guest = 0, mapped_at = 0; bool mapped = false; uint8_t* host = nullptr; uint64_t host_off = 0; };
struct BufBind { uint64_t memory = 0, offset = 0; };
std::unordered_map<uint64_t, BufBind> g_buffers;
VkDevice g_device = VK_NULL_HANDLE; VkPhysicalDevice g_phys = VK_NULL_HANDLE;
std::unordered_map<uint64_t, MemInfo>& mem_infos() { static std::unordered_map<uint64_t, MemInfo> t; return t; }

// Shows the driver's mapped pointer at a guest address and returns that address.
uint64_t expose_mapping(Machine& m, uint64_t memory, uint64_t offset, uint64_t size, void* host) {
    MemInfo& mi = mem_infos()[memory];
    if (size == VK_WHOLE_SIZE) size = mi.size > offset ? mi.size - offset : 0x1000;
    if (!mi.guest) mi.guest = m.reserve_range(std::max<uint64_t>(mi.size, offset + size) + 0x1000);
    if (!mi.guest) return 0;
    if (mi.mapped) m.mem().remove_overlay(mi.mapped_at);
    mi.mapped_at = mi.guest + offset; mi.mapped = true; mi.host = static_cast<uint8_t*>(host); mi.host_off = offset;
    m.mem().overlay(mi.mapped_at, static_cast<uint8_t*>(host), size);
    return mi.mapped_at;
}
void drop_mapping(Machine& m, uint64_t memory) {
    auto it = mem_infos().find(memory); if (it == mem_infos().end() || !it->second.mapped) return;
    m.mem().remove_overlay(it->second.mapped_at); it->second.mapped = false; it->second.host = nullptr;
}

int g_log_budget = 300;

// ---- development aid: GRU_VK_SHOT=<file prefix>,<every N presents> saves swapchain images as PPM files (the Vulkan counterpart of the F12 capture)
struct Shots {
    VkDevice device = VK_NULL_HANDLE; VkPhysicalDevice phys = VK_NULL_HANDLE; std::map<uint64_t, uint32_t> queue_family; std::map<uint64_t, std::vector<VkImage>> images;
    std::map<uint64_t, std::pair<VkFormat, VkExtent2D>> info; std::string prefix; int every = 0; long presents = 0, saved = 0;
    VkCommandPool pool = VK_NULL_HANDLE; uint32_t pool_family = ~0u;
};
Shots& shots() { static Shots s; return s; }

void save_shot(VkQueue queue, VkSwapchainKHR sc, uint32_t index) {
    Shots& S = shots(); auto im = S.images.find(uint64_t(sc)); auto inf = S.info.find(uint64_t(sc));
    if (!S.device || im == S.images.end() || inf == S.info.end() || index >= im->second.size()) { std::fprintf(stderr, "[vk] screenshot skipped: device %d images %d info %d index %u\n", S.device != nullptr, im != S.images.end(), inf != S.info.end(), index); return; }
    VkProc<PFN_vkCreateBuffer> createBuffer; VkProc<PFN_vkGetBufferMemoryRequirements> bufReq; VkProc<PFN_vkAllocateMemory> allocMem; VkProc<PFN_vkBindBufferMemory> bind;
    VkProc<PFN_vkMapMemory> map; VkProc<PFN_vkGetPhysicalDeviceMemoryProperties> memProps; VkProc<PFN_vkCreateCommandPool> createPool; VkProc<PFN_vkAllocateCommandBuffers> allocCb;
    VkProc<PFN_vkBeginCommandBuffer> begin; VkProc<PFN_vkEndCommandBuffer> end; VkProc<PFN_vkCmdPipelineBarrier> barrier; VkProc<PFN_vkCmdCopyImageToBuffer> copy; VkProc<PFN_vkQueueSubmit> submit;
    VkProc<PFN_vkQueueWaitIdle> idle; VkProc<PFN_vkDestroyBuffer> destroyBuffer; VkProc<PFN_vkFreeMemory> freeMem; VkProc<PFN_vkFreeCommandBuffers> freeCb;
    if (!(createBuffer.get("vkCreateBuffer") && bufReq.get("vkGetBufferMemoryRequirements") && allocMem.get("vkAllocateMemory") && bind.get("vkBindBufferMemory") && map.get("vkMapMemory") && memProps.get("vkGetPhysicalDeviceMemoryProperties") &&
          createPool.get("vkCreateCommandPool") && allocCb.get("vkAllocateCommandBuffers") && begin.get("vkBeginCommandBuffer") && end.get("vkEndCommandBuffer") && barrier.get("vkCmdPipelineBarrier") && copy.get("vkCmdCopyImageToBuffer") &&
          submit.get("vkQueueSubmit") && idle.get("vkQueueWaitIdle") && destroyBuffer.get("vkDestroyBuffer") && freeMem.get("vkFreeMemory") && freeCb.get("vkFreeCommandBuffers"))) return;
    const VkExtent2D ext = inf->second.second; const VkFormat fmt = inf->second.first; const VkDeviceSize bytes = VkDeviceSize(ext.width) * ext.height * 4;
    uint32_t family = S.queue_family.count(uint64_t(queue)) ? S.queue_family[uint64_t(queue)] : 0;
    idle.f(queue);   // everything the game submitted for this frame is finished
    if (!S.pool || S.pool_family != family) { VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pi.queueFamilyIndex = family; if (createPool.f(S.device, &pi, nullptr, &S.pool) != VK_SUCCESS) return; S.pool_family = family; }
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = bytes; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE; VkBuffer buf;
    if (createBuffer.f(S.device, &bi, nullptr, &buf) != VK_SUCCESS) return;
    VkMemoryRequirements req; bufReq.f(S.device, buf, &req); VkPhysicalDeviceMemoryProperties mp; memProps.f(S.phys, &mp); uint32_t type = ~0u;
    for (uint32_t t = 0; t < mp.memoryTypeCount; t++) if ((req.memoryTypeBits >> t & 1) && (mp.memoryTypes[t].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) == (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) { type = t; break; }
    VkDeviceMemory mem = VK_NULL_HANDLE; void* p = nullptr;
    if (type != ~0u) { VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = req.size; ai.memoryTypeIndex = type; if (allocMem.f(S.device, &ai, nullptr, &mem) == VK_SUCCESS && bind.f(S.device, buf, mem, 0) == VK_SUCCESS) map.f(S.device, mem, 0, VK_WHOLE_SIZE, 0, &p); }
    if (p) {
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ca.commandPool = S.pool; ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ca.commandBufferCount = 1; VkCommandBuffer cb;
        if (allocCb.f(S.device, &ca, &cb) == VK_SUCCESS) {
            VkCommandBufferBeginInfo bg{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bg.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT; begin.f(cb, &bg);
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.image = im->second[index]; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; b.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT; b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            b.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.f(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
            VkBufferImageCopy r{}; r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; r.imageExtent = {ext.width, ext.height, 1};
            copy.f(cb, b.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &r);
            std::swap(b.oldLayout, b.newLayout); std::swap(b.srcAccessMask, b.dstAccessMask);
            barrier.f(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
            end.f(cb); VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
            if (submit.f(queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS) {
                idle.f(queue); const bool bgra = fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB; const uint8_t* px = static_cast<const uint8_t*>(p);
                std::string name = S.prefix + "." + std::to_string(++S.saved) + ".ppm"; if (FILE* f = std::fopen(name.c_str(), "wb")) {
                    std::fprintf(f, "P6\n%u %u\n255\n", ext.width, ext.height);
                    for (size_t i = 0; i < size_t(ext.width) * ext.height; i++) { uint8_t rgb[3] = {px[i * 4 + (bgra ? 2 : 0)], px[i * 4 + 1], px[i * 4 + (bgra ? 0 : 2)]}; std::fwrite(rgb, 1, 3, f); }
                    std::fclose(f); std::fprintf(stderr, "[vk] saved %s\n", name.c_str()); }
            }
            freeCb.f(S.device, S.pool, 1, &cb);
        }
    }
    destroyBuffer.f(S.device, buf, nullptr); if (mem) freeMem.f(S.device, mem, nullptr);
}
}  // namespace

const uint8_t* vk_mapped_buffer_data(uint64_t buffer, uint64_t offset) {
    auto b = g_buffers.find(buffer); if (b == g_buffers.end()) return nullptr;
    auto m = mem_infos().find(b->second.memory); if (m == mem_infos().end() || !m->second.mapped || !m->second.host) return nullptr;
    uint64_t at = b->second.offset + offset; if (at < m->second.host_off) return nullptr;
    return m->second.host + (at - m->second.host_off);
}
VkDevice vk_device() { return g_device; }
VkPhysicalDevice vk_physical_device() { return g_phys; }

void* vk_host_proc(const char* name) {
    if (!load_host()) return nullptr;
    if (std::strcmp(name, "vkGetInstanceProcAddr") == 0) return reinterpret_cast<void*>(g_gipa);
    return reinterpret_cast<void*>(g_gipa(g_instance, name));
}

void VkCtx::missing(const char* name) { static std::unordered_map<std::string, int> seen; if (seen[name]++ == 0) std::fprintf(stderr, "[vk] the host has no %s\n", name); }
void VkCtx::unknown_struct(int stype) { static std::unordered_map<int, int> seen; if (seen[stype]++ == 0) std::fprintf(stderr, "[vk] a pNext struct of type %d is not supported and was dropped\n", stype); }

VKAPI_ATTR VkBool32 VKAPI_CALL gru_vk_debug_utils_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* d, void*) {
    if (sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT && g_log_budget-- > 0 && d) std::fprintf(stderr, "[vk] %s\n", d->pMessage ? d->pMessage : "");
    return VK_FALSE;
}
VKAPI_ATTR VkBool32 VKAPI_CALL gru_vk_debug_report_cb(VkDebugReportFlagsEXT flags, VkDebugReportObjectTypeEXT, uint64_t, size_t, int32_t, const char*, const char* msg, void*) {
    if ((flags & (VK_DEBUG_REPORT_ERROR_BIT_EXT | VK_DEBUG_REPORT_WARNING_BIT_EXT)) && g_log_budget-- > 0) std::fprintf(stderr, "[vk] %s\n", msg ? msg : "");
    return VK_FALSE;
}

bool vk_trace_on() { static const bool on = std::getenv("GRU_VKLOG") != nullptr; return on; }
void vk_trace_pre(const char* name) { static const bool pre = std::getenv("GRU_VKLOG") && std::getenv("GRU_VKLOG")[0] == '2'; if (pre) { std::fprintf(stderr, "[vkcall>] %s\n", name); std::fflush(stderr); } }
void vk_dump_create_device(const VkDeviceCreateInfo* ci) {
    if (!ci) { std::fprintf(stderr, "[vk] device info: null\n"); return; }
    std::fprintf(stderr, "[vk] device info %p: flags %u, queues %u at %p, layers %u at %p, extensions %u at %p, features %p\n", (const void*)ci, ci->flags, ci->queueCreateInfoCount, (const void*)ci->pQueueCreateInfos,
        ci->enabledLayerCount, (const void*)ci->ppEnabledLayerNames, ci->enabledExtensionCount, (const void*)ci->ppEnabledExtensionNames, (const void*)ci->pEnabledFeatures);
    int n = 0; for (const auto* b = static_cast<const VkBaseInStructure*>(ci->pNext); b && n < 64; b = b->pNext, n++) std::fprintf(stderr, "[vk]   chain node %p sType %d next %p\n", (const void*)b, int(b->sType), (const void*)b->pNext);
    for (uint32_t i = 0; i < ci->queueCreateInfoCount && i < 8; i++) { const auto& q = ci->pQueueCreateInfos[i]; std::fprintf(stderr, "[vk]   queue %u: sType %d pNext %p flags %u family %u count %u priorities %p\n", i, int(q.sType), q.pNext, q.flags, q.queueFamilyIndex, q.queueCount, (const void*)q.pQueuePriorities); }
    for (uint32_t i = 0; i < ci->enabledLayerCount && i < 8; i++) std::fprintf(stderr, "[vk]   layer %u at %p\n", i, (const void*)ci->ppEnabledLayerNames[i]);
    for (uint32_t i = 0; i < ci->enabledExtensionCount && i < 64; i++) std::fprintf(stderr, "[vk]   extension %u at %p\n", i, (const void*)ci->ppEnabledExtensionNames[i]);
    std::fflush(stderr);
}
void vk_trace(const char* name, uint64_t ret, const uint64_t* a) { std::fprintf(stderr, "[vkcall] %s(0x%llx, 0x%llx, 0x%llx) -> %d\n", name, (unsigned long long)a[0], (unsigned long long)a[1], (unsigned long long)a[2], int(uint32_t(ret))); }

bool vulkan_wanted() {
    static const bool want = graphics_backend() == "native-vulkan" || (std::getenv("GRU_GRAPHICS") && std::string(std::getenv("GRU_GRAPHICS")) == "vulkan");
    return want;
}
void set_vulkan_window(void* hwnd, int width, int height) { g_child_window = hwnd; g_win_w = width; g_win_h = height; }

void install_vulkan(Machine& M) {
    if (!load_host()) return;
    std::fprintf(stderr, "[vk] Vulkan pass-through: the engine's Vulkan calls go to the host driver\n");
    install_vk_generated(M);

    // ---- the loader's lookup calls: the game gets its own entry points, which forward to the driver
    auto exposed = [](Machine& m, const std::string& name, VkDevice dev) -> uint64_t {
        if (name.compare(0, 2, "vk") != 0 || !m.shim(name)) return 0;
        if (name == "vkCreateAndroidSurfaceKHR") return m.stub_for(name);
        if (dev) { VkProc<PFN_vkGetDeviceProcAddr> g; if (g.get("vkGetDeviceProcAddr") && !g.f(dev, name.c_str())) return 0; }
        else if (!vk_host_proc(name.c_str())) return 0;
        return m.stub_for(name);
    };
    M.add_shim("vkGetInstanceProcAddr", [exposed](Machine& m, const uint64_t* a) { return exposed(m, a[1] ? m.cstr(a[1]) : std::string(), VK_NULL_HANDLE); });
    M.add_shim("vkGetDeviceProcAddr", [exposed](Machine& m, const uint64_t* a) { return exposed(m, a[1] ? m.cstr(a[1]) : std::string(), reinterpret_cast<VkDevice>(a[0])); });

    // ---- instance: Android's surface extension becomes the host's, layers are dropped, and the handle is remembered for command lookup
    M.add_shim("vkCreateInstance", [](Machine& m, const uint64_t* a) -> uint64_t {
#ifdef _WIN32
        {   // OBS's capture layer (graphics-hook64.dll) crashes inside vkCreateDevice on this path (null read at +0xe3e4). Cause not found yet, so it is off by default. GRU_VK_KEEP_LAYERS=1 leaves it on, for testing.
            static int instances = 0; static const bool user_set = std::getenv("DISABLE_VULKAN_OBS_CAPTURE") != nullptr;   // a value the user set stays as it is
            if (!user_set) _putenv(std::getenv("GRU_VK_KEEP_LAYERS") ? "DISABLE_VULKAN_OBS_CAPTURE=" : "DISABLE_VULKAN_OBS_CAPTURE=1");
            std::fprintf(stderr, "[vk] instance %d: OBS capture layer %s\n", instances, user_set ? "as set by the user" : (std::getenv("DISABLE_VULKAN_OBS_CAPTURE") ? "off" : "on")); instances++; }
#endif
        VkCtx c(m); const void* slot = reinterpret_cast<const void*>(a[0]); vk_fix_chain(c, &slot);
        auto* ci = const_cast<VkInstanceCreateInfo*>(static_cast<const VkInstanceCreateInfo*>(slot)); auto* out = static_cast<VkInstance*>(host_ptr(m, a[2]));
        if (!ci || !out) return ret32(VK_ERROR_INITIALIZATION_FAILED);
        std::vector<const char*> names; bool has_surface = false;
        for (uint32_t i = 0; i < ci->enabledExtensionCount; i++) {
            const char* n = ci->ppEnabledExtensionNames[i]; if (!std::strcmp(n, "VK_KHR_android_surface")) n = host_surface_ext();
            bool dup = false; for (auto* e : names) if (!std::strcmp(e, n)) dup = true;
            if (!dup) names.push_back(n); if (!std::strcmp(n, host_surface_ext())) has_surface = true;
        }
        (void)has_surface;
        c.patch(&ci->ppEnabledExtensionNames, static_cast<const char* const*>(names.data())); c.patch(&ci->enabledExtensionCount, uint32_t(names.size()));
        c.patch(&ci->enabledLayerCount, uint32_t(0));
        VkProc<PFN_vkCreateInstance> f; if (!f.get("vkCreateInstance")) return ret32(VK_ERROR_INITIALIZATION_FAILED);
        VkResult r = f.f(ci, nullptr, out);
        if (r == VK_SUCCESS) { g_instance = *out; std::fprintf(stderr, "[vk] instance created\n"); } else std::fprintf(stderr, "[vk] vkCreateInstance failed: %d\n", int(r));
        return ret32(r); });

    M.add_shim("vkEnumerateInstanceExtensionProperties", [](Machine& m, const uint64_t* a) -> uint64_t {
        const char* layer = a[0] ? static_cast<const char*>(host_ptr(m, a[0])) : nullptr;
        auto v = host_extensions(layer, VK_NULL_HANDLE); bool host_has = false, has_android = false;
        for (auto& e : v) { if (!std::strcmp(e.extensionName, host_surface_ext())) host_has = true; if (!std::strcmp(e.extensionName, "VK_KHR_android_surface")) has_android = true; }
        if (host_has && !has_android) { VkExtensionProperties p{}; std::strcpy(p.extensionName, "VK_KHR_android_surface"); p.specVersion = 6; v.push_back(p); }
        return ret32(give(m, v, a[1], a[2])); });
    M.add_shim("vkEnumerateDeviceExtensionProperties", [](Machine& m, const uint64_t* a) -> uint64_t {
        const char* layer = a[1] ? static_cast<const char*>(host_ptr(m, a[1])) : nullptr;
        auto all = host_extensions(layer, reinterpret_cast<VkPhysicalDevice>(a[0])); std::vector<VkExtensionProperties> v;
        for (auto& e : all) if (std::strncmp(e.extensionName, "VK_ANDROID_", 11) != 0 && std::strcmp(e.extensionName, "VK_EXT_external_memory_host") != 0) v.push_back(e);   // no Android hardware buffers here, and host-pointer import cannot take guest addresses
        return ret32(give(m, v, a[2], a[3])); });

    // ---- the Android surface becomes a surface on the player's window (headless where there is no window, for tests)
    M.add_shim("vkCreateAndroidSurfaceKHR", [](Machine& m, const uint64_t* a) -> uint64_t {
        auto instance = reinterpret_cast<VkInstance>(a[0]); auto* out = static_cast<VkSurfaceKHR*>(host_ptr(m, a[3]));
        if (!out) return ret32(VK_ERROR_INITIALIZATION_FAILED);
        void* hwnd = nullptr; int w = 0, h = 0; native_window_info(hwnd, w, h); if (g_child_window) hwnd = g_child_window;
#ifdef _WIN32
        VkProc<PFN_vkCreateWin32SurfaceKHR> f; if (!f.get("vkCreateWin32SurfaceKHR")) return ret32(VK_ERROR_EXTENSION_NOT_PRESENT);
        VkWin32SurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR}; info.hinstance = GetModuleHandleW(nullptr); info.hwnd = static_cast<HWND>(hwnd);
        VkResult r = f.f(instance, &info, nullptr, out);
#else
        (void)hwnd; VkProc<PFN_vkCreateHeadlessSurfaceEXT> f; if (!f.get("vkCreateHeadlessSurfaceEXT")) return ret32(VK_ERROR_EXTENSION_NOT_PRESENT);
        VkHeadlessSurfaceCreateInfoEXT info{VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT}; VkResult r = f.f(instance, &info, nullptr, out);
#endif
        std::fprintf(stderr, "[vk] surface created: %d\n", int(r)); return ret32(r); });

    // Headless surfaces have no size of their own: they take the window's.
    auto fix_extent = [](VkSurfaceCapabilitiesKHR& c) {
        if (c.currentExtent.width == 0xFFFFFFFFu) { void* hw; int w, h; native_window_info(hw, w, h); if (g_child_window) { w = g_win_w; h = g_win_h; }
            c.currentExtent = {uint32_t(w), uint32_t(h)}; c.minImageExtent = {1, 1}; c.maxImageExtent = {std::max<uint32_t>(c.maxImageExtent.width, uint32_t(w)), std::max<uint32_t>(c.maxImageExtent.height, uint32_t(h))}; }
    };
    M.add_shim("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", [fix_extent](Machine& m, const uint64_t* a) -> uint64_t {
        VkProc<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR> f; if (!f.get("vkGetPhysicalDeviceSurfaceCapabilitiesKHR")) return ret32(VK_ERROR_EXTENSION_NOT_PRESENT);
        auto* caps = static_cast<VkSurfaceCapabilitiesKHR*>(host_ptr(m, a[2]));
        VkResult r = f.f(reinterpret_cast<VkPhysicalDevice>(a[0]), VkSurfaceKHR(a[1]), caps); if (r == VK_SUCCESS && caps) fix_extent(*caps); return ret32(r); });
    M.add_shim("vkGetPhysicalDeviceSurfaceCapabilities2KHR", [fix_extent](Machine& m, const uint64_t* a) -> uint64_t {
        VkProc<PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR> f; if (!f.get("vkGetPhysicalDeviceSurfaceCapabilities2KHR")) return ret32(VK_ERROR_EXTENSION_NOT_PRESENT);
        VkCtx c(m); const void* s1 = reinterpret_cast<const void*>(a[1]); const void* s2 = reinterpret_cast<const void*>(a[2]); vk_fix_chain(c, &s1); vk_fix_chain(c, &s2);
        auto* caps = const_cast<VkSurfaceCapabilities2KHR*>(static_cast<const VkSurfaceCapabilities2KHR*>(s2));
        VkResult r = f.f(reinterpret_cast<VkPhysicalDevice>(a[0]), static_cast<const VkPhysicalDeviceSurfaceInfo2KHR*>(s1), caps); if (r == VK_SUCCESS && caps) fix_extent(caps->surfaceCapabilities); return ret32(r); });

    // Diagnostic (GRU_VK_DEVTEST=1): ask the driver for a device in growing steps, built in host memory, before the real request.
    // The last "[devtest]" line printed tells which step the host loader dies on.
    auto device_selftest = [](Machine& m, const uint64_t* a) {
        VkProc<PFN_vkCreateDevice> cd; VkProc<PFN_vkDestroyDevice> dd; if (!cd.get("vkCreateDevice") || !dd.get("vkDestroyDevice")) { std::fprintf(stderr, "[devtest] cannot resolve vkCreateDevice/vkDestroyDevice\n"); return; }
        auto phys = reinterpret_cast<VkPhysicalDevice>(a[0]);
#ifdef _WIN32
        { NT_TIB* tib = reinterpret_cast<NT_TIB*>(NtCurrentTeb()); char here; std::fprintf(stderr, "[devtest] host stack: sp %p, limit %p, base %p (%lld KB free); mxcsr %08x\n", (void*)&here, tib->StackLimit, tib->StackBase, (long long)((&here - (char*)tib->StackLimit) / 1024), _mm_getcsr()); }
#endif
        auto run = [&](const char* name, const VkDeviceCreateInfo& ci) {
            std::fprintf(stderr, "[devtest] %s: calling\n", name); std::fflush(stderr);
            VkDevice d = nullptr; VkResult r = cd.f(phys, &ci, nullptr, &d);
            std::fprintf(stderr, "[devtest] %s: result %d\n", name, int(r)); std::fflush(stderr);
            if (r == VK_SUCCESS && d) dd.f(d, nullptr); };
        float prio = 1.0f; VkDeviceQueueCreateInfo q{}; q.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO; q.queueFamilyIndex = 0; q.queueCount = 1; q.pQueuePriorities = &prio;
        const char* swap = "VK_KHR_swapchain";
        VkDeviceCreateInfo ci{}; ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO; ci.queueCreateInfoCount = 1; ci.pQueueCreateInfos = &q;
        run("A: one queue, no extensions", ci);
        ci.enabledExtensionCount = 1; ci.ppEnabledExtensionNames = &swap; run("B: + swapchain", ci);
        VkPhysicalDeviceFeatures none{}; ci.pEnabledFeatures = &none; run("C: + empty features", ci);
        if (!a[1]) return;
        // D: the engine's own queues, extensions and features, copied into host memory, with the feature chain left out
        const uint64_t g = a[1]; std::vector<VkDeviceQueueCreateInfo> qs(m.mem().read<uint32_t>(g + 20)); std::vector<std::vector<float>> prios(qs.size());
        for (size_t i = 0; i < qs.size(); i++) { std::memcpy(&qs[i], m.mem().ptr(m.mem().read<uint64_t>(g + 24) + 40 * i, 40), 40); uint64_t pp = reinterpret_cast<uint64_t>(qs[i].pQueuePriorities); prios[i].resize(qs[i].queueCount);
            for (uint32_t k = 0; k < qs[i].queueCount; k++) prios[i][k] = m.mem().read<float>(pp + 4 * k); qs[i].pNext = nullptr; qs[i].pQueuePriorities = prios[i].data(); }
        std::vector<std::string> names; std::vector<const char*> ptrs; uint32_t ne = m.mem().read<uint32_t>(g + 48); uint64_t np = m.mem().read<uint64_t>(g + 56);
        for (uint32_t i = 0; i < ne; i++) { std::string e; for (uint64_t p = m.mem().read<uint64_t>(np + 8 * i); char c = char(m.mem().read<uint8_t>(p)); p++) e += c; names.push_back(e); }
        for (auto& e : names) ptrs.push_back(e.c_str());
        VkPhysicalDeviceFeatures feats{}; bool has_feats = m.mem().read<uint64_t>(g + 64) != 0; if (has_feats) std::memcpy(&feats, m.mem().ptr(m.mem().read<uint64_t>(g + 64), sizeof feats), sizeof feats);
        VkDeviceCreateInfo d = {}; d.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO; d.queueCreateInfoCount = uint32_t(qs.size()); d.pQueueCreateInfos = qs.data(); d.enabledExtensionCount = ne; d.ppEnabledExtensionNames = ptrs.data(); d.pEnabledFeatures = has_feats ? &feats : nullptr;
#ifdef _WIN32
        {   // D on a thread with a 16 MB stack: tells whether the small stack of this thread is the problem
            struct Arg { decltype(run)* run; VkDeviceCreateInfo* d; } arg{&run, &d};
            HANDLE h = CreateThread(nullptr, 16u << 20, [](LPVOID p) -> DWORD { auto* a = static_cast<Arg*>(p); (*a->run)("D-big: same request on a 16 MB stack thread", *a->d); return 0; }, &arg, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
            if (h) { WaitForSingleObject(h, INFINITE); CloseHandle(h); } }
#endif
        { VkDeviceCreateInfo e = d; e.enabledExtensionCount = 0; e.ppEnabledExtensionNames = nullptr; e.pEnabledFeatures = nullptr; run("D1: the engine's queues only", e); e.pEnabledFeatures = d.pEnabledFeatures; run("D2: + the engine's features", e); }
        for (uint32_t i = 0; i < ne; i++) {   // each extension on its own; the last name printed before a crash is the culprit
            std::string title = "D-ext " + std::to_string(i) + " " + names[i]; VkDeviceCreateInfo e = d; e.enabledExtensionCount = 1; e.ppEnabledExtensionNames = &ptrs[i]; e.pEnabledFeatures = nullptr; run(title.c_str(), e); }
        run("D: the engine's queues, extensions and features, no feature chain", d);
        std::fprintf(stderr, "[devtest] all steps passed; the real request follows\n"); std::fflush(stderr); };
    auto create_device = M.shim("vkCreateDevice");   // physicalDevice, pCreateInfo, pAllocator, pDevice
    M.add_shim("vkCreateDevice", [create_device, device_selftest](Machine& m, const uint64_t* a) -> uint64_t {
        static bool tested = false; if (!tested && std::getenv("GRU_VK_DEVTEST")) { tested = true; device_selftest(m, a); }
        if (vk_trace_on() && a[1]) {   // what the engine asks the driver for: chained structs, extensions, queues
            vk_trace_pre("vkCreateDevice");
            for (uint64_t n = m.mem().read<uint64_t>(a[1] + 8); n; n = m.mem().read<uint64_t>(n + 8)) std::fprintf(stderr, "[vk]   pNext sType %u\n", m.mem().read<uint32_t>(n));
            uint32_t ne = m.mem().read<uint32_t>(a[1] + 48); uint64_t names = m.mem().read<uint64_t>(a[1] + 56);
            for (uint32_t i = 0; i < ne && i < 128; i++) { std::string e; for (uint64_t p = m.mem().read<uint64_t>(names + 8 * i); char c = char(m.mem().read<uint8_t>(p)); p++) e += c; std::fprintf(stderr, "[vk]   extension %s\n", e.c_str()); }
            std::fprintf(stderr, "[vk]   queues %u, features %s\n", m.mem().read<uint32_t>(a[1] + 20), m.mem().read<uint64_t>(a[1] + 64) ? "yes" : "no"); std::fflush(stderr); }
        uint64_t r = create_device(m, a);
        if (uint32_t(r) == VK_SUCCESS) { g_phys = reinterpret_cast<VkPhysicalDevice>(a[0]); g_device = reinterpret_cast<VkDevice>(m.mem().read<uint64_t>(a[3])); shots().phys = g_phys; shots().device = g_device; } return r; });
    auto bind_buffer = M.shim("vkBindBufferMemory");   // device, buffer, memory, offset
    M.add_shim("vkBindBufferMemory", [bind_buffer](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = bind_buffer(m, a); if (uint32_t(r) == VK_SUCCESS) g_buffers[a[1]] = {a[2], a[3]}; return r; });
    auto destroy_buffer = M.shim("vkDestroyBuffer");
    M.add_shim("vkDestroyBuffer", [destroy_buffer](Machine& m, const uint64_t* a) -> uint64_t { g_buffers.erase(a[1]); return destroy_buffer(m, a); });

    // ---- device memory: the driver's mapped pointer is shown to the guest at an address of its own
    auto alloc = M.shim("vkAllocateMemory"), freeMem = M.shim("vkFreeMemory");
    M.add_shim("vkAllocateMemory", [alloc](Machine& m, const uint64_t* a) -> uint64_t {
        uint64_t r = alloc(m, a);
        if (uint32_t(r) == VK_SUCCESS) { uint64_t size = m.mem().read<uint64_t>(a[1] + 16); uint64_t h = m.mem().read<uint64_t>(a[3]); mem_infos()[h].size = size; }
        return r; });
    M.add_shim("vkFreeMemory", [freeMem](Machine& m, const uint64_t* a) -> uint64_t { drop_mapping(m, a[1]); mem_infos().erase(a[1]); return freeMem(m, a); });
    M.add_shim("vkMapMemory", [](Machine& m, const uint64_t* a) -> uint64_t {   // device, memory, offset, size, flags, ppData
        VkProc<PFN_vkMapMemory> f; if (!f.get("vkMapMemory")) return ret32(VK_ERROR_EXTENSION_NOT_PRESENT);
        void* p = nullptr; VkResult r = f.f(reinterpret_cast<VkDevice>(a[0]), VkDeviceMemory(a[1]), a[2], a[3], uint32_t(a[4]), &p);
        if (r != VK_SUCCESS) return ret32(r);
        uint64_t g = expose_mapping(m, a[1], a[2], a[3], p); if (!g) return ret32(VK_ERROR_MEMORY_MAP_FAILED);
        m.mem().write<uint64_t>(a[5], g); return kOk; });
    auto map2 = [](Machine& m, const uint64_t* a) -> uint64_t {   // device, pMemoryMapInfo {sType, pNext, flags, memory @24, offset @32, size @40}, ppData
        VkCtx c(m); const void* slot = reinterpret_cast<const void*>(a[1]); vk_fix_chain(c, &slot);
        VkProc<PFN_vkMapMemory2> f; if (!f.get("vkMapMemory2") && !f.get("vkMapMemory2KHR")) return ret32(VK_ERROR_EXTENSION_NOT_PRESENT);
        auto* info = static_cast<const VkMemoryMapInfo*>(slot); void* p = nullptr;
        VkResult r = f.f(reinterpret_cast<VkDevice>(a[0]), info, &p); if (r != VK_SUCCESS) return ret32(r);
        uint64_t g = expose_mapping(m, uint64_t(info->memory), info->offset, info->size, p); if (!g) return ret32(VK_ERROR_MEMORY_MAP_FAILED);
        m.mem().write<uint64_t>(a[2], g); return kOk; };
    M.add_shim("vkMapMemory2", map2); M.add_shim("vkMapMemory2KHR", map2);
    auto unmap = M.shim("vkUnmapMemory");
    M.add_shim("vkUnmapMemory", [unmap](Machine& m, const uint64_t* a) -> uint64_t { drop_mapping(m, a[1]); return unmap ? unmap(m, a) : 0; });
    auto unmap2 = [](Machine& m, const uint64_t* a) -> uint64_t {   // device, pMemoryUnmapInfo {sType, pNext, flags, memory @24}
        VkProc<PFN_vkUnmapMemory2> f; if (!f.get("vkUnmapMemory2") && !f.get("vkUnmapMemory2KHR")) return ret32(VK_ERROR_EXTENSION_NOT_PRESENT);
        VkCtx c(m); const void* slot = reinterpret_cast<const void*>(a[1]); vk_fix_chain(c, &slot); auto* info = static_cast<const VkMemoryUnmapInfo*>(slot);
        drop_mapping(m, uint64_t(info->memory)); return ret32(f.f(reinterpret_cast<VkDevice>(a[0]), info)); };
    M.add_shim("vkUnmapMemory2", unmap2); M.add_shim("vkUnmapMemory2KHR", unmap2);

    // Test aid: pretend a software driver (lavapipe) is a discrete GPU, since the engine turns software devices away.
    if (std::getenv("GRU_VK_PRETEND_GPU")) {
        for (auto [name, off] : {std::pair<const char*, uint64_t>{"vkGetPhysicalDeviceProperties", 16}, {"vkGetPhysicalDeviceProperties2", 32}, {"vkGetPhysicalDeviceProperties2KHR", 32}}) {
            auto orig = M.shim(name); if (!orig) continue;
            M.add_shim(name, [orig, off](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = orig(m, a); uint32_t t = m.mem().read<uint32_t>(a[1] + off); if (t == VK_PHYSICAL_DEVICE_TYPE_CPU) m.mem().write<uint32_t>(a[1] + off, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU); return r; });
        }
    }

    if (const char* shot = std::getenv("GRU_VK_SHOT")) {   // prefix,every
        std::string v = shot; size_t c = v.rfind(','); shots().prefix = c == std::string::npos ? v : v.substr(0, c); shots().every = c == std::string::npos ? 1 : std::max(1, std::atoi(v.c_str() + c + 1));
        auto gq = M.shim("vkGetDeviceQueue"); M.add_shim("vkGetDeviceQueue", [gq](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = gq(m, a); shots().queue_family[m.mem().read<uint64_t>(a[3])] = uint32_t(a[1]); return r; });
        auto csc = M.shim("vkCreateSwapchainKHR"); M.add_shim("vkCreateSwapchainKHR", [csc](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = csc(m, a);
            if (uint32_t(r) == VK_SUCCESS) { uint64_t sc = m.mem().read<uint64_t>(a[3]); shots().info[sc] = {VkFormat(m.mem().read<uint32_t>(a[1] + 36)), {m.mem().read<uint32_t>(a[1] + 44), m.mem().read<uint32_t>(a[1] + 48)}}; } return r; });
        auto gsi = M.shim("vkGetSwapchainImagesKHR"); M.add_shim("vkGetSwapchainImagesKHR", [gsi](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = gsi(m, a);
            if (a[3] && uint32_t(r) <= VK_INCOMPLETE) { uint32_t n = m.mem().read<uint32_t>(a[2]); auto& v = shots().images[a[1]]; v.clear(); for (uint32_t i = 0; i < n; i++) v.push_back(VkImage(m.mem().read<uint64_t>(a[3] + 8 * i))); } return r; });
    }

    install_vk_astc(M);

    // ---- presenting: until the game shows something, frames are not worth showing; the first real one lifts the launcher's loading screen
    auto present = M.shim("vkQueuePresentKHR");
    M.add_shim("vkQueuePresentKHR", [present](Machine& m, const uint64_t* a) -> uint64_t {
        if (shots().every && shots().device && ++shots().presents % shots().every == 0 && g_content_seen) {   // present info: swapchainCount @32, pSwapchains @40, pImageIndices @48
            uint64_t sc = m.mem().read<uint64_t>(m.mem().read<uint64_t>(a[1] + 40)); uint32_t idx = m.mem().read<uint32_t>(m.mem().read<uint64_t>(a[1] + 48));
            save_shot(reinterpret_cast<VkQueue>(a[0]), VkSwapchainKHR(sc), idx); }
        uint64_t r = present(m, a);
        static bool shown = false; static long frames = 0; frames++;
        if (!g_content_seen && g_loading_hidden) { g_content_seen = true; std::fprintf(stderr, "[gru] the game is drawing\n"); }
        if (!shown && g_content_seen && g_loading_hidden && g_ui_settled) shown = true;
        if (g_on_present) g_on_present(g_win_w, g_win_h);
        return r; });
}

}  // namespace gru
