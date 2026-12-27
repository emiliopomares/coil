#include "glyph_atlas.hpp"
#include "shaders_spv.hpp"
#include "shape_batch.hpp"
#include "vk_api.hpp"
#include "vk_memory_helpers.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render_vulkan/vulkan_render_backend.hpp>
#include <coil/tasks/async_result.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace coil::render_vulkan {

namespace {

using render::RenderTargetDesc;
using render::RenderTargetId;

constexpr std::uint32_t kAtlasSize = 2048;
constexpr VkFormat kOffscreenFormat = VK_FORMAT_B8G8R8A8_UNORM;
constexpr VkFormat kSurfaceFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr std::uint32_t kDescriptorPoolMaxSets = 128;

struct FramePushConstants {
    float targetWidth = 0.0F;
    float targetHeight = 0.0F;
    float scale = 1.0F;
    float pad = 0.0F;
};

static_assert(sizeof(FramePushConstants) == 16, "FramePushConstants must match SPIR-V layout");

std::unexpected<Error> unknownTarget(RenderTargetId id) {
    return makeUnexpected(ErrorCode::NotFound,
                          std::format("no render target with id {}", id.value));
}

std::unexpected<Error> unknownSurface(render::SurfaceId id) {
    return makeUnexpected(ErrorCode::NotFound, std::format("surface {}", id.value));
}

std::unexpected<Error> invalidDesc() {
    return makeUnexpected(ErrorCode::InvalidArgument,
                          "render target size must be finite and >= 0, and scale finite and > 0");
}

bool isValid(const RenderTargetDesc& desc) {
    return std::isfinite(desc.size.width) && std::isfinite(desc.size.height) &&
           desc.size.width >= 0.0F && desc.size.height >= 0.0F && std::isfinite(desc.scale) &&
           desc.scale > 0.0F;
}

struct PixelSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    [[nodiscard]] bool isEmpty() const noexcept { return width == 0 || height == 0; }
};

PixelSize pixelSizeOf(const RenderTargetDesc& desc) {
    return PixelSize{.width = static_cast<std::uint32_t>(std::ceil(desc.size.width * desc.scale)),
                     .height =
                         static_cast<std::uint32_t>(std::ceil(desc.size.height * desc.scale))};
}

bool isBgraFormat(VkFormat fmt) noexcept {
    return fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB;
}

Pixel premulToStraight(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    if (a == 0U) {
        return Pixel{};
    }
    if (a == 255U) {
        return Pixel{.r = r, .g = g, .b = b, .a = 255U};
    }
    const float alpha = static_cast<float>(a) / 255.0F;
    const auto unpremul = [alpha](std::uint8_t channel) {
        const float value = (static_cast<float>(channel) / 255.0F) / alpha;
        return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
    };
    return Pixel{.r = unpremul(r), .g = unpremul(g), .b = unpremul(b), .a = a};
}

struct SurfaceEntry {
    detail::VkImageAlloc alloc;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct FrameResources {
    detail::VkBufferAlloc instanceBuf;
    detail::VkBufferAlloc meshBuf;
    detail::VkImageAlloc paintImage;
};

struct Target {
    RenderTargetDesc desc;
    PixelSize size;
    bool owned = true;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    FrameResources frameRes;

    // Offscreen target (owned == true): double-buffered B8G8R8A8 images.
    std::array<detail::VkImageAlloc, 2> offscreenImages;
    std::array<VkFramebuffer, 2> offscreenFramebuffers{VK_NULL_HANDLE, VK_NULL_HANDLE};
    std::size_t back = 0;
    bool hasPresented = false;

    // Swapchain target (owned == false): caller-owned VkSurfaceKHR.
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapchainFormat = kOffscreenFormat;
    VkRenderPass swapchainRenderPass = VK_NULL_HANDLE;
    VkPipeline swapchainShapePipeline = VK_NULL_HANDLE;
    VkPipeline swapchainMeshPipeline = VK_NULL_HANDLE;
    std::vector<VkImage> swapchainImages;
    std::vector<VkImageView> swapchainViews;
    std::vector<VkFramebuffer> swapchainFramebuffers;
    VkSemaphore imageAvailableSem = VK_NULL_HANDLE;
    VkSemaphore renderFinishedSem = VK_NULL_HANDLE;
    std::uint32_t acquiredImageIndex = 0;
    bool hasPendingFrame = false;
    bool needsRecreate = false;
};

} // namespace

struct VulkanRenderBackend::Impl {
    explicit Impl(const render::FontRasterizer* glyphRasterizer)
        : glyphs{glyphRasterizer} {}

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    ~Impl() { shutdown(); }

    void shutdown() noexcept {
        if (device != VK_NULL_HANDLE && vk.vkDeviceWaitIdle != nullptr) {
            vk.vkDeviceWaitIdle(device);
        }
        for (auto& [id, target] : targets) {
            destroyTargetResources(target);
        }
        targets.clear();
        for (auto& [id, entry] : gpuSurfaces) {
            detail::destroyImage(vk, device, entry.alloc);
        }
        gpuSurfaces.clear();

        if (device != VK_NULL_HANDLE) {
            detail::destroyImage(vk, device, atlasImage);
            detail::destroyImage(vk, device, dummyPaintImage);
            detail::destroyImage(vk, device, dummySurfaceImage);
            detail::destroyBuffer(vk, device, quadCornerBuf);
            if (shapePipeline != VK_NULL_HANDLE) {
                vk.vkDestroyPipeline(device, shapePipeline, nullptr);
            }
            if (meshPipeline != VK_NULL_HANDLE) {
                vk.vkDestroyPipeline(device, meshPipeline, nullptr);
            }
            if (offscreenRenderPass != VK_NULL_HANDLE) {
                vk.vkDestroyRenderPass(device, offscreenRenderPass, nullptr);
            }
            if (pipelineLayout != VK_NULL_HANDLE) {
                vk.vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
            }
            if (descriptorSetLayout != VK_NULL_HANDLE) {
                vk.vkDestroyDescriptorSetLayout(device, descriptorSetLayout, nullptr);
            }
            if (sampler != VK_NULL_HANDLE) {
                vk.vkDestroySampler(device, sampler, nullptr);
            }
            if (commandPool != VK_NULL_HANDLE) {
                vk.vkDestroyCommandPool(device, commandPool, nullptr);
            }
            vk.vkDestroyDevice(device, nullptr);
        }
        if (instance != VK_NULL_HANDLE && vk.vkDestroyInstance != nullptr) {
            vk.vkDestroyInstance(instance, nullptr);
        }
    }

    Expected<void> initialize(const VulkanCreateInfo& info) {
        if (info.vkGetInstanceProcAddr == nullptr) {
            return makeUnexpected(ErrorCode::InvalidArgument,
                                  "vkGetInstanceProcAddr must not be null");
        }
        auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(info.vkGetInstanceProcAddr);
        if (!detail::loadGlobalProcs(vk, gipa)) {
            return makeUnexpected(ErrorCode::Internal, "failed to load global Vulkan entry points");
        }
        if (Expected<void> res = createInstance(info); !res) {
            return res;
        }
        if (Expected<void> res = pickPhysicalDevice(info.surfaceForPresentCheck); !res) {
            return res;
        }
        if (Expected<void> res = createDevice(); !res) {
            return res;
        }
        if (Expected<void> res = createCoreResources(); !res) {
            return res;
        }
        return createDummyAndAtlasResources();
    }

