// The debug menu's Vulkan renderer: drawn onto the game's swapchain image just before it is presented.
#include "gru/overlay.h"
#include "gru/vk.h"

#include <algorithm>
#include <cstdio>

#include "imgui.h"
#include "imgui_impl_vulkan.h"

namespace gru::overlay {
namespace {
struct Target { VkImageView view = VK_NULL_HANDLE; VkFramebuffer fb = VK_NULL_HANDLE; VkCommandBuffer cb = VK_NULL_HANDLE; VkFence fence = VK_NULL_HANDLE; };
struct State {
    VkDevice device = VK_NULL_HANDLE; VkSwapchainKHR swapchain = VK_NULL_HANDLE; VkFormat format = VK_FORMAT_UNDEFINED;
    VkRenderPass pass = VK_NULL_HANDLE; VkCommandPool pool = VK_NULL_HANDLE; std::vector<Target> targets; bool backend = false, failed = false;
} S;

#define VK(name) reinterpret_cast<PFN_##name>(vk_host_proc(#name))

void drop_targets() {
    if (!S.device) return;
    VK(vkDeviceWaitIdle)(S.device);
    for (Target& t : S.targets) {
        if (t.fb) VK(vkDestroyFramebuffer)(S.device, t.fb, nullptr);
        if (t.view) VK(vkDestroyImageView)(S.device, t.view, nullptr);
        if (t.fence) VK(vkDestroyFence)(S.device, t.fence, nullptr);
    }
    S.targets.clear();
    if (S.pool) VK(vkDestroyCommandPool)(S.device, S.pool, nullptr);
    S.pool = VK_NULL_HANDLE; S.swapchain = VK_NULL_HANDLE;
}

bool make_pass(VkDevice device, VkFormat format) {
    VkAttachmentDescription at{}; at.format = format; at.samples = VK_SAMPLE_COUNT_1_BIT; at.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; at.initialLayout = at.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}; VkSubpassDescription sub{}; sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sub.colorAttachmentCount = 1; sub.pColorAttachments = &ref;
    VkSubpassDependency dep{}; dep.srcSubpass = VK_SUBPASS_EXTERNAL; dep.dstSubpass = 0; dep.srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT; dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; ci.attachmentCount = 1; ci.pAttachments = &at; ci.subpassCount = 1; ci.pSubpasses = &sub; ci.dependencyCount = 1; ci.pDependencies = &dep;
    return VK(vkCreateRenderPass)(device, &ci, nullptr, &S.pass) == VK_SUCCESS;
}

bool setup(const VulkanFrame& f) {
    if (S.device != f.device) { S = State{}; S.device = f.device; }   // a new device: the old one's objects went with it
    drop_targets();
    const uint32_t count = uint32_t(f.images->size());
    if (S.format != f.format) {
        if (S.backend) { ImGui_ImplVulkan_Shutdown(); S.backend = false; }
        if (S.pass) VK(vkDestroyRenderPass)(S.device, S.pass, nullptr);
        S.pass = VK_NULL_HANDLE; if (!make_pass(f.device, f.format)) return false;
        S.format = f.format;
    }
    if (!S.backend) {
        if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_0, [](const char* n, void*) { return reinterpret_cast<PFN_vkVoidFunction>(vk_host_proc(n)); }, nullptr)) return false;
        ImGui_ImplVulkan_InitInfo ii{}; ii.ApiVersion = VK_API_VERSION_1_0; ii.Instance = f.instance; ii.PhysicalDevice = f.physical; ii.Device = f.device; ii.QueueFamily = f.family; ii.Queue = f.queue;
        ii.DescriptorPoolSize = 8; ii.RenderPass = S.pass; ii.MinImageCount = 2; ii.ImageCount = std::max(2u, count);
        if (!ImGui_ImplVulkan_Init(&ii)) return false;
        S.backend = true;
        VkPhysicalDeviceProperties properties{}; VK(vkGetPhysicalDeviceProperties)(f.physical, &properties);
        detail::diagnostics_renderer(properties.deviceName, "Vulkan");
    }
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pi.queueFamilyIndex = f.family;
    if (VK(vkCreateCommandPool)(f.device, &pi, nullptr, &S.pool) != VK_SUCCESS) return false;
    S.targets.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        Target& t = S.targets[i];
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; vi.image = (*f.images)[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = f.format; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (VK(vkCreateImageView)(f.device, &vi, nullptr, &t.view) != VK_SUCCESS) return false;
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fi.renderPass = S.pass; fi.attachmentCount = 1; fi.pAttachments = &t.view; fi.width = f.extent.width; fi.height = f.extent.height; fi.layers = 1;
        if (VK(vkCreateFramebuffer)(f.device, &fi, nullptr, &t.fb) != VK_SUCCESS) return false;
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ai.commandPool = S.pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
        if (VK(vkAllocateCommandBuffers)(f.device, &ai, &t.cb) != VK_SUCCESS) return false;
        // the loader's own dispatch pointer is already in the buffer: it came from the loader's allocate function
        VkFenceCreateInfo ci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; ci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (VK(vkCreateFence)(f.device, &ci, nullptr, &t.fence) != VK_SUCCESS) return false;
    }
    S.swapchain = f.swapchain;
    return true;
}
}  // namespace

void draw_vulkan(const VulkanFrame& f) {
    if (!open() || !f.device || !f.queue || !f.images || f.index >= f.images->size() || (S.failed && S.device == f.device)) return;
    detail::init_context();
    if ((S.device != f.device || S.swapchain != f.swapchain || S.targets.size() != f.images->size()) && !setup(f)) {
        std::fprintf(stderr, "[debug menu] Vulkan could not be set up for it\n"); S.failed = true; return; }
    Target& t = S.targets[f.index];
    VK(vkWaitForFences)(f.device, 1, &t.fence, VK_TRUE, ~0ull);
    if (detail::prepare(int(f.extent.width), int(f.extent.height))) ImGui_ImplVulkan_CreateFontsTexture();   // waits for the queue and drops the old one itself
    ImGui_ImplVulkan_NewFrame(); detail::begin_frame(int(f.extent.width), int(f.extent.height));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (VK(vkBeginCommandBuffer)(t.cb, &bi) != VK_SUCCESS) return;
    VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; rb.renderPass = S.pass; rb.framebuffer = t.fb; rb.renderArea = {{0, 0}, f.extent};
    VK(vkCmdBeginRenderPass)(t.cb, &rb, VK_SUBPASS_CONTENTS_INLINE);
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), t.cb);
    VK(vkCmdEndRenderPass)(t.cb);
    if (VK(vkEndCommandBuffer)(t.cb) != VK_SUCCESS) return;
    const std::vector<VkPipelineStageFlags> stages(f.wait_count, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &t.cb;
    si.waitSemaphoreCount = si.signalSemaphoreCount = f.wait_count; si.pWaitSemaphores = si.pSignalSemaphores = f.waits; si.pWaitDstStageMask = stages.data();
    VK(vkResetFences)(f.device, 1, &t.fence);
    VK(vkQueueSubmit)(f.queue, 1, &si, t.fence);
}
}  // namespace gru::overlay
