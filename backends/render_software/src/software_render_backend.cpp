#include "glyph_cache.hpp"
#include "rasterizer.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render_software/software_render_backend.hpp>
#include <coil/tasks/async_result.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

namespace coil::render_software {

SoftwareRenderBackend::SoftwareRenderBackend() = default;

SoftwareRenderBackend::SoftwareRenderBackend(const render::FontRasterizer& glyphs,
                                             std::size_t glyphCacheBytes)
    : m_glyphs(&glyphs)
    , m_glyphCache(std::make_unique<detail::GlyphCache>(glyphCacheBytes)) {}

SoftwareRenderBackend::~SoftwareRenderBackend() = default;

using render::DrawList;
using render::Image;
using render::RenderTargetDesc;
using render::RenderTargetId;

namespace {

/// Size finite and >= 0, scale finite and > 0 (SPEC-0020 rule 1).
bool isValid(const RenderTargetDesc& desc) {
    return std::isfinite(desc.size.width) && std::isfinite(desc.size.height) &&
           desc.size.width >= 0.0F && desc.size.height >= 0.0F && std::isfinite(desc.scale) &&
           desc.scale > 0.0F;
}

std::unexpected<Error> invalidDesc() {
    return makeUnexpected(ErrorCode::InvalidArgument,
                          "a render target needs a finite size >= 0 and a finite scale > 0");
}

std::unexpected<Error> unknownTarget(RenderTargetId id) {
    return makeUnexpected(ErrorCode::NotFound, std::format("render target {}", id.value));
}

std::unexpected<Error> unknownSurface(render::SurfaceId id) {
    return makeUnexpected(ErrorCode::NotFound, std::format("surface {}", id.value));
}

/// A transparent image of the target's pixel size, ceil(size x scale) (SPEC-0021 rule 1).
Image blankImage(const RenderTargetDesc& desc) {
    return Image{static_cast<std::uint32_t>(std::ceil(desc.size.width * desc.scale)),
                 static_cast<std::uint32_t>(std::ceil(desc.size.height * desc.scale))};
}

} // namespace

Expected<RenderTargetId> SoftwareRenderBackend::createTarget(const RenderTargetDesc& desc) {
    if (!isValid(desc)) {
        return invalidDesc();
    }
    const RenderTargetId id{.value = m_nextId++};
    m_targets.emplace(id.value,
                      Target{.desc = desc, .back = blankImage(desc), .front = blankImage(desc)});
    return id;
}

Expected<void> SoftwareRenderBackend::destroyTarget(RenderTargetId id) {
    if (m_targets.erase(id.value) == 0) {
        return unknownTarget(id);
    }
    return {};
}

Expected<void> SoftwareRenderBackend::resizeTarget(RenderTargetId id,
                                                   const RenderTargetDesc& desc) {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    if (!isValid(desc)) {
        return invalidDesc();
    }
    target->second = Target{.desc = desc, .back = blankImage(desc), .front = blankImage(desc)};
    return {};
}

Expected<void> SoftwareRenderBackend::submit(RenderTargetId id, const DrawList& frame) {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    if (m_glyphs == nullptr) {
        // SPEC-0033 rule 8: refuse text up front, before drawing anything.
        const bool hasText =
            std::ranges::any_of(frame.commands(), [](const render::DrawCommand& command) {
                return std::holds_alternative<render::DrawGlyphRun>(command);
            });
        if (hasText) {
            return makeUnexpected(ErrorCode::Unavailable,
                                  "this renderer has no FontRasterizer for glyph runs");
        }
    }
    return detail::rasterize(
        frame, target->second.desc.scale, target->second.back,
        detail::GlyphSource{.rasterizer = m_glyphs, .cache = m_glyphCache.get()}, m_surfaces);
}

Expected<void> SoftwareRenderBackend::present(RenderTargetId id) {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    target->second.front = target->second.back;
    return {};
}

Expected<Image> SoftwareRenderBackend::backBuffer(RenderTargetId id) const {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    return target->second.back;
}

Expected<Image> SoftwareRenderBackend::frontBuffer(RenderTargetId id) const {
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return unknownTarget(id);
    }
    return target->second.front;
}

tasks::AsyncResult<render::CapturedFrame>
SoftwareRenderBackend::capture(RenderTargetId id, std::optional<Rect> region) {
    using Result = tasks::AsyncResult<render::CapturedFrame>;
    const auto target = m_targets.find(id.value);
    if (target == m_targets.end()) {
        return Result::failed(unknownTarget(id).error());
    }
    const Expected<render::PixelRect> pixels = render::captureRect(target->second.desc, region);
    if (!pixels) {
        return Result::failed(pixels.error());
    }
    // A copy of the front buffer's pixels inside the rectangle (rules 5, 7).
    const Image& shown = target->second.front;
    Image image{pixels->width, pixels->height};
    auto out = image.pixels().begin();
    for (std::uint32_t y = 0; y < pixels->height; ++y) {
        for (std::uint32_t x = 0; x < pixels->width; ++x) {
            *out++ = shown.pixel(pixels->x + x, pixels->y + y).value_or(Pixel{});
        }
    }
    return Result::ready(
        render::CapturedFrame{.image = std::move(image), .scale = target->second.desc.scale});
}

Expected<render::SurfaceId> SoftwareRenderBackend::createSurface(render::SurfaceSize size) {
    const render::SurfaceId id{.value = m_nextSurface++};
    m_surfaces.emplace(id.value, Image{size.width, size.height});
    return id;
}

Expected<void> SoftwareRenderBackend::resizeSurface(render::SurfaceId id,
                                                    render::SurfaceSize size) {
    const auto surface = m_surfaces.find(id.value);
    if (surface == m_surfaces.end()) {
        return unknownSurface(id);
    }
    surface->second = Image{size.width, size.height};
    return {};
}

Expected<void> SoftwareRenderBackend::destroySurface(render::SurfaceId id) {
    if (m_surfaces.erase(id.value) == 0) {
        return unknownSurface(id);
    }
    return {};
}

Expected<void> SoftwareRenderBackend::writeSurface(render::SurfaceId id, const Image& image) {
    const auto surface = m_surfaces.find(id.value);
    if (surface == m_surfaces.end()) {
        return unknownSurface(id);
    }
    if (image.width() != surface->second.width() || image.height() != surface->second.height()) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("surface {} is {}x{}, the image {}x{}", id.value,
                                          surface->second.width(), surface->second.height(),
                                          image.width(), image.height()));
    }
    surface->second = image;
    return {};
}

} // namespace coil::render_software
