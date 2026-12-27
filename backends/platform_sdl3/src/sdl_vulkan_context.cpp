#include <coil/platform_sdl3/sdl_vulkan_context.hpp>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_vulkan.h>

#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace coil::platform_sdl3 {

namespace detail {
[[nodiscard]] Expected<SDL_Window*> vulkanWindowHandle(platform::WindowSystem& system,
                                                       platform::WindowId id);
} // namespace detail

struct SdlVulkanContext::Impl {
    explicit Impl(SDL_Window* window) noexcept
        : window{window} {}

    SDL_Window* window = nullptr;
};

SdlVulkanContext::SdlVulkanContext(std::unique_ptr<Impl> impl) noexcept
    : m_impl{std::move(impl)} {}

SdlVulkanContext::~SdlVulkanContext() = default;

void* SdlVulkanContext::vkGetInstanceProcAddr() noexcept {
    return reinterpret_cast<void*>(SDL_Vulkan_GetVkGetInstanceProcAddr());
}

std::vector<std::string> SdlVulkanContext::requiredInstanceExtensions() const {
    Uint32 count = 0;
    const char* const* const extensions = SDL_Vulkan_GetInstanceExtensions(&count);
    if (extensions == nullptr || count == 0) {
        return {};
    }
    std::vector<std::string> result;
    result.reserve(count);
    for (Uint32 i = 0; i < count; ++i) {
        if (extensions[i] != nullptr) {
            result.emplace_back(extensions[i]);
        }
    }
    return result;
}

namespace {

template <typename H>
[[nodiscard]] std::uint64_t vkHandleToU64(H h) noexcept {
    if constexpr (std::is_pointer_v<H>) {
        return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(h));
    } else {
        return static_cast<std::uint64_t>(h);
    }
}

template <typename H>
[[nodiscard]] H u64ToVkHandle(std::uint64_t v) noexcept {
    if constexpr (std::is_pointer_v<H>) {
        return reinterpret_cast<H>(static_cast<std::uintptr_t>(v));
    } else {
        return static_cast<H>(v);
    }
}

} // namespace

Expected<std::uint64_t> SdlVulkanContext::createSurface(void* vkInstance) const {
    if (vkInstance == nullptr) {
        return makeUnexpected(ErrorCode::InvalidArgument, "vkInstance must not be null");
    }
    if (m_impl->window == nullptr) {
        return makeUnexpected(ErrorCode::NotFound, "Vulkan window is no longer valid");
    }
    VkSurfaceKHR surface{};
    if (!SDL_Vulkan_CreateSurface(m_impl->window, reinterpret_cast<VkInstance>(vkInstance),
                                  nullptr, &surface)) {
        return makeUnexpected(ErrorCode::Unavailable,
                              std::format("SDL_Vulkan_CreateSurface failed: {}", SDL_GetError()));
    }
    return vkHandleToU64(surface);
}

void SdlVulkanContext::destroySurface(void* vkInstance,
                                      std::uint64_t vkSurface) const noexcept {
    if (vkInstance == nullptr || vkSurface == 0) {
        return;
    }
    VkSurfaceKHR surface = u64ToVkHandle<VkSurfaceKHR>(vkSurface);
    SDL_Vulkan_DestroySurface(reinterpret_cast<VkInstance>(vkInstance), surface, nullptr);
}

Size SdlVulkanContext::drawableSize() const noexcept {
    int width = 0;
    int height = 0;
    if (m_impl->window != nullptr &&
        SDL_GetWindowSizeInPixels(m_impl->window, &width, &height) && width > 0 && height > 0) {
        return Size{.width = static_cast<float>(width), .height = static_cast<float>(height)};
    }
    return Size{};
}

Expected<std::unique_ptr<SdlVulkanContext>> createVulkanContext(platform::WindowSystem& system,
                                                                platform::WindowId id) {
    auto handle = detail::vulkanWindowHandle(system, id);
    if (!handle) {
        return std::unexpected{std::move(handle.error())};
    }

    if (SDL_Vulkan_GetVkGetInstanceProcAddr() == nullptr) {
        if (!SDL_Vulkan_LoadLibrary(nullptr)) {
            return makeUnexpected(ErrorCode::Unavailable,
                                  std::format("SDL_Vulkan_LoadLibrary failed: {}", SDL_GetError()));
        }
    }

    auto impl = std::make_unique<SdlVulkanContext::Impl>(*handle);
    return std::make_unique<SdlVulkanContext>(std::move(impl));
}

} // namespace coil::platform_sdl3
