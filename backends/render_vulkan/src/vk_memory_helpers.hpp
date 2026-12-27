#pragma once

#include "vk_api.hpp"

#include <coil/foundation/error.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <utility>

namespace coil::render_vulkan::detail {

struct VkBufferAlloc {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;
};

struct VkImageAlloc {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};

template <typename Handle>
[[nodiscard]] inline std::uint64_t handleToU64(Handle handle) noexcept {
    if constexpr (std::is_pointer_v<Handle>) {
        return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(handle));
    } else {
        return static_cast<std::uint64_t>(handle);
    }
}

template <typename Handle>
[[nodiscard]] inline Handle u64ToHandle(std::uint64_t value) noexcept {
    if constexpr (std::is_pointer_v<Handle>) {
        return reinterpret_cast<Handle>(static_cast<std::uintptr_t>(value));
    } else {
        return static_cast<Handle>(value);
    }
}

[[nodiscard]] inline Expected<std::uint32_t> findMemoryType(const VkProcs& vk,
                                                            VkPhysicalDevice physDev,
                                                            std::uint32_t typeFilter,
                                                            VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties memProps{};
    vk.vkGetPhysicalDeviceMemoryProperties(physDev, &memProps);
    for (std::uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1U << i)) != 0U &&
            (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    return makeUnexpected(ErrorCode::Internal, "no suitable Vulkan memory type found");
}

inline void destroyBuffer(const VkProcs& vk, VkDevice dev, VkBufferAlloc& buf) noexcept {
    if (dev == VK_NULL_HANDLE) {
        return;
    }
    if (buf.mapped != nullptr && buf.memory != VK_NULL_HANDLE) {
        vk.vkUnmapMemory(dev, buf.memory);
        buf.mapped = nullptr;
    }
    if (buf.buffer != VK_NULL_HANDLE) {
        vk.vkDestroyBuffer(dev, buf.buffer, nullptr);
        buf.buffer = VK_NULL_HANDLE;
    }
    if (buf.memory != VK_NULL_HANDLE) {
        vk.vkFreeMemory(dev, buf.memory, nullptr);
        buf.memory = VK_NULL_HANDLE;
    }
    buf.size = 0;
}

[[nodiscard]] inline Expected<void>
createBuffer(const VkProcs& vk, VkPhysicalDevice physDev, VkDevice dev, VkDeviceSize size,
             VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBufferAlloc& out,
             bool map = false) {
    destroyBuffer(vk, dev, out);
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vk.vkCreateBuffer(dev, &info, nullptr, &out.buffer) != VK_SUCCESS) {
        return makeUnexpected(ErrorCode::Internal, "vkCreateBuffer failed");
    }

    VkMemoryRequirements req{};
    vk.vkGetBufferMemoryRequirements(dev, out.buffer, &req);
    const Expected<std::uint32_t> memType = findMemoryType(vk, physDev, req.memoryTypeBits, props);
    if (!memType) {
        destroyBuffer(vk, dev, out);
        return std::unexpected{memType.error()};
    }

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = req.size;
    allocInfo.memoryTypeIndex = *memType;
    if (vk.vkAllocateMemory(dev, &allocInfo, nullptr, &out.memory) != VK_SUCCESS) {
        destroyBuffer(vk, dev, out);
        return makeUnexpected(ErrorCode::Internal, "vkAllocateMemory failed for buffer");
    }
    if (vk.vkBindBufferMemory(dev, out.buffer, out.memory, 0) != VK_SUCCESS) {
        destroyBuffer(vk, dev, out);
        return makeUnexpected(ErrorCode::Internal, "vkBindBufferMemory failed");
    }
    out.size = size;
    if (map && vk.vkMapMemory(dev, out.memory, 0, size, 0, &out.mapped) != VK_SUCCESS) {
        destroyBuffer(vk, dev, out);
        return makeUnexpected(ErrorCode::Internal, "vkMapMemory failed");
    }
    return {};
}

