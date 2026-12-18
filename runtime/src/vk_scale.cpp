// Render quality for native Vulkan: the game draws into images larger than the window and the host shrinks them into the real swapchain.
// Shrinking by a whole factor averages the extra pixels, which is supersampling anti-aliasing.
//
// How it works: the game is told the surface is `scale` times larger than it is. Its swapchain is replaced by a real one at the window's size plus
// "virtual" images of the size the game asked for. Acquiring hands out a virtual image; presenting blits it (linear filter) into the next real image and presents that.
#include "gru/vk.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace gru {

namespace {

float g_scale = 1.0f;
std::string g_shot_prefix; int g_shot_every = 1; long g_shot_count = 0;   // GRU_VK_SCALE_SHOT=<prefix>[,every]: the shrunk frame as a PPM (development aid)

struct Slot {
    VkImage image = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; VkCommandBuffer cb = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE, done = VK_NULL_HANDLE; VkFence fence = VK_NULL_HANDLE; bool pending = false;
    VkBuffer readback = VK_NULL_HANDLE; VkDeviceMemory readback_memory = VK_NULL_HANDLE; uint8_t* readback_ptr = nullptr;
};
struct Chain {
    VkSwapchainKHR real = VK_NULL_HANDLE; VkExtent2D real_extent{}, virtual_extent{}; VkFormat format = VK_FORMAT_UNDEFINED;
    std::vector<VkImage> real_images; std::vector<Slot> slots; VkCommandPool pool = VK_NULL_HANDLE; uint32_t next = 0;
};
std::unordered_map<uint64_t, Chain> g_chains;
VkQueue g_queue = VK_NULL_HANDLE; uint32_t g_family = 0;

struct Fn {
    PFN_vkCreateSwapchainKHR createSwapchain = nullptr; PFN_vkGetSwapchainImagesKHR getImages = nullptr; PFN_vkDestroySwapchainKHR destroySwapchain = nullptr;
    PFN_vkAcquireNextImageKHR acquire = nullptr; PFN_vkQueuePresentKHR present = nullptr; PFN_vkCreateImage createImage = nullptr; PFN_vkDestroyImage destroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements imageReq = nullptr; PFN_vkAllocateMemory allocMem = nullptr; PFN_vkFreeMemory freeMem = nullptr; PFN_vkBindImageMemory bindImage = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties memProps = nullptr; PFN_vkCreateCommandPool createPool = nullptr; PFN_vkDestroyCommandPool destroyPool = nullptr;
    PFN_vkAllocateCommandBuffers allocCb = nullptr; PFN_vkResetCommandBuffer resetCb = nullptr; PFN_vkBeginCommandBuffer begin = nullptr; PFN_vkEndCommandBuffer end = nullptr;
    PFN_vkCmdPipelineBarrier barrier = nullptr; PFN_vkCmdBlitImage blit = nullptr; PFN_vkCreateSemaphore createSem = nullptr; PFN_vkDestroySemaphore destroySem = nullptr;
    PFN_vkCreateFence createFence = nullptr; PFN_vkDestroyFence destroyFence = nullptr; PFN_vkWaitForFences waitFences = nullptr; PFN_vkResetFences resetFences = nullptr;
    PFN_vkQueueSubmit submit = nullptr; PFN_vkDeviceWaitIdle deviceIdle = nullptr; PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR surfaceCaps = nullptr;
    PFN_vkCreateBuffer createBuffer = nullptr; PFN_vkDestroyBuffer destroyBuffer = nullptr; PFN_vkGetBufferMemoryRequirements bufReq = nullptr; PFN_vkBindBufferMemory bindBuffer = nullptr;
    PFN_vkMapMemory map = nullptr; PFN_vkCmdCopyImageToBuffer copyToBuffer = nullptr;
    bool ok = false;
    bool load() {
        if (ok) return true;
#define L(member, name) if (!(member = reinterpret_cast<decltype(member)>(vk_host_proc(name)))) return false
        L(createSwapchain, "vkCreateSwapchainKHR"); L(getImages, "vkGetSwapchainImagesKHR"); L(destroySwapchain, "vkDestroySwapchainKHR"); L(acquire, "vkAcquireNextImageKHR");
        L(present, "vkQueuePresentKHR"); L(createImage, "vkCreateImage"); L(destroyImage, "vkDestroyImage"); L(imageReq, "vkGetImageMemoryRequirements"); L(allocMem, "vkAllocateMemory");
        L(freeMem, "vkFreeMemory"); L(bindImage, "vkBindImageMemory"); L(memProps, "vkGetPhysicalDeviceMemoryProperties"); L(createPool, "vkCreateCommandPool"); L(destroyPool, "vkDestroyCommandPool");
        L(allocCb, "vkAllocateCommandBuffers"); L(resetCb, "vkResetCommandBuffer"); L(begin, "vkBeginCommandBuffer"); L(end, "vkEndCommandBuffer"); L(barrier, "vkCmdPipelineBarrier");
        L(blit, "vkCmdBlitImage"); L(createSem, "vkCreateSemaphore"); L(destroySem, "vkDestroySemaphore"); L(createFence, "vkCreateFence"); L(destroyFence, "vkDestroyFence");
        L(waitFences, "vkWaitForFences"); L(resetFences, "vkResetFences"); L(submit, "vkQueueSubmit"); L(deviceIdle, "vkDeviceWaitIdle"); L(surfaceCaps, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        L(createBuffer, "vkCreateBuffer"); L(destroyBuffer, "vkDestroyBuffer"); L(bufReq, "vkGetBufferMemoryRequirements"); L(bindBuffer, "vkBindBufferMemory"); L(map, "vkMapMemory");
        L(copyToBuffer, "vkCmdCopyImageToBuffer");
#undef L
        return ok = true;
    }
} F;

uint64_t ret32(VkResult r) { return uint64_t(uint32_t(r)); }

uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp; F.memProps(vk_physical_device(), &mp);
    for (uint32_t t = 0; t < mp.memoryTypeCount; t++) if ((bits >> t & 1) && (mp.memoryTypes[t].propertyFlags & want) == want) return t;
    return ~0u;
}

void barrier_image(VkCommandBuffer cb, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src, VkAccessFlags dst) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.image = image; b.oldLayout = from; b.newLayout = to; b.srcAccessMask = src; b.dstAccessMask = dst;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    F.barrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void destroy_chain(VkDevice device, Chain& c) {
    F.deviceIdle(device);
    for (Slot& s : c.slots) {
        if (s.readback) F.destroyBuffer(device, s.readback, nullptr); if (s.readback_memory) F.freeMem(device, s.readback_memory, nullptr);
        if (s.acquired) F.destroySem(device, s.acquired, nullptr); if (s.done) F.destroySem(device, s.done, nullptr); if (s.fence) F.destroyFence(device, s.fence, nullptr);
        if (s.image) F.destroyImage(device, s.image, nullptr); if (s.memory) F.freeMem(device, s.memory, nullptr);
    }
    if (c.pool) F.destroyPool(device, c.pool, nullptr);
    c.slots.clear();
}

void write_ppm(const Slot& s, VkExtent2D e, VkFormat fmt) {
    char name[512]; std::snprintf(name, sizeof name, "%s_%05ld.ppm", g_shot_prefix.c_str(), g_shot_count); FILE* f = std::fopen(name, "wb"); if (!f) return;
    const bool bgra = fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB; std::fprintf(f, "P6\n%u %u\n255\n", e.width, e.height);
    for (uint32_t y = 0; y < e.height; y++) for (uint32_t x = 0; x < e.width; x++) { const uint8_t* p = s.readback_ptr + (size_t(y) * e.width + x) * 4; uint8_t rgb[3] = {p[bgra ? 2 : 0], p[1], p[bgra ? 0 : 2]}; std::fwrite(rgb, 1, 3, f); }
    std::fclose(f); std::fprintf(stderr, "[vk] shrunk frame saved: %s (%ux%u)\n", name, e.width, e.height);
}

void scale_caps(VkSurfaceCapabilitiesKHR& c) {   // the game sees a surface `scale` times larger
    if (c.currentExtent.width == 0xFFFFFFFFu) return;
    float rs = g_scale; while (rs > 1.0f && (c.currentExtent.width * rs > 4096.0f || c.currentExtent.height * rs > 4096.0f)) rs -= 0.25f; rs = std::max(rs, 1.0f);   // the same limit the player puts on the game's own size
    c.currentExtent = {uint32_t(c.currentExtent.width * rs + 0.5f), uint32_t(c.currentExtent.height * rs + 0.5f)};
    c.maxImageExtent = {std::max(c.maxImageExtent.width, c.currentExtent.width), std::max(c.maxImageExtent.height, c.currentExtent.height)}; c.minImageExtent = {1, 1};
}

uint64_t acquire_slot(Machine& m, Chain& c, uint64_t semaphore, uint64_t fence, uint32_t* out_index, VkDevice device) {
    const uint32_t i = c.next; c.next = (c.next + 1) % uint32_t(c.slots.size()); Slot& s = c.slots[i];
    if (s.pending) { F.waitFences(device, 1, &s.fence, VK_TRUE, ~0ull); F.resetFences(device, 1, &s.fence); s.pending = false; }   // the last blit out of this image has finished
    VkSemaphore sem = VkSemaphore(semaphore); VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.signalSemaphoreCount = sem ? 1 : 0; si.pSignalSemaphores = &sem;
    if ((sem || fence) && g_queue) { VkResult r = F.submit(g_queue, 1, &si, VkFence(fence)); if (r != VK_SUCCESS) return ret32(r); }
    (void)m; *out_index = i; return ret32(VK_SUCCESS);
}

}  // namespace