    Expected<void> createInstance(const VulkanCreateInfo& info) {
        std::vector<const char*> exts;
        exts.reserve(info.requiredInstanceExtensions.size());
        for (const std::string& ext : info.requiredInstanceExtensions) {
            exts.push_back(ext.c_str());
        }

        VkApplicationInfo appInfo{};
        appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        appInfo.pApplicationName = "Coil";
        appInfo.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
        appInfo.pEngineName = "Coil";
        appInfo.engineVersion = VK_MAKE_VERSION(0, 1, 0);
        appInfo.apiVersion = VK_API_VERSION_1_1;

        VkInstanceCreateInfo instInfo{};
        instInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        instInfo.pApplicationInfo = &appInfo;
        instInfo.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
        instInfo.ppEnabledExtensionNames = exts.empty() ? nullptr : exts.data();

        if (vk.vkCreateInstance(&instInfo, nullptr, &instance) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateInstance failed");
        }
        if (!detail::loadInstanceProcs(vk, instance)) {
            return makeUnexpected(ErrorCode::Internal,
                                  "failed to load Vulkan instance entry points");
        }
        return {};
    }

    Expected<void> pickPhysicalDevice(std::uint64_t surfaceForCheck) {
        std::uint32_t count = 0;
        vk.vkEnumeratePhysicalDevices(instance, &count, nullptr);
        if (count == 0) {
            return makeUnexpected(ErrorCode::Unavailable, "no Vulkan physical devices found");
        }
        std::vector<VkPhysicalDevice> devices(count);
        vk.vkEnumeratePhysicalDevices(instance, &count, devices.data());

        const auto checkSurface = detail::u64ToHandle<VkSurfaceKHR>(surfaceForCheck);
        int bestScore = -1;
        for (VkPhysicalDevice dev : devices) {
            std::uint32_t qCount = 0;
            vk.vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, nullptr);
            std::vector<VkQueueFamilyProperties> qProps(qCount);
            vk.vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, qProps.data());