[[nodiscard]] inline Expected<void> uploadBufferData(const VkProcs& vk, VkDevice dev,
                                                     VkBufferAlloc& buf, const void* data,
                                                     std::size_t bytes) {
    if (bytes == 0 || data == nullptr) {
        return {};
    }
    if (buf.mapped != nullptr) {
        std::memcpy(buf.mapped, data, bytes);
        return {};
    }
    void* ptr = nullptr;
    if (vk.vkMapMemory(dev, buf.memory, 0, bytes, 0, &ptr) != VK_SUCCESS) {
        return makeUnexpected(ErrorCode::Internal, "vkMapMemory failed during upload");
    }
    std::memcpy(ptr, data, bytes);
    vk.vkUnmapMemory(dev, buf.memory);
    return {};
}

inline void destroyImage(const VkProcs& vk, VkDevice dev, VkImageAlloc& img) noexcept {
    if (dev == VK_NULL_HANDLE) {
        return;
    }
    if (img.view != VK_NULL_HANDLE) {
        vk.vkDestroyImageView(dev, img.view, nullptr);
        img.view = VK_NULL_HANDLE;
    }
    if (img.image != VK_NULL_HANDLE) {
        vk.vkDestroyImage(dev, img.image, nullptr);
        img.image = VK_NULL_HANDLE;
    }
    if (img.memory != VK_NULL_HANDLE) {
        vk.vkFreeMemory(dev, img.memory, nullptr);
        img.memory = VK_NULL_HANDLE;
    }
    img.format = VK_FORMAT_UNDEFINED;
    img.width = 0;
    img.height = 0;
    img.layout = VK_IMAGE_LAYOUT_UNDEFINED;
}

[[nodiscard]] inline Expected<void>
createImage2D(const VkProcs& vk, VkPhysicalDevice physDev, VkDevice dev, std::uint32_t width,
              std::uint32_t height, VkFormat format, VkImageUsageFlags usage,
              VkMemoryPropertyFlags props, VkImageAspectFlags aspect, VkImageAlloc& out) {
    destroyImage(vk, dev, out);
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.extent = {width, height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.format = format;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    info.usage = usage;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vk.vkCreateImage(dev, &info, nullptr, &out.image) != VK_SUCCESS) {
        return makeUnexpected(ErrorCode::Internal, "vkCreateImage failed");
    }

    VkMemoryRequirements req{};
    vk.vkGetImageMemoryRequirements(dev, out.image, &req);
    const Expected<std::uint32_t> memType = findMemoryType(vk, physDev, req.memoryTypeBits, props);
    if (!memType) {
        destroyImage(vk, dev, out);
        return std::unexpected{memType.error()};
    }

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = req.size;
    allocInfo.memoryTypeIndex = *memType;
    if (vk.vkAllocateMemory(dev, &allocInfo, nullptr, &out.memory) != VK_SUCCESS) {
        destroyImage(vk, dev, out);
        return makeUnexpected(ErrorCode::Internal, "vkAllocateMemory failed for image");
    }
    if (vk.vkBindImageMemory(dev, out.image, out.memory, 0) != VK_SUCCESS) {
        destroyImage(vk, dev, out);
        return makeUnexpected(ErrorCode::Internal, "vkBindImageMemory failed");
    }

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = out.image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = aspect;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;
    if (vk.vkCreateImageView(dev, &viewInfo, nullptr, &out.view) != VK_SUCCESS) {
        destroyImage(vk, dev, out);
        return makeUnexpected(ErrorCode::Internal, "vkCreateImageView failed");
    }

    out.format = format;
    out.width = width;
    out.height = height;
    out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return {};
}

[[nodiscard]] inline Expected<VkCommandBuffer>
beginOneShotCommands(const VkProcs& vk, VkDevice dev, VkCommandPool pool) {
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandPool = pool;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vk.vkAllocateCommandBuffers(dev, &allocInfo, &cmd) != VK_SUCCESS) {
        return makeUnexpected(ErrorCode::Internal, "vkAllocateCommandBuffers failed");
    }

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vk.vkBeginCommandBuffer(cmd, &beginInfo) != VK_SUCCESS) {
        vk.vkFreeCommandBuffers(dev, pool, 1, &cmd);
        return makeUnexpected(ErrorCode::Internal, "vkBeginCommandBuffer failed");
    }
    return cmd;
}

