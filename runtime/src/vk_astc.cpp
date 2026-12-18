// ASTC textures on GPUs that cannot sample them (nearly every desktop GPU): the driver is told ASTC works, the game uploads its compressed data as usual,
// and the host decodes it to RGBA8 on the way into the image. Without this the engine falls back to decoding every texture itself, inside the translated code.
//
// How it works: an ASTC image is created as an RGBA8 image of the same size; copies into it go through the host decoder (astcenc, Apache-2.0, fetched at configure time).
// Only uploads (vkCmdCopyBufferToImage) are handled, which is how the engine fills textures.
#include "gru/vk.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>
#include "astcenc.h"

namespace gru {

namespace {

struct Block { VkFormat fmt; uint8_t w, h; bool srgb; };
const Block kBlocks[] = {
    {VK_FORMAT_ASTC_4x4_UNORM_BLOCK, 4, 4, false}, {VK_FORMAT_ASTC_4x4_SRGB_BLOCK, 4, 4, true}, {VK_FORMAT_ASTC_5x4_UNORM_BLOCK, 5, 4, false}, {VK_FORMAT_ASTC_5x4_SRGB_BLOCK, 5, 4, true},
    {VK_FORMAT_ASTC_5x5_UNORM_BLOCK, 5, 5, false}, {VK_FORMAT_ASTC_5x5_SRGB_BLOCK, 5, 5, true}, {VK_FORMAT_ASTC_6x5_UNORM_BLOCK, 6, 5, false}, {VK_FORMAT_ASTC_6x5_SRGB_BLOCK, 6, 5, true},
    {VK_FORMAT_ASTC_6x6_UNORM_BLOCK, 6, 6, false}, {VK_FORMAT_ASTC_6x6_SRGB_BLOCK, 6, 6, true}, {VK_FORMAT_ASTC_8x5_UNORM_BLOCK, 8, 5, false}, {VK_FORMAT_ASTC_8x5_SRGB_BLOCK, 8, 5, true},
    {VK_FORMAT_ASTC_8x6_UNORM_BLOCK, 8, 6, false}, {VK_FORMAT_ASTC_8x6_SRGB_BLOCK, 8, 6, true}, {VK_FORMAT_ASTC_8x8_UNORM_BLOCK, 8, 8, false}, {VK_FORMAT_ASTC_8x8_SRGB_BLOCK, 8, 8, true},
    {VK_FORMAT_ASTC_10x5_UNORM_BLOCK, 10, 5, false}, {VK_FORMAT_ASTC_10x5_SRGB_BLOCK, 10, 5, true}, {VK_FORMAT_ASTC_10x6_UNORM_BLOCK, 10, 6, false}, {VK_FORMAT_ASTC_10x6_SRGB_BLOCK, 10, 6, true},
    {VK_FORMAT_ASTC_10x8_UNORM_BLOCK, 10, 8, false}, {VK_FORMAT_ASTC_10x8_SRGB_BLOCK, 10, 8, true}, {VK_FORMAT_ASTC_10x10_UNORM_BLOCK, 10, 10, false}, {VK_FORMAT_ASTC_10x10_SRGB_BLOCK, 10, 10, true},
    {VK_FORMAT_ASTC_12x10_UNORM_BLOCK, 12, 10, false}, {VK_FORMAT_ASTC_12x10_SRGB_BLOCK, 12, 10, true}, {VK_FORMAT_ASTC_12x12_UNORM_BLOCK, 12, 12, false}, {VK_FORMAT_ASTC_12x12_SRGB_BLOCK, 12, 12, true},
};
const Block* block_of(uint32_t fmt) { for (const Block& b : kBlocks) if (uint32_t(b.fmt) == fmt) return &b; return nullptr; }
VkFormat decoded_format(const Block& b) { return b.srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM; }

bool g_emulate = false;   // the host cannot sample ASTC
std::unordered_map<uint64_t, const Block*> g_images;                 // image handle -> its ASTC format
struct Temp { VkBuffer buffer; VkDeviceMemory memory; };
std::unordered_map<uint64_t, std::vector<Temp>> g_temps;             // command buffer -> decoded upload data that must outlive its submission

struct Decoder {
    astcenc_context* ctx[2][std::size(kBlocks) / 2] = {};
    astcenc_context* get(const Block& b) {
        size_t i = size_t(&b - kBlocks) / 2; astcenc_context*& c = ctx[b.srgb][i];
        if (!c) {
            astcenc_config cfg; if (astcenc_config_init(b.srgb ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR, b.w, b.h, 1, ASTCENC_PRE_FASTEST, ASTCENC_FLG_DECOMPRESS_ONLY, &cfg) != ASTCENC_SUCCESS) return nullptr;
            if (astcenc_context_alloc(&cfg, 1, &c, nullptr) != ASTCENC_SUCCESS) c = nullptr;
        }
        return c;
    }
    bool decode(const Block& b, const uint8_t* data, size_t size, uint32_t w, uint32_t h, uint8_t* out) {
        astcenc_context* c = get(b); if (!c) return false;
        astcenc_image img{}; img.dim_x = w; img.dim_y = h; img.dim_z = 1; img.data_type = ASTCENC_TYPE_U8; void* slice = out; img.data = &slice;
        const astcenc_swizzle sw{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
        astcenc_decompress_reset(c);
        return astcenc_decompress_image(c, data, size, &img, &sw, 0) == ASTCENC_SUCCESS;
    }
};
Decoder& decoder() { static Decoder d; return d; }

uint32_t host_memory_type(uint32_t bits) {
    VkProc<PFN_vkGetPhysicalDeviceMemoryProperties> f; if (!f.get("vkGetPhysicalDeviceMemoryProperties")) return ~0u;
    VkPhysicalDeviceMemoryProperties mp; f.f(vk_physical_device(), &mp);
    for (uint32_t t = 0; t < mp.memoryTypeCount; t++)
        if ((bits >> t & 1) && (mp.memoryTypes[t].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) == (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) return t;
    return ~0u;
}

// Runs `orig` with a 32-bit field of a guest struct swapped for the length of the call.
uint64_t with_field(Machine& m, uint64_t addr, uint32_t value, const std::function<uint64_t()>& call) {
    uint32_t old = m.mem().read<uint32_t>(addr); m.mem().write<uint32_t>(addr, value); uint64_t r = call(); m.mem().write<uint32_t>(addr, old); return r;
}

void free_temps(VkDevice dev, std::vector<Temp>& list) {
    VkProc<PFN_vkDestroyBuffer> db; VkProc<PFN_vkFreeMemory> fm; if (!db.get("vkDestroyBuffer") || !fm.get("vkFreeMemory")) return;
    for (Temp& t : list) { db.f(dev, t.buffer, nullptr); fm.f(dev, t.memory, nullptr); }
    list.clear();
}
}  // namespace

bool vk_astc_active() { return g_emulate; }

void install_vk_astc(Machine& M) {
    if (std::getenv("GRU_VK_ASTC") && std::string(std::getenv("GRU_VK_ASTC")) == "off") return;
    // Decide per run: if the first physical device samples ASTC natively nothing is emulated. Evaluated lazily at the first format query.
    static int decided = 0;   // 0 unknown, 1 emulate, 2 native
    auto decide = [](VkPhysicalDevice pd) {
        if (decided) return;
        VkProc<PFN_vkGetPhysicalDeviceFormatProperties> f; if (!f.get("vkGetPhysicalDeviceFormatProperties")) return;
        VkFormatProperties p{}; f.f(pd, VK_FORMAT_ASTC_8x8_UNORM_BLOCK, &p);
        decided = (p.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) ? 2 : 1; g_emulate = decided == 1;
        std::fprintf(stderr, "[vk] ASTC textures: %s\n", g_emulate ? "decoded on the host (the GPU cannot sample them)" : "sampled by the GPU");
    };

    // ---- what the game is told about ASTC
    auto fmtprops = M.shim("vkGetPhysicalDeviceFormatProperties"), fmtprops2 = M.shim("vkGetPhysicalDeviceFormatProperties2"), fmtprops2k = M.shim("vkGetPhysicalDeviceFormatProperties2KHR");
    auto imgprops = M.shim("vkGetPhysicalDeviceImageFormatProperties"), imgprops2 = M.shim("vkGetPhysicalDeviceImageFormatProperties2"), imgprops2k = M.shim("vkGetPhysicalDeviceImageFormatProperties2KHR");
    auto feats = M.shim("vkGetPhysicalDeviceFeatures"), feats2 = M.shim("vkGetPhysicalDeviceFeatures2"), feats2k = M.shim("vkGetPhysicalDeviceFeatures2KHR");

    auto fake_props = [decide](Machine& m, uint64_t pd, uint32_t fmt, uint64_t out, const Machine::Shim& orig, const uint64_t* a, uint64_t props_at) -> uint64_t {   // props_at: offset of VkFormatProperties in *out
        decide(reinterpret_cast<VkPhysicalDevice>(pd)); const Block* b = block_of(fmt);
        if (!g_emulate || !b) return orig(m, a);
        uint64_t b2[8]; std::copy(a, a + 8, b2); b2[1] = uint64_t(decoded_format(*b)); uint64_t r = orig(m, b2);
        const uint32_t keep = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
            VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;   // no render target or storage use: those need real ASTC
        uint32_t lin = m.mem().read<uint32_t>(out + props_at), opt = m.mem().read<uint32_t>(out + props_at + 4);
        m.mem().write<uint32_t>(out + props_at, lin & keep); m.mem().write<uint32_t>(out + props_at + 4, opt & keep); m.mem().write<uint32_t>(out + props_at + 8, 0);
        return r; };
    M.add_shim("vkGetPhysicalDeviceFormatProperties", [=](Machine& m, const uint64_t* a) { return fake_props(m, a[0], uint32_t(a[1]), a[2], fmtprops, a, 0); });
    if (fmtprops2) M.add_shim("vkGetPhysicalDeviceFormatProperties2", [=](Machine& m, const uint64_t* a) { return fake_props(m, a[0], uint32_t(a[1]), a[2], fmtprops2, a, 16); });
    if (fmtprops2k) M.add_shim("vkGetPhysicalDeviceFormatProperties2KHR", [=](Machine& m, const uint64_t* a) { return fake_props(m, a[0], uint32_t(a[1]), a[2], fmtprops2k, a, 16); });

    M.add_shim("vkGetPhysicalDeviceImageFormatProperties", [=](Machine& m, const uint64_t* a) -> uint64_t {   // pd, format, type, tiling, usage, flags, pProps
        decide(reinterpret_cast<VkPhysicalDevice>(a[0])); const Block* b = block_of(uint32_t(a[1])); if (!g_emulate || !b) return imgprops(m, a);
        uint64_t b2[8]; std::copy(a, a + 8, b2); b2[1] = uint64_t(decoded_format(*b)); b2[4] &= ~uint64_t(VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT); return imgprops(m, b2); });
    for (auto [name, orig] : {std::pair<const char*, Machine::Shim>{"vkGetPhysicalDeviceImageFormatProperties2", imgprops2}, {"vkGetPhysicalDeviceImageFormatProperties2KHR", imgprops2k}}) {
        if (!orig) continue;
        M.add_shim(name, [=](Machine& m, const uint64_t* a) -> uint64_t {   // pd, pImageFormatInfo {format @16}, pProperties
            decide(reinterpret_cast<VkPhysicalDevice>(a[0])); const Block* b = a[1] ? block_of(m.mem().read<uint32_t>(a[1] + 16)) : nullptr; if (!g_emulate || !b) return orig(m, a);
            return with_field(m, a[1] + 16, uint32_t(decoded_format(*b)), [&] { return orig(m, a); }); });
    }
    const uint64_t astc_off = offsetof(VkPhysicalDeviceFeatures, textureCompressionASTC_LDR);
    M.add_shim("vkGetPhysicalDeviceFeatures", [=](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = feats(m, a); decide(reinterpret_cast<VkPhysicalDevice>(a[0])); if (g_emulate && a[1]) m.mem().write<uint32_t>(a[1] + astc_off, 1); return r; });
    for (auto [name, orig] : {std::pair<const char*, Machine::Shim>{"vkGetPhysicalDeviceFeatures2", feats2}, {"vkGetPhysicalDeviceFeatures2KHR", feats2k}}) {
        if (!orig) continue;
        M.add_shim(name, [=](Machine& m, const uint64_t* a) -> uint64_t { uint64_t r = orig(m, a); decide(reinterpret_cast<VkPhysicalDevice>(a[0])); if (g_emulate && a[1]) m.mem().write<uint32_t>(a[1] + 16 + astc_off, 1); return r; });
    }

    auto create_device = M.shim("vkCreateDevice");   // physicalDevice, pCreateInfo, pAllocator, pDevice
    M.add_shim("vkCreateDevice", [=](Machine& m, const uint64_t* a) -> uint64_t {
        // The engine was told ASTC works, so it asks for the feature. A driver without ASTC refuses that (and the Windows loader crashes while handling the refusal),
        // so the flag is taken out of the request for the driver, and put back afterwards. The emulation does not need the driver's help.
        decide(reinterpret_cast<VkPhysicalDevice>(a[0]));
        if (!g_emulate || !a[1]) return create_device(m, a);
        std::vector<uint64_t> cleared;
        auto clear_at = [&](uint64_t at) { if (m.mem().read<uint32_t>(at)) { m.mem().write<uint32_t>(at, 0); cleared.push_back(at); } };
        if (uint64_t pf = m.mem().read<uint64_t>(a[1] + 64)) clear_at(pf + astc_off);
        for (uint64_t n = m.mem().read<uint64_t>(a[1] + 8); n; n = m.mem().read<uint64_t>(n + 8))
            if (m.mem().read<uint32_t>(n) == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) clear_at(n + 16 + astc_off);
        std::fprintf(stderr, "[vk] ASTC feature left out of the device request (%zu cleared)\n", cleared.size());
        uint64_t r = create_device(m, a);
        for (uint64_t at : cleared) m.mem().write<uint32_t>(at, 1);
        return r; });

    // ---- images: created as RGBA8 in place of ASTC
    auto create_image = M.shim("vkCreateImage");   // device, pCreateInfo {flags @16, format @24}, pAllocator, pImage
    M.add_shim("vkCreateImage", [=](Machine& m, const uint64_t* a) -> uint64_t {
        const Block* b = g_emulate && a[1] ? block_of(m.mem().read<uint32_t>(a[1] + 24)) : nullptr; if (!b) return create_image(m, a);
        uint32_t flags = m.mem().read<uint32_t>(a[1] + 16); m.mem().write<uint32_t>(a[1] + 16, flags & ~uint32_t(VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT));
        uint64_t r = with_field(m, a[1] + 24, uint32_t(decoded_format(*b)), [&] { return create_image(m, a); }); m.mem().write<uint32_t>(a[1] + 16, flags);
        if (uint32_t(r) == VK_SUCCESS) g_images[m.mem().read<uint64_t>(a[3])] = b;
        return r; });
    auto create_view = M.shim("vkCreateImageView");   // device, pCreateInfo {image @24, format @36}, pAllocator, pView
    M.add_shim("vkCreateImageView", [=](Machine& m, const uint64_t* a) -> uint64_t {
        if (!g_emulate || !a[1]) return create_view(m, a);
        auto it = g_images.find(m.mem().read<uint64_t>(a[1] + 24)); if (it == g_images.end()) return create_view(m, a);
        return with_field(m, a[1] + 36, uint32_t(decoded_format(*it->second)), [&] { return create_view(m, a); }); });
    auto destroy_image = M.shim("vkDestroyImage");
    M.add_shim("vkDestroyImage", [=](Machine& m, const uint64_t* a) -> uint64_t { g_images.erase(a[1]); return destroy_image(m, a); });

    // ---- uploads: decode the compressed data on the host and copy the result
    auto copy_b2i = M.shim("vkCmdCopyBufferToImage");   // cmd, buffer, image, layout, count, pRegions
    M.add_shim("vkCmdCopyBufferToImage", [=](Machine& m, const uint64_t* a) -> uint64_t {
        auto it = g_emulate ? g_images.find(a[2]) : g_images.end(); if (it == g_images.end()) return copy_b2i(m, a);
        const Block& b = *it->second; const uint32_t count = uint32_t(a[4]); const uint64_t regions = a[5];
        VkProc<PFN_vkCreateBuffer> createBuffer; VkProc<PFN_vkGetBufferMemoryRequirements> req; VkProc<PFN_vkAllocateMemory> alloc; VkProc<PFN_vkBindBufferMemory> bind;
        VkProc<PFN_vkMapMemory> map; VkProc<PFN_vkCmdCopyBufferToImage> copy;
        if (!(createBuffer.get("vkCreateBuffer") && req.get("vkGetBufferMemoryRequirements") && alloc.get("vkAllocateMemory") && bind.get("vkBindBufferMemory") && map.get("vkMapMemory") && copy.get("vkCmdCopyBufferToImage"))) return 0;
        // layout of VkBufferImageCopy (56 bytes): bufferOffset 0, bufferRowLength 8, bufferImageHeight 12, subresource 16 (aspect, mip, baseLayer, layerCount), imageOffset 32, imageExtent 44
        struct Job { VkBufferImageCopy r; uint64_t out; size_t in_size; const uint8_t* in; }; std::vector<Job> jobs; uint64_t total = 0;
        for (uint32_t i = 0; i < count; i++) {
            VkBufferImageCopy r; std::memcpy(&r, m.mem().ptr(regions + 56 * i, 56), 56);
            const uint32_t w = r.imageExtent.width, h = r.imageExtent.height, layers = r.imageSubresource.layerCount;
            const uint32_t row_texels = r.bufferRowLength ? r.bufferRowLength : w, rows = r.bufferImageHeight ? r.bufferImageHeight : h;
            const uint64_t layer_in = uint64_t((rows + b.h - 1) / b.h) * ((row_texels + b.w - 1) / b.w) * 16;
            const uint8_t* in = vk_mapped_buffer_data(a[1], r.bufferOffset);
            if (!in) { static int warned = 0; if (warned++ < 5) std::fprintf(stderr, "[vk] an ASTC upload reads from memory the host cannot see; the texture stays empty\n"); continue; }
            jobs.push_back({r, total, layer_in * layers, in});
            total += (uint64_t(w) * h * 4) * layers;
        }
        if (jobs.empty() || !total) return 0;
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = total; bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE; VkBuffer buf;
        VkDevice dev = vk_device(); if (createBuffer.f(dev, &bi, nullptr, &buf) != VK_SUCCESS) return 0;
        VkMemoryRequirements mr; req.f(dev, buf, &mr); uint32_t type = host_memory_type(mr.memoryTypeBits); VkDeviceMemory mem = VK_NULL_HANDLE; void* p = nullptr;
        if (type != ~0u) { VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = mr.size; ai.memoryTypeIndex = type; if (alloc.f(dev, &ai, nullptr, &mem) == VK_SUCCESS && bind.f(dev, buf, mem, 0) == VK_SUCCESS) map.f(dev, mem, 0, VK_WHOLE_SIZE, 0, &p); }
        if (!p) { std::fprintf(stderr, "[vk] could not make room for decoded ASTC data\n"); VkProc<PFN_vkDestroyBuffer> db; if (db.get("vkDestroyBuffer")) db.f(dev, buf, nullptr); return 0; }
        std::vector<VkBufferImageCopy> out;
        for (Job& j : jobs) {
            const VkBufferImageCopy& r = j.r; const uint32_t w = r.imageExtent.width, h = r.imageExtent.height, layers = r.imageSubresource.layerCount;
            const uint32_t row_texels = r.bufferRowLength ? r.bufferRowLength : w, rows = r.bufferImageHeight ? r.bufferImageHeight : h; const uint64_t layer_in = j.in_size / std::max<uint32_t>(1, layers);
            for (uint32_t l = 0; l < layers; l++) {
                // The compressed rows are `row_texels` wide in the buffer; astcenc wants them tight, so a wider buffer row is decoded at that width and cropped.
                std::vector<uint8_t> wide; uint8_t* dst = static_cast<uint8_t*>(p) + j.out + uint64_t(w) * h * 4 * l;
                if (row_texels == w) decoder().decode(b, j.in + layer_in * l, size_t(layer_in), w, h, dst);
                else { wide.resize(size_t(row_texels) * std::max(rows, h) * 4); decoder().decode(b, j.in + layer_in * l, size_t(layer_in), row_texels, std::max(rows, h), wide.data()); for (uint32_t y = 0; y < h; y++) std::memcpy(dst + size_t(y) * w * 4, wide.data() + size_t(y) * row_texels * 4, size_t(w) * 4); }
            }
            VkBufferImageCopy o = r; o.bufferOffset = j.out; o.bufferRowLength = 0; o.bufferImageHeight = 0; out.push_back(o);
        }
        copy.f(reinterpret_cast<VkCommandBuffer>(a[0]), buf, VkImage(a[2]), VkImageLayout(a[3]), uint32_t(out.size()), out.data());
        g_temps[a[0]].push_back({buf, mem}); return 0; });

    // ---- the decoded data can be released once the commands that read it have run
    for (const char* name : {"vkQueueSubmit", "vkQueueSubmit2", "vkQueueSubmit2KHR"}) {
        auto orig = M.shim(name); if (!orig) continue; const bool v2 = std::string(name) != "vkQueueSubmit";
        M.add_shim(name, [=](Machine& m, const uint64_t* a) -> uint64_t {   // queue, submitCount, pSubmits, fence
            std::vector<uint64_t> used;
            if (!g_temps.empty()) for (uint32_t i = 0; i < uint32_t(a[1]); i++) {
                if (!v2) { uint64_t s = a[2] + 72 * i; uint32_t n = m.mem().read<uint32_t>(s + 40); uint64_t cbs = m.mem().read<uint64_t>(s + 48); for (uint32_t k = 0; k < n; k++) used.push_back(m.mem().read<uint64_t>(cbs + 8 * k)); }
                else { uint64_t s = a[2] + 64 * i; uint32_t n = m.mem().read<uint32_t>(s + 32); uint64_t cbs = m.mem().read<uint64_t>(s + 40); for (uint32_t k = 0; k < n; k++) used.push_back(m.mem().read<uint64_t>(cbs + 32 * k + 16)); }
            }
            uint64_t r = orig(m, a); bool any = false; for (uint64_t cb : used) any = any || g_temps.count(cb);
            if (any) { VkProc<PFN_vkQueueWaitIdle> idle; if (idle.get("vkQueueWaitIdle")) idle.f(reinterpret_cast<VkQueue>(a[0])); for (uint64_t cb : used) { auto it = g_temps.find(cb); if (it != g_temps.end()) { free_temps(vk_device(), it->second); g_temps.erase(it); } } }
            return r; });
    }
}

}  // namespace gru
