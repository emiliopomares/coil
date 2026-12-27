#include "vk_api.hpp"

namespace coil::render_vulkan::detail {

namespace {

template <typename Fn>
[[nodiscard]] bool loadInst(const VkProcs& p, VkInstance inst, Fn& out, const char* name) {
    out = reinterpret_cast<Fn>(p.vkGetInstanceProcAddr(inst, name));
    return out != nullptr;
}

template <typename Fn>
[[nodiscard]] bool loadDev(const VkProcs& p, VkDevice dev, Fn& out, const char* name) {
    out = reinterpret_cast<Fn>(p.vkGetDeviceProcAddr(dev, name));
    return out != nullptr;
}

} // namespace

bool loadGlobalProcs(VkProcs& p, PFN_vkGetInstanceProcAddr gipa) {
    if (gipa == nullptr) {
        return false;
    }
    p.vkGetInstanceProcAddr = gipa;
    p.vkCreateInstance =
        reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    return p.vkCreateInstance != nullptr;
}

bool loadInstanceProcs(VkProcs& p, VkInstance inst) {
    if (inst == VK_NULL_HANDLE || p.vkGetInstanceProcAddr == nullptr) {
        return false;
    }
    bool ok = true;
    ok &= loadInst(p, inst, p.vkDestroyInstance, "vkDestroyInstance");
    ok &= loadInst(p, inst, p.vkEnumeratePhysicalDevices, "vkEnumeratePhysicalDevices");
    ok &= loadInst(p, inst, p.vkGetPhysicalDeviceProperties, "vkGetPhysicalDeviceProperties");
    ok &= loadInst(p, inst, p.vkGetPhysicalDeviceMemoryProperties,
                   "vkGetPhysicalDeviceMemoryProperties");
    ok &= loadInst(p, inst, p.vkGetPhysicalDeviceQueueFamilyProperties,
                   "vkGetPhysicalDeviceQueueFamilyProperties");
    ok &= loadInst(p, inst, p.vkGetPhysicalDeviceSurfaceSupportKHR,
                   "vkGetPhysicalDeviceSurfaceSupportKHR");
    ok &= loadInst(p, inst, p.vkGetPhysicalDeviceSurfaceCapabilitiesKHR,
                   "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    ok &= loadInst(p, inst, p.vkGetPhysicalDeviceSurfaceFormatsKHR,
                   "vkGetPhysicalDeviceSurfaceFormatsKHR");
    ok &= loadInst(p, inst, p.vkGetPhysicalDeviceSurfacePresentModesKHR,
                   "vkGetPhysicalDeviceSurfacePresentModesKHR");
    ok &= loadInst(p, inst, p.vkCreateDevice, "vkCreateDevice");
    ok &= loadInst(p, inst, p.vkGetDeviceProcAddr, "vkGetDeviceProcAddr");
    return ok;
}

bool loadDeviceProcs(VkProcs& p, VkDevice dev) {
    if (dev == VK_NULL_HANDLE || p.vkGetDeviceProcAddr == nullptr) {
        return false;
    }
    bool ok = true;
    ok &= loadDev(p, dev, p.vkDestroyDevice, "vkDestroyDevice");
    ok &= loadDev(p, dev, p.vkGetDeviceQueue, "vkGetDeviceQueue");
    ok &= loadDev(p, dev, p.vkDeviceWaitIdle, "vkDeviceWaitIdle");
    ok &= loadDev(p, dev, p.vkQueueSubmit, "vkQueueSubmit");
    ok &= loadDev(p, dev, p.vkQueueWaitIdle, "vkQueueWaitIdle");
    ok &= loadDev(p, dev, p.vkQueuePresentKHR, "vkQueuePresentKHR");

    ok &= loadDev(p, dev, p.vkCreateSwapchainKHR, "vkCreateSwapchainKHR");
    ok &= loadDev(p, dev, p.vkDestroySwapchainKHR, "vkDestroySwapchainKHR");
    ok &= loadDev(p, dev, p.vkGetSwapchainImagesKHR, "vkGetSwapchainImagesKHR");
    ok &= loadDev(p, dev, p.vkAcquireNextImageKHR, "vkAcquireNextImageKHR");

    ok &= loadDev(p, dev, p.vkCreateCommandPool, "vkCreateCommandPool");
    ok &= loadDev(p, dev, p.vkDestroyCommandPool, "vkDestroyCommandPool");
    ok &= loadDev(p, dev, p.vkAllocateCommandBuffers, "vkAllocateCommandBuffers");
    ok &= loadDev(p, dev, p.vkFreeCommandBuffers, "vkFreeCommandBuffers");
    ok &= loadDev(p, dev, p.vkResetCommandBuffer, "vkResetCommandBuffer");
    ok &= loadDev(p, dev, p.vkBeginCommandBuffer, "vkBeginCommandBuffer");
    ok &= loadDev(p, dev, p.vkEndCommandBuffer, "vkEndCommandBuffer");

    ok &= loadDev(p, dev, p.vkCreateFence, "vkCreateFence");
    ok &= loadDev(p, dev, p.vkDestroyFence, "vkDestroyFence");
    ok &= loadDev(p, dev, p.vkWaitForFences, "vkWaitForFences");
    ok &= loadDev(p, dev, p.vkResetFences, "vkResetFences");
    ok &= loadDev(p, dev, p.vkCreateSemaphore, "vkCreateSemaphore");
    ok &= loadDev(p, dev, p.vkDestroySemaphore, "vkDestroySemaphore");

    ok &= loadDev(p, dev, p.vkCreateBuffer, "vkCreateBuffer");
    ok &= loadDev(p, dev, p.vkDestroyBuffer, "vkDestroyBuffer");
    ok &= loadDev(p, dev, p.vkGetBufferMemoryRequirements, "vkGetBufferMemoryRequirements");
    ok &= loadDev(p, dev, p.vkAllocateMemory, "vkAllocateMemory");
    ok &= loadDev(p, dev, p.vkFreeMemory, "vkFreeMemory");
    ok &= loadDev(p, dev, p.vkBindBufferMemory, "vkBindBufferMemory");
    ok &= loadDev(p, dev, p.vkMapMemory, "vkMapMemory");
    ok &= loadDev(p, dev, p.vkUnmapMemory, "vkUnmapMemory");

    ok &= loadDev(p, dev, p.vkCreateImage, "vkCreateImage");
    ok &= loadDev(p, dev, p.vkDestroyImage, "vkDestroyImage");
    ok &= loadDev(p, dev, p.vkGetImageMemoryRequirements, "vkGetImageMemoryRequirements");
    ok &= loadDev(p, dev, p.vkBindImageMemory, "vkBindImageMemory");
    ok &= loadDev(p, dev, p.vkCreateImageView, "vkCreateImageView");
    ok &= loadDev(p, dev, p.vkDestroyImageView, "vkDestroyImageView");
    ok &= loadDev(p, dev, p.vkCreateSampler, "vkCreateSampler");
    ok &= loadDev(p, dev, p.vkDestroySampler, "vkDestroySampler");

    ok &= loadDev(p, dev, p.vkCreateRenderPass, "vkCreateRenderPass");
    ok &= loadDev(p, dev, p.vkDestroyRenderPass, "vkDestroyRenderPass");
    ok &= loadDev(p, dev, p.vkCreateFramebuffer, "vkCreateFramebuffer");
    ok &= loadDev(p, dev, p.vkDestroyFramebuffer, "vkDestroyFramebuffer");

    ok &= loadDev(p, dev, p.vkCreateShaderModule, "vkCreateShaderModule");
    ok &= loadDev(p, dev, p.vkDestroyShaderModule, "vkDestroyShaderModule");
    ok &= loadDev(p, dev, p.vkCreateDescriptorSetLayout, "vkCreateDescriptorSetLayout");
    ok &= loadDev(p, dev, p.vkDestroyDescriptorSetLayout, "vkDestroyDescriptorSetLayout");
    ok &= loadDev(p, dev, p.vkCreateDescriptorPool, "vkCreateDescriptorPool");
    ok &= loadDev(p, dev, p.vkDestroyDescriptorPool, "vkDestroyDescriptorPool");
    ok &= loadDev(p, dev, p.vkResetDescriptorPool, "vkResetDescriptorPool");
    ok &= loadDev(p, dev, p.vkAllocateDescriptorSets, "vkAllocateDescriptorSets");
    ok &= loadDev(p, dev, p.vkUpdateDescriptorSets, "vkUpdateDescriptorSets");
    ok &= loadDev(p, dev, p.vkCreatePipelineLayout, "vkCreatePipelineLayout");
    ok &= loadDev(p, dev, p.vkDestroyPipelineLayout, "vkDestroyPipelineLayout");
    ok &= loadDev(p, dev, p.vkCreateGraphicsPipelines, "vkCreateGraphicsPipelines");
    ok &= loadDev(p, dev, p.vkDestroyPipeline, "vkDestroyPipeline");

    ok &= loadDev(p, dev, p.vkCmdBeginRenderPass, "vkCmdBeginRenderPass");
    ok &= loadDev(p, dev, p.vkCmdEndRenderPass, "vkCmdEndRenderPass");
    ok &= loadDev(p, dev, p.vkCmdBindPipeline, "vkCmdBindPipeline");
    ok &= loadDev(p, dev, p.vkCmdBindDescriptorSets, "vkCmdBindDescriptorSets");
    ok &= loadDev(p, dev, p.vkCmdBindVertexBuffers, "vkCmdBindVertexBuffers");
    ok &= loadDev(p, dev, p.vkCmdPushConstants, "vkCmdPushConstants");
    ok &= loadDev(p, dev, p.vkCmdSetViewport, "vkCmdSetViewport");
    ok &= loadDev(p, dev, p.vkCmdSetScissor, "vkCmdSetScissor");
    ok &= loadDev(p, dev, p.vkCmdDraw, "vkCmdDraw");
    ok &= loadDev(p, dev, p.vkCmdPipelineBarrier, "vkCmdPipelineBarrier");
    ok &= loadDev(p, dev, p.vkCmdCopyBufferToImage, "vkCmdCopyBufferToImage");
    ok &= loadDev(p, dev, p.vkCmdCopyImageToBuffer, "vkCmdCopyImageToBuffer");
    ok &= loadDev(p, dev, p.vkCmdCopyImage, "vkCmdCopyImage");
    ok &= loadDev(p, dev, p.vkCmdClearColorImage, "vkCmdClearColorImage");
    return ok;
}

} // namespace coil::render_vulkan::detail