[[nodiscard]] inline Expected<void> endOneShotCommands(const VkProcs& vk, VkDevice dev,
                                                       VkCommandPool pool, VkQueue queue,
                                                       VkCommandBuffer cmd) {
    if (vk.vkEndCommandBuffer(cmd) != VK_SUCCESS) {
        vk.vkFreeCommandBuffers(dev, pool, 1, &cmd);
        return makeUnexpected(ErrorCode::Internal, "vkEndCommandBuffer failed");
    }

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;

    if (vk.vkQueueSubmit(queue, 1, &submitInfo, VK_NULL_HANDLE) != VK_SUCCESS) {
        vk.vkFreeCommandBuffers(dev, pool, 1, &cmd);
        return makeUnexpected(ErrorCode::Internal, "vkQueueSubmit failed");
    }
    vk.vkQueueWaitIdle(queue);
    vk.vkFreeCommandBuffers(dev, pool, 1, &cmd);
    return {};
}

[[nodiscard]] inline std::pair<VkPipelineStageFlags, VkAccessFlags>
layoutStageAccess(VkImageLayout layout, bool isSource) noexcept {
    switch (layout) {
    case VK_IMAGE_LAYOUT_UNDEFINED:
        return {VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0};
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        return {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        return {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT};
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        return {VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT};
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
        return isSource ? std::pair<VkPipelineStageFlags, VkAccessFlags>{
                              VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0}
                        : std::pair<VkPipelineStageFlags, VkAccessFlags>{
                              VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0};
    default:
        return {VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    }
}

inline void cmdTransitionImageLayout(const VkProcs& vk, VkCommandBuffer cmd, VkImage image,
                                     VkImageLayout oldLayout, VkImageLayout newLayout) noexcept {
    if (oldLayout == newLayout) {
        return;
    }
    const auto [srcStage, srcAccess] = layoutStageAccess(oldLayout, true);
    const auto [dstStage, dstAccess] = layoutStageAccess(newLayout, false);

    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;

    vk.vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

inline void cmdCopyBufferToImage(const VkProcs& vk, VkCommandBuffer cmd, VkBuffer buffer,
                                 VkImage image, std::int32_t x, std::int32_t y, std::uint32_t w,
                                 std::uint32_t h) noexcept {
    VkBufferImageCopy region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;
    region.imageOffset = {x, y, 0};
    region.imageExtent = {w, h, 1};
    vk.vkCmdCopyBufferToImage(cmd, buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

[[nodiscard]] inline Expected<void>
uploadImageRegion(const VkProcs& vk, VkPhysicalDevice physDev, VkDevice dev, VkCommandPool pool,
                  VkQueue queue, VkImageAlloc& img, std::int32_t x, std::int32_t y,
                  std::uint32_t w, std::uint32_t h, const void* data, std::size_t bytes,
                  VkImageLayout finalLayout) {
    if (w == 0 || h == 0 || bytes == 0 || data == nullptr) {
        return {};
    }
    VkBufferAlloc staging{};
    if (Expected<void> res = createBuffer(
            vk, physDev, dev, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging,
            false);
        !res) {
        return res;
    }
    if (Expected<void> res = uploadBufferData(vk, dev, staging, data, bytes); !res) {
        destroyBuffer(vk, dev, staging);
        return res;
    }

    Expected<VkCommandBuffer> cmd = beginOneShotCommands(vk, dev, pool);
    if (!cmd) {
        destroyBuffer(vk, dev, staging);
        return std::unexpected{cmd.error()};
    }
    cmdTransitionImageLayout(vk, *cmd, img.image, img.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    cmdCopyBufferToImage(vk, *cmd, staging.buffer, img.image, x, y, w, h);
    cmdTransitionImageLayout(vk, *cmd, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, finalLayout);
    img.layout = finalLayout;

    Expected<void> done = endOneShotCommands(vk, dev, pool, queue, *cmd);
    destroyBuffer(vk, dev, staging);
    return done;
}

} // namespace coil::render_vulkan::detail
