// Render quality for native Vulkan: the game draws into images larger than the window and the host shrinks them into the real swapchain.
// Shrinking by a whole factor averages the extra pixels, which is supersampling anti-aliasing.
//
// How it works: the game is told the surface is `scale` times larger than it is. Its swapchain is replaced by a real one at the window's size plus
// "virtual" images of the size the game asked for. Acquiring hands out a virtual image; presenting blits it (linear filter) into the next real image and presents that.
#include <atomic>
#include <cstring>
#include "gru/vk.h"
#include "vk_shaders.h"
#include "../shaders/third_party/AreaTex.h"
#include "../shaders/third_party/SearchTex.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace gru {

const std::string& antialiasing();   // aa.cpp: "off", "lite", "fxaa" or "smaa"

namespace {

int g_present_pref = 0;   // 0: the mode the game asked for; 1: smoothest mode that is not tied to the display rate (mailbox, else immediate); 2: immediate (no limit at all), else mailbox
float g_scale = 1.0f; bool g_fxaa = false, g_lite = false, g_smaa = false;
std::atomic<bool> g_ol_on{false}; std::atomic<float> g_ol[4] = {0, 0, 0, 0};   // the outline asked for by the game side
VkBuffer g_ol_buf = VK_NULL_HANDLE; VkDeviceMemory g_ol_mem = VK_NULL_HANDLE; VkDeviceSize g_ol_size = 0;
std::string g_shot_prefix; int g_shot_every = 1; long g_shot_count = 0;   // GRU_VK_SCALE_SHOT=<prefix>[,every]: the shrunk frame as a PPM (development aid)

struct Slot {
    VkImage edges_image = VK_NULL_HANDLE, blend_image = VK_NULL_HANDLE; VkDeviceMemory edges_memory = VK_NULL_HANDLE, blend_memory = VK_NULL_HANDLE; VkImageView edges_view = VK_NULL_HANDLE, blend_view = VK_NULL_HANDLE;
    VkFramebuffer edges_fb = VK_NULL_HANDLE, blend_fb = VK_NULL_HANDLE; VkDescriptorSet set_edges = VK_NULL_HANDLE, set_blend = VK_NULL_HANDLE, set_neigh = VK_NULL_HANDLE;
    VkImage aa_image = VK_NULL_HANDLE; VkDeviceMemory aa_memory = VK_NULL_HANDLE; VkImageView aa_view = VK_NULL_HANDLE, src_view = VK_NULL_HANDLE; VkFramebuffer framebuffer = VK_NULL_HANDLE; VkDescriptorSet set = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; VkCommandBuffer cb = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE, done = VK_NULL_HANDLE; VkFence fence = VK_NULL_HANDLE; bool pending = false;
    VkBuffer readback = VK_NULL_HANDLE; VkDeviceMemory readback_memory = VK_NULL_HANDLE; uint8_t* readback_ptr = nullptr;
};
struct Chain {
    VkSwapchainKHR real = VK_NULL_HANDLE; VkExtent2D real_extent{}, virtual_extent{}; VkFormat format = VK_FORMAT_UNDEFINED;
    std::vector<VkImage> real_images; std::vector<Slot> slots; VkCommandPool pool = VK_NULL_HANDLE; uint32_t next = 0;
    bool smaa = false; VkRenderPass smaa_rp_edges = VK_NULL_HANDLE, smaa_rp_blend = VK_NULL_HANDLE; VkPipeline smaa_p_edges = VK_NULL_HANDLE, smaa_p_blend = VK_NULL_HANDLE, smaa_p_neigh = VK_NULL_HANDLE; VkDescriptorPool smaa_pool = VK_NULL_HANDLE;
    bool fxaa = false; VkRenderPass render_pass = VK_NULL_HANDLE; VkPipeline pipeline = VK_NULL_HANDLE; VkDescriptorPool desc_pool = VK_NULL_HANDLE;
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
    PFN_vkQueueSubmit submit = nullptr; PFN_vkDeviceWaitIdle deviceIdle = nullptr; PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR surfaceCaps = nullptr; PFN_vkGetPhysicalDeviceSurfacePresentModesKHR presentModes = nullptr;
    PFN_vkCreateBuffer createBuffer = nullptr; PFN_vkDestroyBuffer destroyBuffer = nullptr; PFN_vkGetBufferMemoryRequirements bufReq = nullptr; PFN_vkBindBufferMemory bindBuffer = nullptr;
    PFN_vkMapMemory map = nullptr; PFN_vkCmdCopyImageToBuffer copyToBuffer = nullptr;
    PFN_vkCreateShaderModule createShader = nullptr; PFN_vkDestroyShaderModule destroyShader = nullptr; PFN_vkCreateDescriptorSetLayout createDsl = nullptr; PFN_vkDestroyDescriptorSetLayout destroyDsl = nullptr;
    PFN_vkCreatePipelineLayout createPl = nullptr; PFN_vkDestroyPipelineLayout destroyPl = nullptr; PFN_vkCreateSampler createSampler = nullptr; PFN_vkDestroySampler destroySampler = nullptr;
    PFN_vkCreateDescriptorPool createDescPool = nullptr; PFN_vkDestroyDescriptorPool destroyDescPool = nullptr; PFN_vkAllocateDescriptorSets allocSets = nullptr; PFN_vkUpdateDescriptorSets updateSets = nullptr;
    PFN_vkCreateRenderPass createRp = nullptr; PFN_vkDestroyRenderPass destroyRp = nullptr; PFN_vkCreateFramebuffer createFb = nullptr; PFN_vkDestroyFramebuffer destroyFb = nullptr;
    PFN_vkCreateImageView createView = nullptr; PFN_vkDestroyImageView destroyView = nullptr; PFN_vkCreateGraphicsPipelines createGfx = nullptr; PFN_vkDestroyPipeline destroyPipeline = nullptr;
    PFN_vkCmdBeginRenderPass cmdBeginRp = nullptr; PFN_vkCmdEndRenderPass cmdEndRp = nullptr; PFN_vkCmdBindPipeline cmdBindPipe = nullptr; PFN_vkCmdBindDescriptorSets cmdBindSets = nullptr;
    PFN_vkCmdCopyBufferToImage copyToImage = nullptr; PFN_vkCmdPushConstants cmdPush = nullptr; PFN_vkCmdDraw cmdDraw = nullptr;
    bool ok = false;
    bool load() {
        if (ok) return true;
#define L(member, name) if (!(member = reinterpret_cast<decltype(member)>(vk_host_proc(name)))) return false
        L(createSwapchain, "vkCreateSwapchainKHR"); L(getImages, "vkGetSwapchainImagesKHR"); L(destroySwapchain, "vkDestroySwapchainKHR"); L(acquire, "vkAcquireNextImageKHR");
        L(present, "vkQueuePresentKHR"); L(createImage, "vkCreateImage"); L(destroyImage, "vkDestroyImage"); L(imageReq, "vkGetImageMemoryRequirements"); L(allocMem, "vkAllocateMemory");
        L(freeMem, "vkFreeMemory"); L(bindImage, "vkBindImageMemory"); L(memProps, "vkGetPhysicalDeviceMemoryProperties"); L(createPool, "vkCreateCommandPool"); L(destroyPool, "vkDestroyCommandPool");
        L(allocCb, "vkAllocateCommandBuffers"); L(resetCb, "vkResetCommandBuffer"); L(begin, "vkBeginCommandBuffer"); L(end, "vkEndCommandBuffer"); L(barrier, "vkCmdPipelineBarrier");
        L(blit, "vkCmdBlitImage"); L(createSem, "vkCreateSemaphore"); L(destroySem, "vkDestroySemaphore"); L(createFence, "vkCreateFence"); L(destroyFence, "vkDestroyFence");
        L(waitFences, "vkWaitForFences"); L(resetFences, "vkResetFences"); L(submit, "vkQueueSubmit"); L(deviceIdle, "vkDeviceWaitIdle"); L(surfaceCaps, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"); L(presentModes, "vkGetPhysicalDeviceSurfacePresentModesKHR");
        L(createBuffer, "vkCreateBuffer"); L(destroyBuffer, "vkDestroyBuffer"); L(bufReq, "vkGetBufferMemoryRequirements"); L(bindBuffer, "vkBindBufferMemory"); L(map, "vkMapMemory");
        L(copyToBuffer, "vkCmdCopyImageToBuffer");
        L(createShader, "vkCreateShaderModule"); L(destroyShader, "vkDestroyShaderModule"); L(createDsl, "vkCreateDescriptorSetLayout"); L(destroyDsl, "vkDestroyDescriptorSetLayout");
        L(createPl, "vkCreatePipelineLayout"); L(destroyPl, "vkDestroyPipelineLayout"); L(createSampler, "vkCreateSampler"); L(destroySampler, "vkDestroySampler");
        L(createDescPool, "vkCreateDescriptorPool"); L(destroyDescPool, "vkDestroyDescriptorPool"); L(allocSets, "vkAllocateDescriptorSets"); L(updateSets, "vkUpdateDescriptorSets");
        L(createRp, "vkCreateRenderPass"); L(destroyRp, "vkDestroyRenderPass"); L(createFb, "vkCreateFramebuffer"); L(destroyFb, "vkDestroyFramebuffer");
        L(createView, "vkCreateImageView"); L(destroyView, "vkDestroyImageView"); L(createGfx, "vkCreateGraphicsPipelines"); L(destroyPipeline, "vkDestroyPipeline");
        L(cmdBeginRp, "vkCmdBeginRenderPass"); L(cmdEndRp, "vkCmdEndRenderPass"); L(cmdBindPipe, "vkCmdBindPipeline"); L(cmdBindSets, "vkCmdBindDescriptorSets"); L(cmdPush, "vkCmdPushConstants"); L(copyToImage, "vkCmdCopyBufferToImage"); L(cmdDraw, "vkCmdDraw");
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

// The anti-aliasing filter's shaders, sampler and layouts: made once, used by every swapchain.
VkShaderModule g_vs = VK_NULL_HANDLE, g_fs = VK_NULL_HANDLE; VkDescriptorSetLayout g_dsl = VK_NULL_HANDLE; VkPipelineLayout g_pl = VK_NULL_HANDLE; VkSampler g_sampler = VK_NULL_HANDLE; bool g_aa_ready = false;

bool aa_global(VkDevice device) {
    if (g_aa_ready) return true;
    VkShaderModuleCreateInfo vi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; vi.codeSize = sizeof kFullscreenVert; vi.pCode = kFullscreenVert;
    VkShaderModuleCreateInfo fi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; fi.codeSize = sizeof kFxaaFrag; fi.pCode = kFxaaFrag;
    VkDescriptorSetLayoutBinding b{}; b.binding = 0; b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b.descriptorCount = 1; b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; di.bindingCount = 1; di.pBindings = &b;
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sci.magFilter = sci.minFilter = VK_FILTER_LINEAR; sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; sci.maxLod = 0.25f; sci.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    if (F.createShader(device, &vi, nullptr, &g_vs) != VK_SUCCESS || F.createShader(device, &fi, nullptr, &g_fs) != VK_SUCCESS || F.createDsl(device, &di, nullptr, &g_dsl) != VK_SUCCESS || F.createSampler(device, &sci, nullptr, &g_sampler) != VK_SUCCESS) return false;
    VkPushConstantRange pr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 12}; VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; li.setLayoutCount = 1; li.pSetLayouts = &g_dsl; li.pushConstantRangeCount = 1; li.pPushConstantRanges = &pr;
    if (F.createPl(device, &li, nullptr, &g_pl) != VK_SUCCESS) return false;
    return g_aa_ready = true;
}

VkFormat view_format_of(VkFormat f) {   // the filter works on the stored (gamma) values, so sRGB images are read and written as plain UNORM
    switch (f) { case VK_FORMAT_B8G8R8A8_SRGB: return VK_FORMAT_B8G8R8A8_UNORM; case VK_FORMAT_R8G8B8A8_SRGB: return VK_FORMAT_R8G8B8A8_UNORM; default: return f; }
}

VkImageView make_view(VkDevice device, VkImage image, VkFormat format) {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; vi.image = image; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = format; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView v = VK_NULL_HANDLE; return F.createView(device, &vi, nullptr, &v) == VK_SUCCESS ? v : VK_NULL_HANDLE;
}

bool smaa_chain(VkDevice device, Chain& c);
void smaa_record(VkCommandBuffer cb, const Chain& c, const Slot& s);

bool aa_chain(VkDevice device, Chain& c, const VkSwapchainCreateInfoKHR& gi) {   // the filter's per-swapchain objects; false leaves the chain without it
    if (!aa_global(device)) return false;
    const VkFormat vf = view_format_of(gi.imageFormat); const uint32_t n = uint32_t(c.slots.size());
    VkAttachmentDescription at{}; at.format = vf; at.samples = VK_SAMPLE_COUNT_1_BIT; at.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE; at.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; at.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAttachmentReference ar{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}; VkSubpassDescription sp{}; sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &ar;
    VkSubpassDependency dep{}; dep.srcSubpass = 0; dep.dstSubpass = VK_SUBPASS_EXTERNAL; dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT; dep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; ri.attachmentCount = 1; ri.pAttachments = &at; ri.subpassCount = 1; ri.pSubpasses = &sp; ri.dependencyCount = 1; ri.pDependencies = &dep;
    if (F.createRp(device, &ri, nullptr, &c.render_pass) != VK_SUCCESS) return false;
    VkPipelineShaderStageCreateInfo st[2]{{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = g_vs; st[0].pName = "main"; st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = g_fs; st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO}; VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport vp{0, 0, float(c.virtual_extent.width), float(c.virtual_extent.height), 0, 1}; VkRect2D sc{{0, 0}, c.virtual_extent};
    VkPipelineViewportStateCreateInfo vs{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vs.viewportCount = 1; vs.pViewports = &vp; vs.scissorCount = 1; vs.pScissors = &sc;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba{}; cba.colorWriteMask = 0xF; VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vin; pi.pInputAssemblyState = &ia; pi.pViewportState = &vs; pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms; pi.pColorBlendState = &cb; pi.layout = g_pl; pi.renderPass = c.render_pass; pi.subpass = 0;
    if (F.createGfx(device, VK_NULL_HANDLE, 1, &pi, nullptr, &c.pipeline) != VK_SUCCESS) return false;
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, n}; VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dpi.maxSets = n; dpi.poolSizeCount = 1; dpi.pPoolSizes = &ps;
    if (F.createDescPool(device, &dpi, nullptr, &c.desc_pool) != VK_SUCCESS) return false;
    for (Slot& s : c.slots) {
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; ii.flags = vf != gi.imageFormat ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0; ii.imageType = VK_IMAGE_TYPE_2D; ii.format = gi.imageFormat; ii.extent = {c.virtual_extent.width, c.virtual_extent.height, 1};
        ii.mipLevels = ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (F.createImage(device, &ii, nullptr, &s.aa_image) != VK_SUCCESS) return false;
        VkMemoryRequirements req; F.imageReq(device, s.aa_image, &req); uint32_t t = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT); if (t == ~0u) t = memory_type(req.memoryTypeBits, 0);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = req.size; ai.memoryTypeIndex = t;
        if (t == ~0u || F.allocMem(device, &ai, nullptr, &s.aa_memory) != VK_SUCCESS || F.bindImage(device, s.aa_image, s.aa_memory, 0) != VK_SUCCESS) return false;
        s.aa_view = make_view(device, s.aa_image, vf); s.src_view = make_view(device, s.image, vf); if (!s.aa_view || !s.src_view) return false;
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fb.renderPass = c.render_pass; fb.attachmentCount = 1; fb.pAttachments = &s.aa_view; fb.width = c.virtual_extent.width; fb.height = c.virtual_extent.height; fb.layers = 1;
        VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; sa.descriptorPool = c.desc_pool; sa.descriptorSetCount = 1; sa.pSetLayouts = &g_dsl;
        if (F.createFb(device, &fb, nullptr, &s.framebuffer) != VK_SUCCESS || F.allocSets(device, &sa, &s.set) != VK_SUCCESS) return false;
        VkDescriptorImageInfo img{g_sampler, s.src_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w.dstSet = s.set; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &img;
        F.updateSets(device, 1, &w, 0, nullptr);
    }
    return !g_smaa || smaa_chain(device, c);
}


// SMAA (three passes: find edges, work out blend weights from two lookup tables, blend the neighbourhood).
VkDescriptorSetLayout g_smaa_dsl = VK_NULL_HANDLE; VkPipelineLayout g_smaa_pl = VK_NULL_HANDLE; VkSampler g_nearest = VK_NULL_HANDLE;
VkShaderModule g_smaa_mod[6]{}; VkImage g_area = VK_NULL_HANDLE, g_search = VK_NULL_HANDLE; VkDeviceMemory g_area_mem = VK_NULL_HANDLE, g_search_mem = VK_NULL_HANDLE; VkImageView g_area_view = VK_NULL_HANDLE, g_search_view = VK_NULL_HANDLE; bool g_smaa_ready = false;

bool make_image(VkDevice device, VkFormat format, uint32_t w, uint32_t h, VkImageUsageFlags usage, VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; ii.imageType = VK_IMAGE_TYPE_2D; ii.format = format; ii.extent = {w, h, 1}; ii.mipLevels = ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = usage; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (F.createImage(device, &ii, nullptr, image) != VK_SUCCESS) return false;
    VkMemoryRequirements req; F.imageReq(device, *image, &req); uint32_t t = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT); if (t == ~0u) t = memory_type(req.memoryTypeBits, 0);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = req.size; ai.memoryTypeIndex = t;
    if (t == ~0u || F.allocMem(device, &ai, nullptr, memory) != VK_SUCCESS || F.bindImage(device, *image, *memory, 0) != VK_SUCCESS) return false;
    *view = make_view(device, *image, format); return *view != VK_NULL_HANDLE;
}

bool upload_table(VkDevice device, VkImage image, VkFormat, uint32_t w, uint32_t h, const unsigned char* bytes, size_t size) {   // one-off copy of a lookup table into its image
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = size; bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buf = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; if (F.createBuffer(device, &bi, nullptr, &buf) != VK_SUCCESS) return false;
    VkMemoryRequirements br; F.bufReq(device, buf, &br); const uint32_t bt = memory_type(br.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = br.size; ai.memoryTypeIndex = bt; void* p = nullptr;
    bool ok = bt != ~0u && F.allocMem(device, &ai, nullptr, &mem) == VK_SUCCESS && F.bindBuffer(device, buf, mem, 0) == VK_SUCCESS && F.map(device, mem, 0, VK_WHOLE_SIZE, 0, &p) == VK_SUCCESS;
    if (ok) {
        std::copy(bytes, bytes + size, static_cast<unsigned char*>(p));
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.queueFamilyIndex = g_family; VkCommandPool pool = VK_NULL_HANDLE; VkCommandBuffer cb = VK_NULL_HANDLE;
        ok = F.createPool(device, &pi, nullptr, &pool) == VK_SUCCESS;
        if (ok) {
            VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ci.commandPool = pool; ci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ci.commandBufferCount = 1;
            VkCommandBufferBeginInfo bg{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bg.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            ok = F.allocCb(device, &ci, &cb) == VK_SUCCESS && F.begin(cb, &bg) == VK_SUCCESS;
            if (ok) {
                barrier_image(cb, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
                VkBufferImageCopy cp{}; cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; cp.imageExtent = {w, h, 1}; F.copyToImage(cb, buf, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
                barrier_image(cb, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
                VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
                ok = F.end(cb) == VK_SUCCESS && g_queue && F.submit(g_queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS; if (ok) F.deviceIdle(device);
            }
            F.destroyPool(device, pool, nullptr);
        }
    }
    if (buf) F.destroyBuffer(device, buf, nullptr); if (mem) F.freeMem(device, mem, nullptr);
    return ok;
}

bool smaa_global(VkDevice device) {
    if (g_smaa_ready) return true;
    static const std::pair<const uint32_t*, size_t> code[6] = {{kSmaaEdgeVert, sizeof kSmaaEdgeVert}, {kSmaaEdgeFrag, sizeof kSmaaEdgeFrag}, {kSmaaBlendVert, sizeof kSmaaBlendVert}, {kSmaaBlendFrag, sizeof kSmaaBlendFrag}, {kSmaaNeighVert, sizeof kSmaaNeighVert}, {kSmaaNeighFrag, sizeof kSmaaNeighFrag}};
    for (int i = 0; i < 6; i++) { VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; mi.codeSize = code[i].second; mi.pCode = code[i].first; if (F.createShader(device, &mi, nullptr, &g_smaa_mod[i]) != VK_SUCCESS) return false; }
    VkDescriptorSetLayoutBinding b[3]{}; for (int i = 0; i < 3; i++) { b[i].binding = i; b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b[i].descriptorCount = 1; b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT; }
    VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; di.bindingCount = 3; di.pBindings = b;
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sci.magFilter = sci.minFilter = VK_FILTER_NEAREST; sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; sci.maxLod = 0.25f;
    VkPushConstantRange pr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16}; VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; li.setLayoutCount = 1; li.pSetLayouts = &g_smaa_dsl; li.pushConstantRangeCount = 1; li.pPushConstantRanges = &pr;
    if (F.createDsl(device, &di, nullptr, &g_smaa_dsl) != VK_SUCCESS || F.createSampler(device, &sci, nullptr, &g_nearest) != VK_SUCCESS) return false;
    li.pSetLayouts = &g_smaa_dsl; if (F.createPl(device, &li, nullptr, &g_smaa_pl) != VK_SUCCESS) return false;
    const VkImageUsageFlags use = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!make_image(device, VK_FORMAT_R8G8_UNORM, AREATEX_WIDTH, AREATEX_HEIGHT, use, &g_area, &g_area_mem, &g_area_view) || !make_image(device, VK_FORMAT_R8_UNORM, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, use, &g_search, &g_search_mem, &g_search_view)) return false;
    if (!upload_table(device, g_area, VK_FORMAT_R8G8_UNORM, AREATEX_WIDTH, AREATEX_HEIGHT, areaTexBytes, AREATEX_SIZE) || !upload_table(device, g_search, VK_FORMAT_R8_UNORM, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, searchTexBytes, SEARCHTEX_SIZE)) return false;
    return g_smaa_ready = true;
}

VkRenderPass smaa_pass(VkDevice device, VkFormat format) {   // clears its target, leaves it readable by the next pass
    VkAttachmentDescription at{}; at.format = format; at.samples = VK_SAMPLE_COUNT_1_BIT; at.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE; at.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; at.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference ar{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}; VkSubpassDescription sp{}; sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &ar;
    VkSubpassDependency dep{}; dep.srcSubpass = 0; dep.dstSubpass = VK_SUBPASS_EXTERNAL; dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT; dep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; ri.attachmentCount = 1; ri.pAttachments = &at; ri.subpassCount = 1; ri.pSubpasses = &sp; ri.dependencyCount = 1; ri.pDependencies = &dep;
    VkRenderPass rp = VK_NULL_HANDLE; F.createRp(device, &ri, nullptr, &rp); return rp;
}

VkPipeline smaa_pipeline(VkDevice device, VkShaderModule vs, VkShaderModule fs, VkRenderPass rp, VkExtent2D extent) {
    VkPipelineShaderStageCreateInfo st[2]{{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = vs; st[0].pName = "main"; st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = fs; st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO}; VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport vp{0, 0, float(extent.width), float(extent.height), 0, 1}; VkRect2D sc{{0, 0}, extent};
    VkPipelineViewportStateCreateInfo vs_{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vs_.viewportCount = 1; vs_.pViewports = &vp; vs_.scissorCount = 1; vs_.pScissors = &sc;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba{}; cba.colorWriteMask = 0xF; VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vin; pi.pInputAssemblyState = &ia; pi.pViewportState = &vs_; pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms; pi.pColorBlendState = &cb; pi.layout = g_smaa_pl; pi.renderPass = rp; pi.subpass = 0;
    VkPipeline p = VK_NULL_HANDLE; F.createGfx(device, VK_NULL_HANDLE, 1, &pi, nullptr, &p); return p;
}

bool smaa_chain(VkDevice device, Chain& c) {   // the extra images, passes and descriptor sets for one swapchain; the output image and its pass come from aa_chain
    if (!smaa_global(device)) return false;
    const uint32_t n = uint32_t(c.slots.size());
    c.smaa_rp_edges = smaa_pass(device, VK_FORMAT_R8G8_UNORM); c.smaa_rp_blend = smaa_pass(device, VK_FORMAT_R8G8B8A8_UNORM); if (!c.smaa_rp_edges || !c.smaa_rp_blend) return false;
    c.smaa_p_edges = smaa_pipeline(device, g_smaa_mod[0], g_smaa_mod[1], c.smaa_rp_edges, c.virtual_extent); c.smaa_p_blend = smaa_pipeline(device, g_smaa_mod[2], g_smaa_mod[3], c.smaa_rp_blend, c.virtual_extent);
    c.smaa_p_neigh = smaa_pipeline(device, g_smaa_mod[4], g_smaa_mod[5], c.render_pass, c.virtual_extent); if (!c.smaa_p_edges || !c.smaa_p_blend || !c.smaa_p_neigh) return false;
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, n * 6}; VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dpi.maxSets = n * 3; dpi.poolSizeCount = 1; dpi.pPoolSizes = &ps;
    if (F.createDescPool(device, &dpi, nullptr, &c.smaa_pool) != VK_SUCCESS) return false;
    for (Slot& s : c.slots) {
        const VkImageUsageFlags use = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (!make_image(device, VK_FORMAT_R8G8_UNORM, c.virtual_extent.width, c.virtual_extent.height, use, &s.edges_image, &s.edges_memory, &s.edges_view)) return false;
        if (!make_image(device, VK_FORMAT_R8G8B8A8_UNORM, c.virtual_extent.width, c.virtual_extent.height, use, &s.blend_image, &s.blend_memory, &s.blend_view)) return false;
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fb.attachmentCount = 1; fb.width = c.virtual_extent.width; fb.height = c.virtual_extent.height; fb.layers = 1;
        fb.renderPass = c.smaa_rp_edges; fb.pAttachments = &s.edges_view; if (F.createFb(device, &fb, nullptr, &s.edges_fb) != VK_SUCCESS) return false;
        fb.renderPass = c.smaa_rp_blend; fb.pAttachments = &s.blend_view; if (F.createFb(device, &fb, nullptr, &s.blend_fb) != VK_SUCCESS) return false;
        VkDescriptorSet* sets[3] = {&s.set_edges, &s.set_blend, &s.set_neigh};
        for (VkDescriptorSet* d : sets) { VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; sa.descriptorPool = c.smaa_pool; sa.descriptorSetCount = 1; sa.pSetLayouts = &g_smaa_dsl; if (F.allocSets(device, &sa, d) != VK_SUCCESS) return false; }
        auto image = [](VkSampler sm, VkImageView v) { return VkDescriptorImageInfo{sm, v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; };
        VkDescriptorImageInfo info[6] = {image(g_sampler, s.src_view), image(g_sampler, s.edges_view), image(g_sampler, g_area_view), image(g_nearest, g_search_view), image(g_sampler, s.src_view), image(g_sampler, s.blend_view)};
        VkWriteDescriptorSet w[6]; VkDescriptorSet target[6] = {s.set_edges, s.set_blend, s.set_blend, s.set_blend, s.set_neigh, s.set_neigh}; const uint32_t binding[6] = {0, 0, 1, 2, 0, 1};
        for (int i = 0; i < 6; i++) { w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[i].dstSet = target[i]; w[i].dstBinding = binding[i]; w[i].descriptorCount = 1; w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[i].pImageInfo = &info[i]; }
        F.updateSets(device, 6, w, 0, nullptr);
    }
    return true;
}

void smaa_record(VkCommandBuffer cb, const Chain& c, const Slot& s) {
    const float m[4] = {1.0f / c.virtual_extent.width, 1.0f / c.virtual_extent.height, float(c.virtual_extent.width), float(c.virtual_extent.height)};
    const VkClearValue clear{}; VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; rb.renderArea = {{0, 0}, c.virtual_extent}; rb.clearValueCount = 1; rb.pClearValues = &clear;
    auto pass = [&](VkRenderPass rp, VkFramebuffer fb, VkPipeline pipe, VkDescriptorSet set) {
        rb.renderPass = rp; rb.framebuffer = fb; F.cmdBeginRp(cb, &rb, VK_SUBPASS_CONTENTS_INLINE); F.cmdBindPipe(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        F.cmdBindSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_smaa_pl, 0, 1, &set, 0, nullptr); F.cmdPush(cb, g_smaa_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16, m); F.cmdDraw(cb, 3, 1, 0, 0); F.cmdEndRp(cb);
    };
    pass(c.smaa_rp_edges, s.edges_fb, c.smaa_p_edges, s.set_edges); pass(c.smaa_rp_blend, s.blend_fb, c.smaa_p_blend, s.set_blend); pass(c.render_pass, s.framebuffer, c.smaa_p_neigh, s.set_neigh);
}

void destroy_chain(VkDevice device, Chain& c) {
    F.deviceIdle(device);
    for (Slot& s : c.slots) {
        if (s.readback) F.destroyBuffer(device, s.readback, nullptr); if (s.readback_memory) F.freeMem(device, s.readback_memory, nullptr);
        if (s.acquired) F.destroySem(device, s.acquired, nullptr); if (s.done) F.destroySem(device, s.done, nullptr); if (s.fence) F.destroyFence(device, s.fence, nullptr);
        if (s.framebuffer) F.destroyFb(device, s.framebuffer, nullptr); if (s.aa_view) F.destroyView(device, s.aa_view, nullptr); if (s.src_view) F.destroyView(device, s.src_view, nullptr);
        if (s.edges_fb) F.destroyFb(device, s.edges_fb, nullptr); if (s.blend_fb) F.destroyFb(device, s.blend_fb, nullptr);
        if (s.edges_view) F.destroyView(device, s.edges_view, nullptr); if (s.blend_view) F.destroyView(device, s.blend_view, nullptr);
        if (s.edges_image) F.destroyImage(device, s.edges_image, nullptr); if (s.blend_image) F.destroyImage(device, s.blend_image, nullptr);
        if (s.edges_memory) F.freeMem(device, s.edges_memory, nullptr); if (s.blend_memory) F.freeMem(device, s.blend_memory, nullptr);
        if (s.aa_image) F.destroyImage(device, s.aa_image, nullptr); if (s.aa_memory) F.freeMem(device, s.aa_memory, nullptr);
        if (s.image) F.destroyImage(device, s.image, nullptr); if (s.memory) F.freeMem(device, s.memory, nullptr);
    }
    if (c.smaa_pool) F.destroyDescPool(device, c.smaa_pool, nullptr); for (VkPipeline p : {c.smaa_p_edges, c.smaa_p_blend, c.smaa_p_neigh}) if (p) F.destroyPipeline(device, p, nullptr);
    for (VkRenderPass r : {c.smaa_rp_edges, c.smaa_rp_blend}) if (r) F.destroyRp(device, r, nullptr);
    if (c.desc_pool) F.destroyDescPool(device, c.desc_pool, nullptr); if (c.pipeline) F.destroyPipeline(device, c.pipeline, nullptr); if (c.render_pass) F.destroyRp(device, c.render_pass, nullptr);
    if (c.pool) F.destroyPool(device, c.pool, nullptr);
    c.slots.clear();
}

// Four thin solid bars copied onto the finished frame (the image is in TRANSFER_DST). One buffer of solid colour serves all four.
void draw_outline(VkCommandBuffer cb, VkDevice device, VkImage dst, VkExtent2D e, VkFormat fmt) {
    const int W = int(e.width), H = int(e.height); int box[4], t = 0; if (!outline_box(W, H, box, t)) return; const int x0 = box[0], y0 = box[1], x1 = box[2], y1 = box[3];
    const VkDeviceSize need = VkDeviceSize(4) * t * std::max(W, H);
    if (!g_ol_buf || g_ol_size < need) {
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = need; bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VkBuffer buf = VK_NULL_HANDLE; if (F.createBuffer(device, &bi, nullptr, &buf) != VK_SUCCESS) return;
        VkMemoryRequirements br; F.bufReq(device, buf, &br); const uint32_t bt = memory_type(br.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize = br.size; ai.memoryTypeIndex = bt; VkDeviceMemory mem = VK_NULL_HANDLE; void* p = nullptr;
        if (bt == ~0u || F.allocMem(device, &ai, nullptr, &mem) != VK_SUCCESS || F.bindBuffer(device, buf, mem, 0) != VK_SUCCESS || F.map(device, mem, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) { F.destroyBuffer(device, buf, nullptr); return; }
        const bool bgra = fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB; const uint8_t px[4] = {uint8_t(bgra ? 40 : 255), 215, uint8_t(bgra ? 255 : 40), 255};   // warm yellow
        for (VkDeviceSize i = 0; i + 4 <= need; i += 4) std::memcpy(static_cast<uint8_t*>(p) + i, px, 4);
        g_ol_buf = buf; g_ol_mem = mem; g_ol_size = need;
    }
    barrier_image(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    auto region = [&](int x, int y, int w, int h, uint32_t row) { VkBufferImageCopy r{}; r.bufferRowLength = row; r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; r.imageOffset = {x, y, 0}; r.imageExtent = {uint32_t(w), uint32_t(h), 1}; return r; };
    const VkBufferImageCopy rg[4] = { region(x0, y0, x1 - x0, t, uint32_t(W)), region(x0, y1 - t, x1 - x0, t, uint32_t(W)), region(x0, y0 + t, t, y1 - y0 - 2 * t, uint32_t(t)), region(x1 - t, y0 + t, t, y1 - y0 - 2 * t, uint32_t(t)) };
    F.copyToImage(cb, g_ol_buf, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 4, rg);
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

void set_outline(float x0, float y0, float x1, float y1, bool on) { g_ol[0] = x0; g_ol[1] = y0; g_ol[2] = x1; g_ol[3] = y1; g_ol_on = on; }
bool outline_box(int W, int H, int b[4], int& t) {
    if (!g_ol_on.load()) return false; t = std::max(3, H / 180);
    b[0] = std::max(0, int(g_ol[0] * W) - t); b[1] = std::max(0, int(g_ol[1] * H) - t); b[2] = std::min(W, int(g_ol[2] * W) + t); b[3] = std::min(H, int(g_ol[3] * H) + t);
    return b[2] - b[0] >= 2 * t + 2 && b[3] - b[1] >= 2 * t + 2;
}
void set_vulkan_present(int pref) { g_present_pref = pref; }
void set_vulkan_render_scale(float scale) { g_scale = std::min(std::max(scale, 1.0f), 4.0f); }

void install_vk_scale(Machine& M, bool has_window) {
    g_lite = antialiasing() == "lite"; g_smaa = antialiasing() == "smaa"; g_fxaa = g_lite || g_smaa || antialiasing() == "fxaa";
    if (g_scale < 1.01f && !g_fxaa && !std::getenv("GRU_VK_SCALE_SHOT")) return;   // the shot aid also works with no filtering, for before/after pictures
    if (const char* shot = std::getenv("GRU_VK_SCALE_SHOT")) { std::string v = shot; size_t k = v.rfind(','); g_shot_prefix = k == std::string::npos ? v : v.substr(0, k); g_shot_every = k == std::string::npos ? 1 : std::max(1, std::atoi(v.c_str() + k + 1)); }
    std::fprintf(stderr, "[vk] render quality %.2fx, anti-aliasing %s\n", g_scale, g_lite ? "lite" : g_smaa ? "SMAA" : g_fxaa ? "FXAA" : "off");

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
        ri.preTransform = gi->preTransform; ri.compositeAlpha = gi->compositeAlpha; ri.presentMode = gi->presentMode; ri.clipped = gi->clipped;
        if (g_present_pref && F.presentModes) {   // a frame-rate limit above the display rate (or none) needs a mode that does not wait for the display
            uint32_t pn = 0; F.presentModes(vk_physical_device(), gi->surface, &pn, nullptr); std::vector<VkPresentModeKHR> pv(pn);
            if (pn && F.presentModes(vk_physical_device(), gi->surface, &pn, pv.data()) == VK_SUCCESS) {
                auto has = [&](VkPresentModeKHR x) { return std::find(pv.begin(), pv.begin() + pn, x) != pv.begin() + pn; };
                const VkPresentModeKHR first = g_present_pref == 2 ? VK_PRESENT_MODE_IMMEDIATE_KHR : VK_PRESENT_MODE_MAILBOX_KHR, second = g_present_pref == 2 ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_IMMEDIATE_KHR;
                if (has(first)) ri.presentMode = first; else if (has(second)) ri.presentMode = second;
                static bool said = false; if (!said) { said = true; std::fprintf(stderr, "[vk] present mode %d (the game asked for %d)\n", int(ri.presentMode), int(gi->presentMode)); } } } ri.oldSwapchain = gi->oldSwapchain;
        VkSwapchainKHR sc = VK_NULL_HANDLE; VkResult r = F.createSwapchain(device, &ri, nullptr, &sc); if (r != VK_SUCCESS) return ret32(r);
        Chain c; c.real = sc; c.real_extent = real; c.virtual_extent = gi->imageExtent; c.format = gi->imageFormat;
        uint32_t n = 0; F.getImages(device, sc, &n, nullptr); c.real_images.resize(n); F.getImages(device, sc, &n, c.real_images.data());
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pi.queueFamilyIndex = g_family;
        if (F.createPool(device, &pi, nullptr, &c.pool) != VK_SUCCESS) { F.destroySwapchain(device, sc, nullptr); return create(m, a); }
        c.slots.resize(n); bool good = true;
        for (Slot& s : c.slots) {
            VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; ii.imageType = VK_IMAGE_TYPE_2D; ii.format = gi->imageFormat; ii.extent = {gi->imageExtent.width, gi->imageExtent.height, 1}; ii.mipLevels = 1;
            ii.arrayLayers = std::max(1u, gi->imageArrayLayers); ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = gi->imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | (g_fxaa ? VK_IMAGE_USAGE_SAMPLED_BIT : 0); if (g_fxaa && view_format_of(gi->imageFormat) != gi->imageFormat) ii.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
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
        if (good && g_fxaa) { c.fxaa = aa_chain(device, c, *gi); c.smaa = c.fxaa && g_smaa; if (!c.fxaa) std::fprintf(stderr, "[vk] anti-aliasing: could not set up the filter; continuing without it\n"); }
        if (!good) { destroy_chain(device, c); F.destroySwapchain(device, sc, nullptr); std::fprintf(stderr, "[vk] render quality: could not create the larger images; using the normal size\n"); return create(m, a); }
        std::fprintf(stderr, "[vk] render quality: game %ux%u -> window %ux%u (%u images)%s\n", c.virtual_extent.width, c.virtual_extent.height, real.width, real.height, n, c.smaa ? ", SMAA on" : c.fxaa ? ", FXAA on" : "");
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
        VkImage blit_from = s.image;
        if (c.fxaa) {   // the filter reads the game's picture and writes a smoothed copy, which is what gets shrunk below
            barrier_image(s.cb, s.image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
            if (c.smaa) smaa_record(s.cb, c, s); else {
            VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; rb.renderPass = c.render_pass; rb.framebuffer = s.framebuffer; rb.renderArea = {{0, 0}, c.virtual_extent};
            F.cmdBeginRp(s.cb, &rb, VK_SUBPASS_CONTENTS_INLINE); F.cmdBindPipe(s.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pipeline); F.cmdBindSets(s.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl, 0, 1, &s.set, 0, nullptr);
            const float rcp[3] = {1.0f / c.virtual_extent.width, 1.0f / c.virtual_extent.height, g_lite ? 1.0f : 0.0f}; F.cmdPush(s.cb, g_pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 12, rcp); F.cmdDraw(s.cb, 3, 1, 0, 0); F.cmdEndRp(s.cb);
            }
            blit_from = s.aa_image;
        } else barrier_image(s.cb, s.image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        barrier_image(s.cb, dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageBlit bl{}; bl.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; bl.dstSubresource = bl.srcSubresource;
        bl.srcOffsets[1] = {int32_t(c.virtual_extent.width), int32_t(c.virtual_extent.height), 1}; bl.dstOffsets[1] = {int32_t(c.real_extent.width), int32_t(c.real_extent.height), 1};
        F.blit(s.cb, blit_from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
        draw_outline(s.cb, device, dst, c.real_extent, c.format);
        const bool shot = s.readback_ptr && !g_shot_prefix.empty() && g_shot_count % g_shot_every == 0;
        if (shot) {
            barrier_image(s.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            VkBufferImageCopy cp{}; cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; cp.imageExtent = {c.real_extent.width, c.real_extent.height, 1}; F.copyToBuffer(s.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.readback, 1, &cp);
            barrier_image(s.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_READ_BIT, 0);
        } else barrier_image(s.cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, 0);
        barrier_image(s.cb, s.image, c.fxaa ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, c.fxaa ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_TRANSFER_READ_BIT, 0);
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