            for (std::uint32_t i = 0; i < qCount; ++i) {
                if ((qProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0U) {
                    continue;
                }
                if (checkSurface != VK_NULL_HANDLE) {
                    VkBool32 supported = VK_FALSE;
                    vk.vkGetPhysicalDeviceSurfaceSupportKHR(dev, i, checkSurface, &supported);
                    if (supported == VK_FALSE) {
                        continue;
                    }
                }
                VkPhysicalDeviceProperties props{};
                vk.vkGetPhysicalDeviceProperties(dev, &props);
                const int score = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) ? 2
                                  : (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)
                                      ? 1
                                      : 0;
                if (score > bestScore) {
                    bestScore = score;
                    physicalDevice = dev;
                    graphicsQueueFamily = i;
                }
                break;
            }
        }
        if (physicalDevice == VK_NULL_HANDLE) {
            return makeUnexpected(ErrorCode::Unavailable,
                                  "no suitable Vulkan graphics queue family found");
        }
        return {};
    }

    Expected<void> createDevice() {
        const float priority = 1.0F;
        VkDeviceQueueCreateInfo queueInfo{};
        queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueInfo.queueFamilyIndex = graphicsQueueFamily;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;

        const char* swapchainExt = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        VkDeviceCreateInfo devInfo{};
        devInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        devInfo.queueCreateInfoCount = 1;
        devInfo.pQueueCreateInfos = &queueInfo;
        devInfo.enabledExtensionCount = 1;
        devInfo.ppEnabledExtensionNames = &swapchainExt;

        if (vk.vkCreateDevice(physicalDevice, &devInfo, nullptr, &device) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateDevice failed");
        }
        if (!detail::loadDeviceProcs(vk, device)) {
            return makeUnexpected(ErrorCode::Internal, "failed to load Vulkan device entry points");
        }
        vk.vkGetDeviceQueue(device, graphicsQueueFamily, 0, &graphicsQueue);
        return {};
    }

    Expected<void> createCoreResources() {
        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = graphicsQueueFamily;
        if (vk.vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateCommandPool failed");
        }

        VkSamplerCreateInfo sampInfo{};
        sampInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampInfo.magFilter = VK_FILTER_NEAREST;
        sampInfo.minFilter = VK_FILTER_NEAREST;
        sampInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sampInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (vk.vkCreateSampler(device, &sampInfo, nullptr, &sampler) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateSampler failed");
        }

        std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
        for (std::uint32_t i = 0; i < 3; ++i) {
            bindings[i].binding = i;
            bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            bindings[i].descriptorCount = 1;
            bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dslInfo{};
        dslInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
        dslInfo.pBindings = bindings.data();
        if (vk.vkCreateDescriptorSetLayout(device, &dslInfo, nullptr, &descriptorSetLayout) !=
            VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateDescriptorSetLayout failed");
        }

        VkPushConstantRange pushRange{};
        pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        pushRange.offset = 0;
        pushRange.size = sizeof(FramePushConstants);

        VkPipelineLayoutCreateInfo plInfo{};
        plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plInfo.setLayoutCount = 1;
        plInfo.pSetLayouts = &descriptorSetLayout;
        plInfo.pushConstantRangeCount = 1;
        plInfo.pPushConstantRanges = &pushRange;
        if (vk.vkCreatePipelineLayout(device, &plInfo, nullptr, &pipelineLayout) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreatePipelineLayout failed");
        }

        if (Expected<VkRenderPass> rp =
                createRenderPass(kOffscreenFormat, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            !rp) {
            return std::unexpected{rp.error()};
        } else {
            offscreenRenderPass = *rp;
        }
        return createPipelines(offscreenRenderPass, shapePipeline, meshPipeline);
    }

    Expected<void> createDummyAndAtlasResources() {
        constexpr std::array<float, 8> kQuadCorners{0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.0F};
        if (Expected<void> res = detail::createBuffer(
                vk, physicalDevice, device, sizeof(kQuadCorners), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                quadCornerBuf, false);
            !res) {
            return res;
        }
        if (Expected<void> res =
                detail::uploadBufferData(vk, device, quadCornerBuf, kQuadCorners.data(),
                                         sizeof(kQuadCorners));
            !res) {
            return res;
        }

        if (Expected<void> res = allocateAtlasImage(); !res) {
            return res;
        }

        constexpr std::array<float, 4> kZeroFloat{0.0F, 0.0F, 0.0F, 0.0F};
        if (Expected<void> res = detail::createImage2D(
                vk, physicalDevice, device, 1, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_IMAGE_ASPECT_COLOR_BIT, dummyPaintImage);
            !res) {
            return res;
        }
        if (Expected<void> res = detail::uploadImageRegion(
                vk, physicalDevice, device, commandPool, graphicsQueue, dummyPaintImage, 0, 0, 1, 1,
                kZeroFloat.data(), sizeof(kZeroFloat), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            !res) {
            return res;
        }

        constexpr std::array<std::uint8_t, 4> kZeroByte{0U, 0U, 0U, 0U};
        if (Expected<void> res = detail::createImage2D(
                vk, physicalDevice, device, 1, 1, kSurfaceFormat,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_IMAGE_ASPECT_COLOR_BIT, dummySurfaceImage);
            !res) {
            return res;
        }
        return detail::uploadImageRegion(
            vk, physicalDevice, device, commandPool, graphicsQueue, dummySurfaceImage, 0, 0, 1, 1,
            kZeroByte.data(), sizeof(kZeroByte), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    Expected<void> allocateAtlasImage() {
        if (Expected<void> res = detail::createImage2D(
                vk, physicalDevice, device, atlas.size(), atlas.size(), VK_FORMAT_R8_UNORM,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_IMAGE_ASPECT_COLOR_BIT, atlasImage);
            !res) {
            return res;
        }
        Expected<VkCommandBuffer> cmd = detail::beginOneShotCommands(vk, device, commandPool);
        if (!cmd) {
            return std::unexpected{cmd.error()};
        }
        detail::cmdTransitionImageLayout(vk, *cmd, atlasImage.image, atlasImage.layout,
                                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        atlasImage.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        return detail::endOneShotCommands(vk, device, commandPool, graphicsQueue, *cmd);
    }

    Expected<VkRenderPass> createRenderPass(VkFormat format, VkImageLayout finalLayout) const {
        VkAttachmentDescription colorAtt{};
        colorAtt.format = format;
        colorAtt.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        colorAtt.finalLayout = finalLayout;

        VkAttachmentReference colorRef{};
        colorRef.attachment = 0;
        colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;

        VkSubpassDependency dep{};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo rpInfo{};
        rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpInfo.attachmentCount = 1;
        rpInfo.pAttachments = &colorAtt;
        rpInfo.subpassCount = 1;
        rpInfo.pSubpasses = &subpass;
        rpInfo.dependencyCount = 1;
        rpInfo.pDependencies = &dep;

        VkRenderPass rp = VK_NULL_HANDLE;
        if (vk.vkCreateRenderPass(device, &rpInfo, nullptr, &rp) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateRenderPass failed");
        }
        return rp;
    }

    Expected<VkShaderModule> createShaderModule(std::span<const std::uint32_t> code) const {
        VkShaderModuleCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.codeSize = code.size_bytes();
        info.pCode = code.data();
        VkShaderModule mod = VK_NULL_HANDLE;
        if (vk.vkCreateShaderModule(device, &info, nullptr, &mod) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateShaderModule failed");
        }
        return mod;
    }

    Expected<void> createPipelines(VkRenderPass rp, VkPipeline& outShape,
                                   VkPipeline& outMesh) const {
        const Expected<VkShaderModule> sv = createShaderModule(detail::kCoilShapeVertSpv);
        const Expected<VkShaderModule> sf = createShaderModule(detail::kCoilShapeFragSpv);
        const Expected<VkShaderModule> mv = createShaderModule(detail::kCoilMeshVertSpv);
        const Expected<VkShaderModule> mf = createShaderModule(detail::kCoilMeshFragSpv);
        const auto cleanup = [&]() {
            if (sv) vk.vkDestroyShaderModule(device, *sv, nullptr);
            if (sf) vk.vkDestroyShaderModule(device, *sf, nullptr);
            if (mv) vk.vkDestroyShaderModule(device, *mv, nullptr);
            if (mf) vk.vkDestroyShaderModule(device, *mf, nullptr);
        };
        if (!sv || !sf || !mv || !mf) {
            cleanup();
            return makeUnexpected(ErrorCode::Internal, "failed to create Vulkan shader modules");
        }

        const Expected<VkPipeline> sp = buildShapePipeline(rp, *sv, *sf);
        if (!sp) {
            cleanup();
            return std::unexpected{sp.error()};
        }
        const Expected<VkPipeline> mp = buildMeshPipeline(rp, *mv, *mf);
        cleanup();
        if (!mp) {
            vk.vkDestroyPipeline(device, *sp, nullptr);
            return std::unexpected{mp.error()};
        }
        outShape = *sp;
        outMesh = *mp;
        return {};
    }

    Expected<VkPipeline> buildGraphicsPipeline(
        VkRenderPass rp, VkShaderModule vert, VkShaderModule frag,
        std::span<const VkVertexInputBindingDescription> bindings,
        std::span<const VkVertexInputAttributeDescription> attrs,
        VkPrimitiveTopology topology) const {
        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vert;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = frag;
        stages[1].pName = "main";

        VkPipelineVertexInputStateCreateInfo vertexInput{};
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInput.vertexBindingDescriptionCount = static_cast<std::uint32_t>(bindings.size());
        vertexInput.pVertexBindingDescriptions = bindings.data();
        vertexInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attrs.size());
        vertexInput.pVertexAttributeDescriptions = attrs.data();

        VkPipelineInputAssemblyStateCreateInfo inputAsm{};
        inputAsm.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        inputAsm.topology = topology;

        VkPipelineViewportStateCreateInfo viewportState{};
        viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewportState.viewportCount = 1;
        viewportState.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo raster{};
        raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1.0F;

        VkPipelineMultisampleStateCreateInfo msaa{};
        msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineColorBlendAttachmentState blendAtt{};
        blendAtt.blendEnable = VK_TRUE;
        blendAtt.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAtt.colorBlendOp = VK_BLEND_OP_ADD;
        blendAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAtt.alphaBlendOp = VK_BLEND_OP_ADD;
        blendAtt.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

        VkPipelineColorBlendStateCreateInfo blend{};
        blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blend.attachmentCount = 1;
        blend.pAttachments = &blendAtt;

        constexpr std::array<VkDynamicState, 2> kDynStates{VK_DYNAMIC_STATE_VIEWPORT,
                                                           VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{};
        dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dyn.dynamicStateCount = static_cast<std::uint32_t>(kDynStates.size());
        dyn.pDynamicStates = kDynStates.data();

        VkGraphicsPipelineCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        info.stageCount = static_cast<std::uint32_t>(stages.size());
        info.pStages = stages.data();
        info.pVertexInputState = &vertexInput;
        info.pInputAssemblyState = &inputAsm;
        info.pViewportState = &viewportState;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &msaa;
        info.pColorBlendState = &blend;
        info.pDynamicState = &dyn;
        info.layout = pipelineLayout;
        info.renderPass = rp;
        info.subpass = 0;

        VkPipeline pipeline = VK_NULL_HANDLE;
        if (vk.vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline) !=
            VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateGraphicsPipelines failed");
        }
        return pipeline;
    }

    Expected<VkPipeline> buildShapePipeline(VkRenderPass rp, VkShaderModule vert,
                                            VkShaderModule frag) const {
        const std::array<VkVertexInputBindingDescription, 2> bindings{{
            {.binding = 0, .stride = sizeof(float) * 2, .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
            {.binding = 1,
             .stride = sizeof(detail::ShapeInstance),
             .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
        }};
        const std::array<VkVertexInputAttributeDescription, 9> attrs{{
            {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 0},
            {.location = 1,
             .binding = 1,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::ShapeInstance, quad))},
            {.location = 2,
             .binding = 1,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::ShapeInstance, box))},
            {.location = 3,
             .binding = 1,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::ShapeInstance, radii))},
            {.location = 4,
             .binding = 1,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::ShapeInstance, inner))},
            {.location = 5,
             .binding = 1,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::ShapeInstance, innerRadii))},
            {.location = 6,
             .binding = 1,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::ShapeInstance, color))},
            {.location = 7,
             .binding = 1,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::ShapeInstance, clip))},
            {.location = 8,
             .binding = 1,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::ShapeInstance, params))},
        }};
        return buildGraphicsPipeline(rp, vert, frag, bindings, attrs,
                                     VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    }

    Expected<VkPipeline> buildMeshPipeline(VkRenderPass rp, VkShaderModule vert,
                                           VkShaderModule frag) const {
        const std::array<VkVertexInputBindingDescription, 1> bindings{{
            {.binding = 0,
             .stride = sizeof(detail::MeshCorner),
             .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
        }};
        const std::array<VkVertexInputAttributeDescription, 3> attrs{{
            {.location = 0,
             .binding = 0,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::MeshCorner, point))},
            {.location = 1,
             .binding = 0,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::MeshCorner, color))},
            {.location = 2,
             .binding = 0,
             .format = VK_FORMAT_R32G32B32A32_SFLOAT,
             .offset = static_cast<std::uint32_t>(offsetof(detail::MeshCorner, clip))},
        }};
        return buildGraphicsPipeline(rp, vert, frag, bindings, attrs,
                                     VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    }

    Expected<void> initTargetSyncAndDescriptors(Target& target) const {
        VkCommandBufferAllocateInfo cmdInfo{};
        cmdInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cmdInfo.commandPool = commandPool;
        cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cmdInfo.commandBufferCount = 1;
        if (vk.vkAllocateCommandBuffers(device, &cmdInfo, &target.cmd) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkAllocateCommandBuffers failed");
        }

        VkDescriptorPoolSize poolSize{};
        poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        poolSize.descriptorCount = kDescriptorPoolMaxSets * 3U;

        VkDescriptorPoolCreateInfo dpInfo{};
        dpInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpInfo.maxSets = kDescriptorPoolMaxSets;
        dpInfo.poolSizeCount = 1;
        dpInfo.pPoolSizes = &poolSize;
        if (vk.vkCreateDescriptorPool(device, &dpInfo, nullptr, &target.descriptorPool) !=
            VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateDescriptorPool failed");
        }

        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (vk.vkCreateFence(device, &fenceInfo, nullptr, &target.fence) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateFence failed");
        }

        if (!target.owned) {
            VkSemaphoreCreateInfo semInfo{};
            semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            if (vk.vkCreateSemaphore(device, &semInfo, nullptr, &target.imageAvailableSem) !=
                    VK_SUCCESS ||
                vk.vkCreateSemaphore(device, &semInfo, nullptr, &target.renderFinishedSem) !=
                    VK_SUCCESS) {
                return makeUnexpected(ErrorCode::Internal, "vkCreateSemaphore failed");
            }
        }
        return {};
    }

    void destroyOffscreenTarget(Target& target) const noexcept {
        for (std::size_t i = 0; i < 2; ++i) {
            if (target.offscreenFramebuffers[i] != VK_NULL_HANDLE) {
                vk.vkDestroyFramebuffer(device, target.offscreenFramebuffers[i], nullptr);
                target.offscreenFramebuffers[i] = VK_NULL_HANDLE;
            }
            detail::destroyImage(vk, device, target.offscreenImages[i]);
        }
    }

    void destroySwapchainResources(Target& target) const noexcept {
        for (VkFramebuffer fb : target.swapchainFramebuffers) {
            vk.vkDestroyFramebuffer(device, fb, nullptr);
        }
        target.swapchainFramebuffers.clear();
        for (VkImageView view : target.swapchainViews) {
            vk.vkDestroyImageView(device, view, nullptr);
        }
        target.swapchainViews.clear();
        target.swapchainImages.clear();
        if (target.swapchainShapePipeline != VK_NULL_HANDLE) {
            vk.vkDestroyPipeline(device, target.swapchainShapePipeline, nullptr);
            target.swapchainShapePipeline = VK_NULL_HANDLE;
        }
        if (target.swapchainMeshPipeline != VK_NULL_HANDLE) {
            vk.vkDestroyPipeline(device, target.swapchainMeshPipeline, nullptr);
            target.swapchainMeshPipeline = VK_NULL_HANDLE;
        }
        if (target.swapchainRenderPass != VK_NULL_HANDLE) {
            vk.vkDestroyRenderPass(device, target.swapchainRenderPass, nullptr);
            target.swapchainRenderPass = VK_NULL_HANDLE;
        }
        if (target.swapchain != VK_NULL_HANDLE) {
            vk.vkDestroySwapchainKHR(device, target.swapchain, nullptr);
            target.swapchain = VK_NULL_HANDLE;
        }
    }

    void destroyTargetResources(Target& target) const noexcept {
        if (device == VK_NULL_HANDLE) {
            return;
        }
        if (target.fence != VK_NULL_HANDLE) {
            vk.vkWaitForFences(device, 1, &target.fence, VK_TRUE, UINT64_MAX);
            vk.vkDestroyFence(device, target.fence, nullptr);
            target.fence = VK_NULL_HANDLE;
        }
        if (target.imageAvailableSem != VK_NULL_HANDLE) {
            vk.vkDestroySemaphore(device, target.imageAvailableSem, nullptr);
            target.imageAvailableSem = VK_NULL_HANDLE;
        }
        if (target.renderFinishedSem != VK_NULL_HANDLE) {
            vk.vkDestroySemaphore(device, target.renderFinishedSem, nullptr);
            target.renderFinishedSem = VK_NULL_HANDLE;
        }
        detail::destroyBuffer(vk, device, target.frameRes.instanceBuf);
        detail::destroyBuffer(vk, device, target.frameRes.meshBuf);
        detail::destroyImage(vk, device, target.frameRes.paintImage);
        destroyOffscreenTarget(target);
        destroySwapchainResources(target);
        if (target.descriptorPool != VK_NULL_HANDLE) {
            vk.vkDestroyDescriptorPool(device, target.descriptorPool, nullptr);
            target.descriptorPool = VK_NULL_HANDLE;
        }
        if (target.cmd != VK_NULL_HANDLE) {
            vk.vkFreeCommandBuffers(device, commandPool, 1, &target.cmd);
            target.cmd = VK_NULL_HANDLE;
        }
    }

    Expected<void> allocateOffscreenTarget(Target& target) const {
        destroyOffscreenTarget(target);
        if (target.size.isEmpty()) {
            return {};
        }
        const std::vector<std::uint8_t> zeros(
            static_cast<std::size_t>(target.size.width) * target.size.height * 4U, 0U);
        for (std::size_t i = 0; i < 2; ++i) {
            if (Expected<void> res = detail::createImage2D(
                    vk, physicalDevice, device, target.size.width, target.size.height,
                    kOffscreenFormat,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                    target.offscreenImages[i]);
                !res) {
                destroyOffscreenTarget(target);
                return res;
            }
            if (Expected<void> res = detail::uploadImageRegion(
                    vk, physicalDevice, device, commandPool, graphicsQueue,
                    target.offscreenImages[i], 0, 0, target.size.width, target.size.height,
                    zeros.data(), zeros.size(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                !res) {
                destroyOffscreenTarget(target);
                return res;
            }
            VkFramebufferCreateInfo fbInfo{};
            fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fbInfo.renderPass = offscreenRenderPass;
            fbInfo.attachmentCount = 1;
            fbInfo.pAttachments = &target.offscreenImages[i].view;
            fbInfo.width = target.size.width;
            fbInfo.height = target.size.height;
            fbInfo.layers = 1;
            if (vk.vkCreateFramebuffer(device, &fbInfo, nullptr,
                                       &target.offscreenFramebuffers[i]) != VK_SUCCESS) {
                destroyOffscreenTarget(target);
                return makeUnexpected(ErrorCode::Internal, "vkCreateFramebuffer failed");
            }
        }
        return {};
    }

    VkSurfaceFormatKHR chooseSurfaceFormat(VkSurfaceKHR surface) const {
        std::uint32_t count = 0;
        vk.vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &count, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(count);
        if (count > 0) {
            vk.vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &count, formats.data());
        }
        for (const auto& f : formats) {
            if (f.format == VK_FORMAT_B8G8R8A8_UNORM &&
                f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                return f;
            }
        }
        for (const auto& f : formats) {
            if (f.format == VK_FORMAT_R8G8B8A8_UNORM &&
                f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                return f;
            }
        }
        return formats.empty() ? VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM,
                                                    VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}
                               : formats.front();
    }

    Expected<void> createSwapchainResources(Target& target) const {
        vk.vkDeviceWaitIdle(device);
        VkSwapchainKHR oldSwapchain = target.swapchain;
        target.swapchain = VK_NULL_HANDLE;
        destroySwapchainResources(target);

        VkSurfaceCapabilitiesKHR caps{};
        if (vk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, target.surface, &caps) !=
            VK_SUCCESS) {
            if (oldSwapchain != VK_NULL_HANDLE) {
                vk.vkDestroySwapchainKHR(device, oldSwapchain, nullptr);
            }
            return makeUnexpected(ErrorCode::Internal,
                                  "vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed");
        }
        VkExtent2D extent = caps.currentExtent;
        if (extent.width == UINT32_MAX) {
            extent.width = std::clamp(target.size.width, caps.minImageExtent.width,
                                      caps.maxImageExtent.width);
            extent.height = std::clamp(target.size.height, caps.minImageExtent.height,
                                       caps.maxImageExtent.height);
        }
        if (extent.width == 0 || extent.height == 0) {
            if (oldSwapchain != VK_NULL_HANDLE) {
                vk.vkDestroySwapchainKHR(device, oldSwapchain, nullptr);
            }
            target.needsRecreate = true;
            return {};
        }

        const VkSurfaceFormatKHR surfFmt = chooseSurfaceFormat(target.surface);
        target.swapchainFormat = surfFmt.format;
        std::uint32_t imageCount = caps.minImageCount + 1U;
        if (caps.maxImageCount > 0U && imageCount > caps.maxImageCount) {
            imageCount = caps.maxImageCount;
        }

        VkSwapchainCreateInfoKHR scInfo{};
        scInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        scInfo.surface = target.surface;
        scInfo.minImageCount = imageCount;
        scInfo.imageFormat = surfFmt.format;
        scInfo.imageColorSpace = surfFmt.colorSpace;
        scInfo.imageExtent = extent;
        scInfo.imageArrayLayers = 1;
        scInfo.imageUsage =
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        scInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        scInfo.preTransform = caps.currentTransform;
        scInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        scInfo.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        scInfo.clipped = VK_TRUE;
        scInfo.oldSwapchain = oldSwapchain;

        const VkResult res = vk.vkCreateSwapchainKHR(device, &scInfo, nullptr, &target.swapchain);
        if (oldSwapchain != VK_NULL_HANDLE) {
            vk.vkDestroySwapchainKHR(device, oldSwapchain, nullptr);
        }
        if (res != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkCreateSwapchainKHR failed");
        }
        return finishSwapchainSetup(target, extent);
    }

    Expected<void> finishSwapchainSetup(Target& target, VkExtent2D extent) const {
        if (Expected<VkRenderPass> rp =
                createRenderPass(target.swapchainFormat, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            !rp) {
            destroySwapchainResources(target);
            return std::unexpected{rp.error()};
        } else {
            target.swapchainRenderPass = *rp;
        }

        if (target.swapchainFormat != kOffscreenFormat) {
            if (Expected<void> res =
                    createPipelines(target.swapchainRenderPass, target.swapchainShapePipeline,
                                    target.swapchainMeshPipeline);
                !res) {
                destroySwapchainResources(target);
                return res;
            }
        }

        std::uint32_t imgCount = 0;
        vk.vkGetSwapchainImagesKHR(device, target.swapchain, &imgCount, nullptr);
        target.swapchainImages.resize(imgCount);
        vk.vkGetSwapchainImagesKHR(device, target.swapchain, &imgCount,
                                   target.swapchainImages.data());

        target.swapchainViews.reserve(imgCount);
        target.swapchainFramebuffers.reserve(imgCount);
        for (VkImage img : target.swapchainImages) {
            VkImageViewCreateInfo viewInfo{};
            viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewInfo.image = img;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = target.swapchainFormat;
            viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            viewInfo.subresourceRange.levelCount = 1;
            viewInfo.subresourceRange.layerCount = 1;
            VkImageView view = VK_NULL_HANDLE;
            if (vk.vkCreateImageView(device, &viewInfo, nullptr, &view) != VK_SUCCESS) {
                destroySwapchainResources(target);
                return makeUnexpected(ErrorCode::Internal, "vkCreateImageView failed for swapchain");
            }
            target.swapchainViews.push_back(view);

            VkFramebufferCreateInfo fbInfo{};
            fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fbInfo.renderPass = target.swapchainRenderPass;
            fbInfo.attachmentCount = 1;
            fbInfo.pAttachments = &view;
            fbInfo.width = extent.width;
            fbInfo.height = extent.height;
            fbInfo.layers = 1;
            VkFramebuffer fb = VK_NULL_HANDLE;
            if (vk.vkCreateFramebuffer(device, &fbInfo, nullptr, &fb) != VK_SUCCESS) {
                destroySwapchainResources(target);
                return makeUnexpected(ErrorCode::Internal,
                                      "vkCreateFramebuffer failed for swapchain");
            }
            target.swapchainFramebuffers.push_back(fb);
        }
        target.size = {.width = extent.width, .height = extent.height};
        target.needsRecreate = false;
        return {};
    }

    Expected<void> allocateSurfaceImage(SurfaceEntry& entry) const {
        detail::destroyImage(vk, device, entry.alloc);
        if (entry.width == 0 || entry.height == 0) {
            return {};
        }
        if (Expected<void> res = detail::createImage2D(
                vk, physicalDevice, device, entry.width, entry.height, kSurfaceFormat,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_IMAGE_ASPECT_COLOR_BIT, entry.alloc);
            !res) {
            return res;
        }
        const std::vector<std::uint8_t> zeros(
            static_cast<std::size_t>(entry.width) * entry.height * 4U, 0U);
        return detail::uploadImageRegion(
            vk, physicalDevice, device, commandPool, graphicsQueue, entry.alloc, 0, 0, entry.width,
            entry.height, zeros.data(), zeros.size(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    struct BuiltSurfaces {
        detail::SurfaceTextures map;
        std::vector<VkImageView> views;
    };

    [[nodiscard]] BuiltSurfaces collectSurfaces() const {
        BuiltSurfaces result;
        result.views.reserve(gpuSurfaces.size());
        for (const auto& [id, entry] : gpuSurfaces) {
            const auto slot = static_cast<std::uint32_t>(result.views.size());
            result.views.push_back(entry.alloc.view);
            result.map.emplace(
                id, detail::SurfaceTexture{.slot = slot,
                                           .size = render::SurfaceSize{.width = entry.width,
                                                                       .height = entry.height}});
        }
        return result;
    }

    [[nodiscard]] Expected<detail::ShapeFrame> build(const Target& target,
                                                     const render::DrawList& frame,
                                                     const detail::SurfaceTextures& surfaces) {
        const detail::GlyphSource source{.rasterizer = glyphs, .atlas = &atlas};
        for (int attempt = 0; attempt < 2; ++attempt) {
            Expected<std::optional<detail::ShapeFrame>> built = detail::buildFrame(
                frame, target.desc.scale, target.size.width, target.size.height, source, surfaces);
            if (!built) {
                return std::unexpected{built.error()};
            }
            if (built->has_value()) {
                return std::move(**built);
            }
            atlas.clear();
            if (Expected<void> reallocated = allocateAtlasImage(); !reallocated) {
                return std::unexpected{reallocated.error()};
            }
        }
        return makeUnexpected(ErrorCode::Unavailable,
                              "the frame's glyphs do not fit in the glyph atlas");
    }

    Expected<void> uploadGlyphs() {
        const std::vector<detail::AtlasUpload> uploads = atlas.takeUploads();
        for (const detail::AtlasUpload& u : uploads) {
            if (Expected<void> res = detail::uploadImageRegion(
                    vk, physicalDevice, device, commandPool, graphicsQueue, atlasImage,
                    static_cast<std::int32_t>(u.x), static_cast<std::int32_t>(u.y), u.width,
                    u.height, u.coverage.data(), u.coverage.size(),
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                !res) {
                return res;
            }
        }
        return {};
    }

    Expected<void> uploadFrameBuffers(Target& target, const detail::ShapeFrame& frame) const {
        if (!frame.instances.empty()) {
            const std::size_t bytes = frame.instances.size() * sizeof(detail::ShapeInstance);
            if (target.frameRes.instanceBuf.size < bytes) {
                if (Expected<void> res = detail::createBuffer(
                        vk, physicalDevice, device, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                        target.frameRes.instanceBuf, true);
                    !res) {
                    return res;
                }
            }
            if (Expected<void> res = detail::uploadBufferData(
                    vk, device, target.frameRes.instanceBuf, frame.instances.data(), bytes);
                !res) {
                return res;
            }
        }

        if (!frame.corners.empty()) {
            const std::size_t bytes = frame.corners.size() * sizeof(detail::MeshCorner);
            if (target.frameRes.meshBuf.size < bytes) {
                if (Expected<void> res = detail::createBuffer(
                        vk, physicalDevice, device, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                        target.frameRes.meshBuf, true);
                    !res) {
                    return res;
                }
            }
            if (Expected<void> res = detail::uploadBufferData(
                    vk, device, target.frameRes.meshBuf, frame.corners.data(), bytes);
                !res) {
                return res;
            }
        }

        if (frame.paintRows > 0 && frame.paintWidth > 0) {
            if (target.frameRes.paintImage.width != frame.paintWidth ||
                target.frameRes.paintImage.height != frame.paintRows) {
                if (Expected<void> res = detail::createImage2D(
                        vk, physicalDevice, device, frame.paintWidth, frame.paintRows,
                        VK_FORMAT_R32G32B32A32_SFLOAT,
                        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                        target.frameRes.paintImage);
                    !res) {
                    return res;
                }
            }
            const std::size_t bytes = frame.paints.size() * sizeof(std::array<float, 4>);
            return detail::uploadImageRegion(
                vk, physicalDevice, device, commandPool, graphicsQueue, target.frameRes.paintImage,
                0, 0, frame.paintWidth, frame.paintRows, frame.paints.data(), bytes,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        return {};
    }

    Expected<VkDescriptorSet> allocateAndWriteDescriptor(Target& target, VkImageView paintView,
                                                         VkImageView surfaceView) const {
        VkDescriptorSetAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocInfo.descriptorPool = target.descriptorPool;
        allocInfo.descriptorSetCount = 1;
        allocInfo.pSetLayouts = &descriptorSetLayout;

        VkDescriptorSet set = VK_NULL_HANDLE;
        if (vk.vkAllocateDescriptorSets(device, &allocInfo, &set) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkAllocateDescriptorSets failed");
        }

        const std::array<VkDescriptorImageInfo, 3> imgInfos{{
            {.sampler = sampler,
             .imageView = paintView,
             .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {.sampler = sampler,
             .imageView = atlasImage.view,
             .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {.sampler = sampler,
             .imageView = surfaceView,
             .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        }};
        std::array<VkWriteDescriptorSet, 3> writes{};
        for (std::uint32_t i = 0; i < 3; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &imgInfos[i];
        }
        vk.vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(),
                                  0, nullptr);
        return set;
    }

    Expected<void> recordBatches(Target& target, const detail::ShapeFrame& built,
                                 const BuiltSurfaces& surfaces, VkPipeline activeShapePipe,
                                 VkPipeline activeMeshPipe) const {
        const VkImageView paintView = (built.paintRows > 0 && built.paintWidth > 0 &&
                                       target.frameRes.paintImage.view != VK_NULL_HANDLE)
                                          ? target.frameRes.paintImage.view
                                          : dummyPaintImage.view;
        const Expected<VkDescriptorSet> defaultSet =
            allocateAndWriteDescriptor(target, paintView, dummySurfaceImage.view);
        if (!defaultSet) {
            return std::unexpected{defaultSet.error()};
        }

        const std::vector<detail::ShapeInstance>& shapes = built.instances;
        const auto kindOf = [&shapes](std::size_t idx) { return shapes.at(idx).params.at(0); };
        constexpr auto kSurface = static_cast<float>(detail::ShapeKind::Surface);
        constexpr auto kMesh = static_cast<float>(detail::ShapeKind::Mesh);

        std::size_t first = 0;
        while (first < shapes.size()) {
            if (kindOf(first) == kMesh) {
                const auto firstCorner = static_cast<std::uint32_t>(shapes.at(first).params.at(1));
                std::uint32_t cornerCount = 0;
                std::size_t end = first;
                for (; end < shapes.size() && kindOf(end) == kMesh; ++end) {
                    cornerCount += static_cast<std::uint32_t>(shapes.at(end).params.at(2));
                }
                if (cornerCount > 0) {
                    vk.vkCmdBindPipeline(target.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                         activeMeshPipe);
                    vk.vkCmdBindDescriptorSets(target.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                               pipelineLayout, 0, 1, &*defaultSet, 0, nullptr);
                    const VkDeviceSize offset = 0;
                    vk.vkCmdBindVertexBuffers(target.cmd, 0, 1, &target.frameRes.meshBuf.buffer,
                                              &offset);
                    vk.vkCmdDraw(target.cmd, cornerCount, 1, firstCorner, 0);
                }
                first = end;
                continue;
            }

            const bool isSurface = kindOf(first) == kSurface;
            std::size_t end = first + 1;
            VkDescriptorSet activeSet = *defaultSet;
            if (!isSurface) {
                while (end < shapes.size() && kindOf(end) != kSurface && kindOf(end) != kMesh) {
                    ++end;
                }
            } else {
                const auto slot = static_cast<std::size_t>(shapes.at(first).params.at(1));
                const VkImageView surfView =
                    (slot < surfaces.views.size() && surfaces.views.at(slot) != VK_NULL_HANDLE)
                        ? surfaces.views.at(slot)
                        : dummySurfaceImage.view;
                const Expected<VkDescriptorSet> surfSet =
                    allocateAndWriteDescriptor(target, paintView, surfView);
                if (!surfSet) {
                    return std::unexpected{surfSet.error()};
                }
                activeSet = *surfSet;
            }

            vk.vkCmdBindPipeline(target.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, activeShapePipe);
            vk.vkCmdBindDescriptorSets(target.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout,
                                       0, 1, &activeSet, 0, nullptr);
            const std::array<VkBuffer, 2> bufs{quadCornerBuf.buffer,
                                               target.frameRes.instanceBuf.buffer};
            const std::array<VkDeviceSize, 2> offsets{0, 0};
            vk.vkCmdBindVertexBuffers(target.cmd, 0, 2, bufs.data(), offsets.data());
            vk.vkCmdDraw(target.cmd, 4, static_cast<std::uint32_t>(end - first), 0,
                         static_cast<std::uint32_t>(first));
            first = end;
        }
        return {};
    }

    Expected<void> acquireSwapchainForSubmit(Target& target) const {
        if (target.needsRecreate || target.swapchain == VK_NULL_HANDLE) {
            if (Expected<void> res = createSwapchainResources(target); !res) {
                return res;
            }
            if (target.swapchain == VK_NULL_HANDLE) {
                return {};
            }
        }

        const VkResult acq = vk.vkAcquireNextImageKHR(
            device, target.swapchain, UINT64_MAX, target.imageAvailableSem, VK_NULL_HANDLE,
            &target.acquiredImageIndex);
        if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
            if (Expected<void> res = createSwapchainResources(target); !res) {
                return res;
            }
            if (target.swapchain == VK_NULL_HANDLE) {
                return {};
            }
            const VkResult retry = vk.vkAcquireNextImageKHR(
                device, target.swapchain, UINT64_MAX, target.imageAvailableSem, VK_NULL_HANDLE,
                &target.acquiredImageIndex);
            if (retry != VK_SUCCESS && retry != VK_SUBOPTIMAL_KHR) {
                return makeUnexpected(ErrorCode::Internal, "vkAcquireNextImageKHR failed");
            }
        } else if (acq == VK_SUBOPTIMAL_KHR) {
            target.needsRecreate = true;
        } else if (acq != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkAcquireNextImageKHR failed");
        }
        return {};
    }

    Expected<void> draw(Target& target, const render::DrawList& frame) {
        if (target.size.isEmpty()) {
            return {};
        }
        const BuiltSurfaces surfaces = collectSurfaces();
        Expected<detail::ShapeFrame> built = build(target, frame, surfaces.map);
        if (!built) {
            return std::unexpected{built.error()};
        }
        if (Expected<void> res = uploadGlyphs(); !res) {
            return res;
        }

        vk.vkWaitForFences(device, 1, &target.fence, VK_TRUE, UINT64_MAX);
        if (!target.owned) {
            if (Expected<void> res = acquireSwapchainForSubmit(target); !res) {
                return res;
            }
            if (target.swapchain == VK_NULL_HANDLE) {
                return {};
            }
        }
        vk.vkResetFences(device, 1, &target.fence);
        vk.vkResetDescriptorPool(device, target.descriptorPool, 0);

        if (Expected<void> res = uploadFrameBuffers(target, *built); !res) {
            return res;
        }
        return recordAndSubmit(target, *built, surfaces);
    }

    Expected<void> recordAndSubmit(Target& target, const detail::ShapeFrame& built,
                                   const BuiltSurfaces& surfaces) const {
        vk.vkResetCommandBuffer(target.cmd, 0);
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vk.vkBeginCommandBuffer(target.cmd, &beginInfo) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkBeginCommandBuffer failed");
        }

        const VkRenderPass rp =
            target.owned ? offscreenRenderPass : target.swapchainRenderPass;
        const VkFramebuffer fb = target.owned
                                     ? target.offscreenFramebuffers[target.back]
                                     : target.swapchainFramebuffers[target.acquiredImageIndex];
        const VkPipeline activeShape =
            (!target.owned && target.swapchainShapePipeline != VK_NULL_HANDLE)
                ? target.swapchainShapePipeline
                : shapePipeline;
        const VkPipeline activeMesh =
            (!target.owned && target.swapchainMeshPipeline != VK_NULL_HANDLE)
                ? target.swapchainMeshPipeline
                : meshPipeline;

        VkClearValue clearVal{};
        clearVal.color = {{0.0F, 0.0F, 0.0F, 0.0F}};
        VkRenderPassBeginInfo rpBegin{};
        rpBegin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpBegin.renderPass = rp;
        rpBegin.framebuffer = fb;
        rpBegin.renderArea = {{0, 0}, {target.size.width, target.size.height}};
        rpBegin.clearValueCount = 1;
        rpBegin.pClearValues = &clearVal;

        vk.vkCmdBeginRenderPass(target.cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

        const VkViewport viewport{0.0F, 0.0F, static_cast<float>(target.size.width),
                                  static_cast<float>(target.size.height), 0.0F, 1.0F};
        const VkRect2D scissor{{0, 0}, {target.size.width, target.size.height}};
        vk.vkCmdSetViewport(target.cmd, 0, 1, &viewport);
        vk.vkCmdSetScissor(target.cmd, 0, 1, &scissor);

        const FramePushConstants pc{.targetWidth = static_cast<float>(target.size.width),
                                    .targetHeight = static_cast<float>(target.size.height),
                                    .scale = target.desc.scale,
                                    .pad = 0.0F};
        vk.vkCmdPushConstants(target.cmd, pipelineLayout,
                              VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                              sizeof(pc), &pc);

        if (!built.instances.empty()) {
            if (Expected<void> res = recordBatches(target, built, surfaces, activeShape, activeMesh);
                !res) {
                vk.vkEndCommandBuffer(target.cmd);
                return res;
            }
        }

        vk.vkCmdEndRenderPass(target.cmd);
        if (vk.vkEndCommandBuffer(target.cmd) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkEndCommandBuffer failed");
        }

        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &target.cmd;
        const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        if (!target.owned) {
            submitInfo.waitSemaphoreCount = 1;
            submitInfo.pWaitSemaphores = &target.imageAvailableSem;
            submitInfo.pWaitDstStageMask = &waitStage;
            submitInfo.signalSemaphoreCount = 1;
            submitInfo.pSignalSemaphores = &target.renderFinishedSem;
            target.hasPendingFrame = true;
        }
        if (vk.vkQueueSubmit(graphicsQueue, 1, &submitInfo, target.fence) != VK_SUCCESS) {
            return makeUnexpected(ErrorCode::Internal, "vkQueueSubmit failed");
        }
        return {};
    }

    [[nodiscard]] Image readBack(Target& target, render::PixelRect rect) const {
        Image image{rect.width, rect.height};
        if (rect.width == 0 || rect.height == 0 || target.size.isEmpty()) {
            return image;
        }
        vk.vkWaitForFences(device, 1, &target.fence, VK_TRUE, UINT64_MAX);

        VkImage srcImage = VK_NULL_HANDLE;
        VkFormat srcFormat = kOffscreenFormat;
        VkImageLayout srcLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (target.owned) {
            if (!target.hasPresented) {
                return image;
            }
            const auto& shown = target.offscreenImages[1U - target.back];
            srcImage = shown.image;
            srcFormat = shown.format;
            srcLayout = shown.layout;
        } else if (!target.swapchainImages.empty() &&
                   target.acquiredImageIndex < target.swapchainImages.size()) {
            srcImage = target.swapchainImages[target.acquiredImageIndex];
            srcFormat = target.swapchainFormat;
            srcLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        }
        if (srcImage == VK_NULL_HANDLE) {
            return image;
        }

        const std::size_t pixelCount = static_cast<std::size_t>(rect.width) * rect.height;
        const std::size_t byteCount = pixelCount * 4U;
        detail::VkBufferAlloc staging;
        if (!detail::createBuffer(
                vk, physicalDevice, device, byteCount, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                staging, true)) {
            return image;
        }

        Expected<VkCommandBuffer> cmd = detail::beginOneShotCommands(vk, device, commandPool);
        if (cmd) {
            detail::cmdTransitionImageLayout(vk, *cmd, srcImage, srcLayout,
                                             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy region{};
            region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.layerCount = 1;
            region.imageOffset = {static_cast<std::int32_t>(rect.x),
                                  static_cast<std::int32_t>(rect.y), 0};
            region.imageExtent = {rect.width, rect.height, 1};
            vk.vkCmdCopyImageToBuffer(*cmd, srcImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                      staging.buffer, 1, &region);
            detail::cmdTransitionImageLayout(vk, *cmd, srcImage,
                                             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, srcLayout);
            (void)detail::endOneShotCommands(vk, device, commandPool, graphicsQueue, *cmd);

            const auto* raw = static_cast<const std::uint8_t*>(staging.mapped);
            const bool bgra = isBgraFormat(srcFormat);
            auto out = image.pixels().begin();
            for (std::size_t i = 0; i < pixelCount; ++i) {
                const std::size_t base = i * 4U;
                const std::uint8_t r = bgra ? raw[base + 2U] : raw[base + 0U];
                const std::uint8_t g = raw[base + 1U];
                const std::uint8_t b = bgra ? raw[base + 0U] : raw[base + 2U];
                const std::uint8_t a = raw[base + 3U];
                *out++ = premulToStraight(r, g, b, a);
            }
        }
        detail::destroyBuffer(vk, device, staging);
        return image;
    }

    detail::VkProcs vk;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily = 0;

    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkRenderPass offscreenRenderPass = VK_NULL_HANDLE;
    VkPipeline shapePipeline = VK_NULL_HANDLE;
    VkPipeline meshPipeline = VK_NULL_HANDLE;

    detail::VkBufferAlloc quadCornerBuf;
    const render::FontRasterizer* glyphs = nullptr;
    detail::GlyphAtlas atlas{kAtlasSize};
    detail::VkImageAlloc atlasImage;
    detail::VkImageAlloc dummyPaintImage;
    detail::VkImageAlloc dummySurfaceImage;

    std::unordered_map<std::uint64_t, Target> targets;
    std::uint64_t nextId = 1;
    std::unordered_map<std::uint64_t, SurfaceEntry> gpuSurfaces;
    std::uint64_t nextSurface = 1;
};

Expected<std::unique_ptr<VulkanRenderBackend>>
VulkanRenderBackend::create(const VulkanCreateInfo& info, const render::FontRasterizer* glyphs) {
    auto impl = std::make_unique<Impl>(glyphs);
    if (Expected<void> ready = impl->initialize(info); !ready) {
        return std::unexpected{ready.error()};
    }
    return std::make_unique<VulkanRenderBackend>(std::move(impl));
}

VulkanRenderBackend::VulkanRenderBackend(std::unique_ptr<Impl> impl) noexcept
    : m_impl{std::move(impl)} {}

VulkanRenderBackend::~VulkanRenderBackend() = default;

void* VulkanRenderBackend::vkGetInstanceProcAddr() const noexcept {
    return reinterpret_cast<void*>(m_impl->vk.vkGetInstanceProcAddr);
}

void* VulkanRenderBackend::instance() const noexcept {
    return m_impl->instance;
}

void* VulkanRenderBackend::physicalDevice() const noexcept {
    return m_impl->physicalDevice;
}

void* VulkanRenderBackend::device() const noexcept {
    return m_impl->device;
}

void* VulkanRenderBackend::graphicsQueue() const noexcept {
    return m_impl->graphicsQueue;
}

std::uint32_t VulkanRenderBackend::graphicsQueueFamily() const noexcept {
    return m_impl->graphicsQueueFamily;
}

Expected<RenderTargetId>
VulkanRenderBackend::createSwapchainTarget(const RenderTargetDesc& desc,
                                           VulkanSwapchainBinding binding) {
    if (!isValid(desc)) {
        return invalidDesc();
    }
    if (binding.vkSurface == 0) {
        return makeUnexpected(ErrorCode::InvalidArgument, "vkSurface must not be null");
    }
    Target target;
    target.desc = desc;
    target.size = pixelSizeOf(desc);
    target.owned = false;
    target.surface = detail::u64ToHandle<VkSurfaceKHR>(binding.vkSurface);

    if (Expected<void> res = m_impl->initTargetSyncAndDescriptors(target); !res) {
        m_impl->destroyTargetResources(target);
        return std::unexpected{res.error()};
    }
    if (!target.size.isEmpty()) {
        if (Expected<void> res = m_impl->createSwapchainResources(target); !res) {
            m_impl->destroyTargetResources(target);
            return std::unexpected{res.error()};
        }
    }
    const RenderTargetId id{.value = m_impl->nextId++};
    m_impl->targets.emplace(id.value, std::move(target));
    return id;
}

Expected<RenderTargetId> VulkanRenderBackend::createTarget(const RenderTargetDesc& desc) {
    if (!isValid(desc)) {
        return invalidDesc();
    }
    Target target;
    target.desc = desc;
    target.size = pixelSizeOf(desc);
    target.owned = true;
    if (Expected<void> res = m_impl->initTargetSyncAndDescriptors(target); !res) {
        m_impl->destroyTargetResources(target);
        return std::unexpected{res.error()};
    }
    if (Expected<void> res = m_impl->allocateOffscreenTarget(target); !res) {
        m_impl->destroyTargetResources(target);
        return std::unexpected{res.error()};
    }
    const RenderTargetId id{.value = m_impl->nextId++};
    m_impl->targets.emplace(id.value, std::move(target));
    return id;
}

Expected<void> VulkanRenderBackend::destroyTarget(RenderTargetId id) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    m_impl->destroyTargetResources(found->second);
    m_impl->targets.erase(found);
    return {};
}

Expected<void> VulkanRenderBackend::resizeTarget(RenderTargetId id, const RenderTargetDesc& desc) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    if (!isValid(desc)) {
        return invalidDesc();
    }
    Target& target = found->second;
    m_impl->vk.vkWaitForFences(m_impl->device, 1, &target.fence, VK_TRUE, UINT64_MAX);
    target.desc = desc;
    target.size = pixelSizeOf(desc);
    if (!target.owned) {
        target.hasPendingFrame = false;
        target.needsRecreate = true;
        if (!target.size.isEmpty()) {
            return m_impl->createSwapchainResources(target);
        }
        m_impl->destroySwapchainResources(target);
        return {};
    }
    target.back = 0;
    target.hasPresented = false;
    return m_impl->allocateOffscreenTarget(target);
}

Expected<void> VulkanRenderBackend::submit(RenderTargetId id, const render::DrawList& frame) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    if (m_impl->glyphs == nullptr) {
        const bool hasText =
            std::ranges::any_of(frame.commands(), [](const render::DrawCommand& command) {
                return std::holds_alternative<render::DrawGlyphRun>(command);
            });
        if (hasText) {
            return makeUnexpected(ErrorCode::Unavailable,
                                  "this renderer has no FontRasterizer for glyph runs");
        }
    }
    return m_impl->draw(found->second, frame);
}

Expected<void> VulkanRenderBackend::present(RenderTargetId id) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    Target& target = found->second;
    if (target.owned) {
        target.back = 1U - target.back;
        target.hasPresented = true;
        return {};
    }
    if (!target.hasPendingFrame || target.swapchain == VK_NULL_HANDLE) {
        return {};
    }
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &target.renderFinishedSem;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &target.swapchain;
    presentInfo.pImageIndices = &target.acquiredImageIndex;

    const VkResult res = m_impl->vk.vkQueuePresentKHR(m_impl->graphicsQueue, &presentInfo);
    target.hasPendingFrame = false;
    if (res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR) {
        target.needsRecreate = true;
        return {};
    }
    if (res != VK_SUCCESS) {
        return makeUnexpected(ErrorCode::Internal, "vkQueuePresentKHR failed");
    }
    return {};
}

tasks::AsyncResult<render::CapturedFrame> VulkanRenderBackend::capture(RenderTargetId id,
                                                                       std::optional<Rect> region) {
    using Result = tasks::AsyncResult<render::CapturedFrame>;
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return Result::failed(unknownTarget(id).error());
    }
    const Expected<render::PixelRect> pixels = render::captureRect(found->second.desc, region);
    if (!pixels) {
        return Result::failed(pixels.error());
    }
    Image image = m_impl->readBack(found->second, *pixels);
    return Result::ready(
        render::CapturedFrame{.image = std::move(image), .scale = found->second.desc.scale});
}

Expected<render::SurfaceId> VulkanRenderBackend::createSurface(render::SurfaceSize size) {
    SurfaceEntry entry{.alloc = {}, .width = size.width, .height = size.height};
    if (Expected<void> res = m_impl->allocateSurfaceImage(entry); !res) {
        return std::unexpected{res.error()};
    }
    const render::SurfaceId id{.value = m_impl->nextSurface++};
    m_impl->gpuSurfaces.emplace(id.value, std::move(entry));
    return id;
}

Expected<void> VulkanRenderBackend::resizeSurface(render::SurfaceId id, render::SurfaceSize size) {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    SurfaceEntry& entry = found->second;
    entry.width = size.width;
    entry.height = size.height;
    if (Expected<void> res = m_impl->allocateSurfaceImage(entry); !res) {
        entry = SurfaceEntry{};
        return res;
    }
    return {};
}

Expected<void> VulkanRenderBackend::destroySurface(render::SurfaceId id) {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    m_impl->vk.vkDeviceWaitIdle(m_impl->device);
    detail::destroyImage(m_impl->vk, m_impl->device, found->second.alloc);
    m_impl->gpuSurfaces.erase(found);
    return {};
}

Expected<void> VulkanRenderBackend::writeSurface(render::SurfaceId id, const Image& image) {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    SurfaceEntry& entry = found->second;
    if (image.width() != entry.width || image.height() != entry.height) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("surface {} is {}x{}, the image {}x{}", id.value,
                                          entry.width, entry.height, image.width(),
                                          image.height()));
    }
    if (entry.alloc.image == VK_NULL_HANDLE) {
        return {};
    }
    return detail::uploadImageRegion(
        m_impl->vk, m_impl->physicalDevice, m_impl->device, m_impl->commandPool,
        m_impl->graphicsQueue, entry.alloc, 0, 0, entry.width, entry.height,
        image.pixels().data(), image.pixels().size_bytes(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

Expected<VulkanSurface> VulkanRenderBackend::vulkanSurface(render::SurfaceId id) const {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    const SurfaceEntry& entry = found->second;
    if (entry.alloc.image == VK_NULL_HANDLE) {
        return VulkanSurface{};
    }
    return VulkanSurface{.image = detail::handleToU64(entry.alloc.image),
                         .imageView = detail::handleToU64(entry.alloc.view),
                         .width = entry.width,
                         .height = entry.height,
                         .vkFormat = static_cast<std::uint32_t>(kSurfaceFormat)};
}

} // namespace coil::render_vulkan