void set_vulkan_render_scale(float scale) { g_scale = std::min(std::max(scale, 1.0f), 4.0f); }

void install_vk_scale(Machine& M, bool has_window) {
    if (g_scale < 1.01f) return;
    if (const char* shot = std::getenv("GRU_VK_SCALE_SHOT")) { std::string v = shot; size_t k = v.rfind(','); g_shot_prefix = k == std::string::npos ? v : v.substr(0, k); g_shot_every = k == std::string::npos ? 1 : std::max(1, std::atoi(v.c_str() + k + 1)); }
    std::fprintf(stderr, "[vk] render quality: drawing at %.2fx and shrinking into the window\n", g_scale);

    // The game sees a surface `scale` times larger than the window. (Headless surfaces take their size from the game's own size, which already includes the scale.)
    if (has_window) {
        auto caps = M.shim("vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        M.add_shim("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", [caps](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = caps(m, a); if (uint32_t(r) == VK_SUCCESS) if (auto* c = static_cast<VkSurfaceCapabilitiesKHR*>(host_ptr(m, a[2]))) scale_caps(*c); return r; });
        auto caps2 = M.shim("vkGetPhysicalDeviceSurfaceCapabilities2KHR");
        if (caps2) M.add_shim("vkGetPhysicalDeviceSurfaceCapabilities2KHR", [caps2](Machine& m, const uint64_t* a) -> uint64_t {
            uint64_t r = caps2(m, a); if (uint32_t(r) == VK_SUCCESS) if (auto* c = static_cast<VkSurfaceCapabilities2KHR*>(host_ptr(m, a[2]))) scale_caps(c->surfaceCapabilities); return r; });
    }

    auto get_queue = M.shim("vkGetDeviceQueue");
    M.add_shim("vkGetDeviceQueue", [get_queue](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = get_queue(m, a); if (!g_queue) { g_queue = reinterpret_cast<VkQueue>(m.mem().read<uint64_t>(a[3])); g_family = uint32_t(a[1]); } return r; });

    auto create = M.shim("vkCreateSwapchainKHR");
    M.add_shim("vkCreateSwapchainKHR", [create](Machine& m, const uint64_t* a) -> uint64_t {
        if (!F.load()) return create(m, a);
        auto* gi = static_cast<const VkSwapchainCreateInfoKHR*>(host_ptr(m, a[1])); auto device = reinterpret_cast<VkDevice>(a[0]);
        VkSurfaceCapabilitiesKHR caps{}; if (F.surfaceCaps(vk_physical_device(), gi->surface, &caps) != VK_SUCCESS) return create(m, a);
        VkExtent2D real = caps.currentExtent;
        if (real.width == 0xFFFFFFFFu) real = {std::max(1u, uint32_t(gi->imageExtent.width / g_scale + 0.5f)), std::max(1u, uint32_t(gi->imageExtent.height / g_scale + 0.5f))};   // headless: any size
        VkSwapchainCreateInfoKHR ri{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR}; ri.surface = gi->surface; ri.minImageCount = gi->minImageCount; ri.imageFormat = gi->imageFormat; ri.imageColorSpace = gi->imageColorSpace;
        ri.imageExtent = real; ri.imageArrayLayers = 1; ri.imageUsage = (VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT) & caps.supportedUsageFlags; ri.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ri.preTransform = gi->preTransform; ri.compositeAlpha = gi->compositeAlpha; ri.presentMode = gi->presentMode; ri.clipped = gi->clipped; ri.oldSwapchain = gi->oldSwapchain;
        VkSwapchainKHR sc = VK_NULL_HANDLE; VkResult r = F.createSwapchain(device, &ri, nullptr, &sc); if (r != VK_SUCCESS) return ret32(r);
        Chain c; c.real = sc; c.real_extent = real; c.virtual_extent = gi->imageExtent; c.format = gi->imageFormat;
        uint32_t n = 0; F.getImages(device, sc, &n, nullptr); c.real_images.resize(n); F.getImages(device, sc, &n, c.real_images.data());
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pi.queueFamilyIndex = g_family;
        if (F.createPool(device, &pi, nullptr, &c.pool) != VK_SUCCESS) { F.destroySwapchain(device, sc, nullptr); return create(m, a); }
        c.slots.resize(n); bool good = true;
        for (Slot& s : c.slots) {
            VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; ii.imageType = VK_IMAGE_TYPE_2D; ii.format = gi->imageFormat; ii.extent = {gi->imageExtent.width, gi->imageExtent.height, 1}; ii.mipLevels = 1;
            ii.arrayLayers = std::max(1u, gi->imageArrayLayers); ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = gi->imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (F.createImage(device, &ii, nullptr, &s.image) != VK_SUCCESS) { good = false; break; }
            VkMemoryRequirements req; F.imageReq(device, s.image, &req); uint32_t t = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT); if (t == ~0u) t = memory_type(req.memoryTypeBits, 0);
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = req.size; ai.memoryTypeIndex = t;
            if (t == ~0u || F.allocMem(device, &ai, nullptr, &s.memory) != VK_SUCCESS || F.bindImage(device, s.image, s.memory, 0) != VK_SUCCESS) { good = false; break; }
            VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ca.commandPool = c.pool; ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ca.commandBufferCount = 1;
            VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            if (F.allocCb(device, &ca, &s.cb) != VK_SUCCESS || F.createSem(device, &si, nullptr, &s.acquired) != VK_SUCCESS || F.createSem(device, &si, nullptr, &s.done) != VK_SUCCESS || F.createFence(device, &fi, nullptr, &s.fence) != VK_SUCCESS) { good = false; break; }
            if (!g_shot_prefix.empty()) {
                VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = VkDeviceSize(real.width) * real.height * 4; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
                if (F.createBuffer(device, &bi, nullptr, &s.readback) == VK_SUCCESS) {
                    VkMemoryRequirements br; F.bufReq(device, s.readback, &br); const auto want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT; uint32_t bt = memory_type(br.memoryTypeBits, want);
                    VkMemoryAllocateInfo bai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; bai.allocationSize = br.size; bai.memoryTypeIndex = bt; void* p = nullptr;
                    if (bt != ~0u && F.allocMem(device, &bai, nullptr, &s.readback_memory) == VK_SUCCESS && F.bindBuffer(device, s.readback, s.readback_memory, 0) == VK_SUCCESS && F.map(device, s.readback_memory, 0, VK_WHOLE_SIZE, 0, &p) == VK_SUCCESS) s.readback_ptr = static_cast<uint8_t*>(p);
                }
            }
        }
        if (!good) { destroy_chain(device, c); F.destroySwapchain(device, sc, nullptr); std::fprintf(stderr, "[vk] render quality: could not create the larger images; using the normal size\n"); return create(m, a); }
        std::fprintf(stderr, "[vk] render quality: game %ux%u -> window %ux%u (%u images)\n", c.virtual_extent.width, c.virtual_extent.height, real.width, real.height, n);
        m.mem().write<uint64_t>(a[3], uint64_t(sc)); g_chains[uint64_t(sc)] = std::move(c); return ret32(VK_SUCCESS); });

    auto images = M.shim("vkGetSwapchainImagesKHR");
    M.add_shim("vkGetSwapchainImagesKHR", [images](Machine& m, const uint64_t* a) -> uint64_t {   // device, swapchain, pCount, pImages
        auto it = g_chains.find(a[1]); if (it == g_chains.end()) return images(m, a);
        const Chain& c = it->second; auto* count = static_cast<uint32_t*>(host_ptr(m, a[2])); const uint32_t n = uint32_t(c.slots.size());
        if (!a[3]) { *count = n; return ret32(VK_SUCCESS); }
        const uint32_t k = std::min(*count, n); for (uint32_t i = 0; i < k; i++) m.mem().write<uint64_t>(a[3] + 8ull * i, uint64_t(c.slots[i].image));
        *count = k; return ret32(k < n ? VK_INCOMPLETE : VK_SUCCESS); });

    auto destroy = M.shim("vkDestroySwapchainKHR");
    M.add_shim("vkDestroySwapchainKHR", [destroy](Machine& m, const uint64_t* a) -> uint64_t {   // device, swapchain, pAllocator
        auto it = g_chains.find(a[1]); if (it == g_chains.end()) return destroy(m, a);
        auto device = reinterpret_cast<VkDevice>(a[0]); destroy_chain(device, it->second); F.destroySwapchain(device, it->second.real, nullptr); g_chains.erase(it); return 0; });

    auto acquire = M.shim("vkAcquireNextImageKHR");
    M.add_shim("vkAcquireNextImageKHR", [acquire](Machine& m, const uint64_t* a) -> uint64_t {   // device, swapchain, timeout, semaphore, fence, pImageIndex
        auto it = g_chains.find(a[1]); if (it == g_chains.end()) return acquire(m, a);
        uint32_t idx = 0; uint64_t r = acquire_slot(m, it->second, a[3], a[4], &idx, reinterpret_cast<VkDevice>(a[0])); if (uint32_t(r) == VK_SUCCESS) m.mem().write<uint32_t>(a[5], idx); return r; });
    auto acquire2 = M.shim("vkAcquireNextImage2KHR");
    if (acquire2) M.add_shim("vkAcquireNextImage2KHR", [acquire2](Machine& m, const uint64_t* a) -> uint64_t {   // device, pAcquireInfo {sType, pNext, swapchain @16, timeout @24, semaphore @32, fence @40, deviceMask @48}, pImageIndex
        const uint64_t sc = m.mem().read<uint64_t>(a[1] + 16); auto it = g_chains.find(sc); if (it == g_chains.end()) return acquire2(m, a);
        uint32_t idx = 0; uint64_t r = acquire_slot(m, it->second, m.mem().read<uint64_t>(a[1] + 32), m.mem().read<uint64_t>(a[1] + 40), &idx, reinterpret_cast<VkDevice>(a[0])); if (uint32_t(r) == VK_SUCCESS) m.mem().write<uint32_t>(a[2], idx); return r; });

    auto present = M.shim("vkQueuePresentKHR");
    M.add_shim("vkQueuePresentKHR", [present](Machine& m, const uint64_t* a) -> uint64_t {   // queue, pPresentInfo
        auto* pi = static_cast<const VkPresentInfoKHR*>(host_ptr(m, a[1])); if (!pi || pi->swapchainCount != 1) return present(m, a);
        auto* scs = static_cast<const uint64_t*>(host_ptr(m, reinterpret_cast<uint64_t>(pi->pSwapchains))); auto* idxs = static_cast<const uint32_t*>(host_ptr(m, reinterpret_cast<uint64_t>(pi->pImageIndices)));
        auto it = scs ? g_chains.find(scs[0]) : g_chains.end(); if (it == g_chains.end() || !idxs) return present(m, a);
        Chain& c = it->second; const uint32_t vi = idxs[0]; if (vi >= c.slots.size()) return ret32(VK_ERROR_OUT_OF_DATE_KHR);
        Slot& s = c.slots[vi]; auto queue = reinterpret_cast<VkQueue>(a[0]); if (!g_queue) g_queue = queue;
        VkDevice device = vk_device();
        std::vector<VkSemaphore> waits; std::vector<VkPipelineStageFlags> stages;
        if (pi->waitSemaphoreCount) { auto* w = static_cast<const VkSemaphore*>(host_ptr(m, reinterpret_cast<uint64_t>(pi->pWaitSemaphores))); for (uint32_t i = 0; i < pi->waitSemaphoreCount; i++) { waits.push_back(w[i]); stages.push_back(VK_PIPELINE_STAGE_TRANSFER_BIT); } }
        if (s.pending) { F.waitFences(device, 1, &s.fence, VK_TRUE, ~0ull); F.resetFences(device, 1, &s.fence); s.pending = false; }
        uint32_t ri = 0; VkResult acq = F.acquire(device, c.real, ~0ull, s.acquired, VK_NULL_HANDLE, &ri);
        if (acq < 0) {   // the window changed under us: take the game's semaphores and let it recreate the swapchain
            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.waitSemaphoreCount = uint32_t(waits.size()); si.pWaitSemaphores = waits.data(); si.pWaitDstStageMask = stages.data();
            F.submit(queue, 1, &si, s.fence); s.pending = true; return ret32(acq); }
        const VkImage dst = c.real_images[ri];
        F.resetCb(s.cb, 0); VkCommandBufferBeginInfo bg{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bg.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT; F.begin(s.cb, &bg);
        barrier_image(s.cb, s.image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        barrier_image(s.cb, dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageBlit bl{}; bl.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; bl.dstSubresource = bl.srcSubresource;
        bl.srcOffsets[1] = {int32_t(c.virtual_extent.width), int32_t(c.virtual_extent.height), 1}; bl.dstOffsets[1] = {int32_t(c.real_extent.width), int32_t(c.real_extent.height), 1};
        F.blit(s.cb, s.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
        const bool shot = s.readback_ptr && !g_shot_prefix.empty() && g_shot_count % g_shot_every == 0;
        if (shot) {
            barrier_image(s.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            VkBufferImageCopy cp{}; cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; cp.imageExtent = {c.real_extent.width, c.real_extent.height, 1}; F.copyToBuffer(s.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.readback, 1, &cp);
            barrier_image(s.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_READ_BIT, 0);
        } else barrier_image(s.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, 0);
        barrier_image(s.cb, s.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_READ_BIT, 0);
        F.end(s.cb);
        waits.push_back(s.acquired); stages.push_back(VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.waitSemaphoreCount = uint32_t(waits.size()); si.pWaitSemaphores = waits.data(); si.pWaitDstStageMask = stages.data(); si.commandBufferCount = 1; si.pCommandBuffers = &s.cb;
        si.signalSemaphoreCount = 1; si.pSignalSemaphores = &s.done;
        VkResult sr = F.submit(queue, 1, &si, s.fence); if (sr != VK_SUCCESS) return ret32(sr); s.pending = true;
        if (shot) { F.waitFences(device, 1, &s.fence, VK_TRUE, ~0ull); write_ppm(s, c.real_extent, c.format); }
        if (!g_shot_prefix.empty()) g_shot_count++;
        VkPresentInfoKHR out{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR}; out.waitSemaphoreCount = 1; out.pWaitSemaphores = &s.done; out.swapchainCount = 1; out.pSwapchains = &c.real; out.pImageIndices = &ri;
        VkResult r = F.present(queue, &out); if (auto* res = reinterpret_cast<VkResult*>(host_ptr(m, reinterpret_cast<uint64_t>(pi->pResults)))) res[0] = r;
        return ret32(r); });
}

}  // namespace gru
