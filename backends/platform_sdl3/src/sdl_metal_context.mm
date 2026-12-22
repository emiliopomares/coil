#include <coil/platform_sdl3/sdl_metal_context.hpp>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_metal.h>
#include <SDL3/SDL_video.h>

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <cstdint>
#include <format>
#include <memory>
#include <utility>

namespace coil::platform_sdl3 {

namespace detail {
[[nodiscard]] Expected<SDL_Window*> metalWindowHandle(platform::WindowSystem& system,
                                                      platform::WindowId id);
} // namespace detail

struct SdlMetalContext::Impl {
    Impl(SDL_MetalView view, CAMetalLayer* layer) noexcept
        : view{view}
        , layer{layer} {}

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    ~Impl() {
        layer = nil;
        if (view != nullptr) {
            SDL_Metal_DestroyView(view);
        }
    }

    SDL_MetalView view = nullptr;
    CAMetalLayer* layer = nil;
};

SdlMetalContext::SdlMetalContext(std::unique_ptr<Impl> impl) noexcept
    : m_impl{std::move(impl)} {}

SdlMetalContext::~SdlMetalContext() = default;

void* SdlMetalContext::metalLayer() const noexcept {
    return (__bridge void*)m_impl->layer;
}

void SdlMetalContext::setDrawableSize(std::uint32_t width, std::uint32_t height) noexcept {
    if (m_impl->layer != nil && width > 0 && height > 0) {
        m_impl->layer.drawableSize =
            CGSizeMake(static_cast<CGFloat>(width), static_cast<CGFloat>(height));
    }
}

Expected<std::unique_ptr<SdlMetalContext>> createMetalContext(platform::WindowSystem& system,
                                                              platform::WindowId id) {
    auto handle = detail::metalWindowHandle(system, id);
    if (!handle) {
        return std::unexpected{std::move(handle.error())};
    }
    SDL_Window* window = *handle;

    SDL_MetalView view = SDL_Metal_CreateView(window);
    if (view == nullptr) {
        return makeUnexpected(ErrorCode::Unavailable,
                              std::format("SDL_Metal_CreateView failed: {}", SDL_GetError()));
    }

    void* rawLayer = SDL_Metal_GetLayer(view);
    if (rawLayer == nullptr) {
        SDL_Metal_DestroyView(view);
        return makeUnexpected(ErrorCode::Unavailable,
                              std::format("SDL_Metal_GetLayer failed: {}", SDL_GetError()));
    }

    CAMetalLayer* layer = (__bridge CAMetalLayer*)rawLayer;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly = NO;
    layer.displaySyncEnabled = YES;

    int pixelWidth = 0;
    int pixelHeight = 0;
    if (SDL_GetWindowSizeInPixels(window, &pixelWidth, &pixelHeight) &&
        pixelWidth > 0 && pixelHeight > 0) {
        layer.drawableSize =
            CGSizeMake(static_cast<CGFloat>(pixelWidth), static_cast<CGFloat>(pixelHeight));
    }

    auto impl = std::make_unique<SdlMetalContext::Impl>(view, layer);
    return std::make_unique<SdlMetalContext>(std::move(impl));
}

} // namespace coil::platform_sdl3
