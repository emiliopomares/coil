#include "content_icons.hpp"

#include "content_model.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <span>
#include <utility>

namespace viewport_demo {

namespace {

using coil::foundation::Expected;

/// Running sums for one output pixel: colour premultiplied by alpha, alpha, and covered area.
struct Sum {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double a = 0.0;
    double area = 0.0;

    void add(coil::Pixel pixel, double weight) {
        const double alpha = pixel.a * weight;
        r += pixel.r * alpha;
        g += pixel.g * alpha;
        b += pixel.b * alpha;
        a += alpha;
        area += weight;
    }

    [[nodiscard]] coil::Pixel average() const {
        if (a <= 0.0 || area <= 0.0) {
            return {};
        }
        const auto channel = [](double value) {
            return static_cast<std::uint8_t>(std::clamp(std::lround(value), 0L, 255L));
        };
        return coil::Pixel{
            .r = channel(r / a), .g = channel(g / a), .b = channel(b / a), .a = channel(a / area)};
    }
};

/// How much of source cell [cell, cell + 1) lies inside [from, to).
[[nodiscard]] double overlap(double from, double to, std::uint32_t cell) {
    return std::max(0.0, std::min(to, cell + 1.0) - std::max(from, static_cast<double>(cell)));
}

} // namespace

coil::Image resampled(const coil::Image& source, std::uint32_t width, std::uint32_t height) {
    if (width == 0 || height == 0 || source.width() == 0 || source.height() == 0) {
        return {};
    }
    coil::Image result(width, height);
    const double stepX = static_cast<double>(source.width()) / width;
    const double stepY = static_cast<double>(source.height()) / height;
    const std::span<const coil::Pixel> pixels = source.pixels();
    const std::span<coil::Pixel> out = result.pixels();
    for (std::uint32_t y = 0; y < height; ++y) {
        const double top = y * stepY;
        const double bottom = top + stepY;
        const auto firstRow = static_cast<std::uint32_t>(top);
        const auto lastRow =
            std::min(static_cast<std::uint32_t>(std::ceil(bottom)), source.height());
        for (std::uint32_t x = 0; x < width; ++x) {
            const double left = x * stepX;
            const double right = left + stepX;
            const auto firstColumn = static_cast<std::uint32_t>(left);
            const auto lastColumn =
                std::min(static_cast<std::uint32_t>(std::ceil(right)), source.width());
            Sum sum;
            for (std::uint32_t row = firstRow; row < lastRow; ++row) {
                const double rowWeight = overlap(top, bottom, row);
                for (std::uint32_t column = firstColumn; column < lastColumn; ++column) {
                    const std::size_t index =
                        (static_cast<std::size_t>(row) * source.width()) + column;
                    sum.add(*std::next(pixels.begin(), static_cast<std::ptrdiff_t>(index)),
                            rowWeight * overlap(left, right, column));
                }
            }
            *std::next(out.begin(),
                       static_cast<std::ptrdiff_t>((static_cast<std::size_t>(y) * width) + x)) =
                sum.average();
        }
    }
    return result;
}

ContentIcons::ContentIcons(coil::Image texture, coil::Image fbx, float side)
    : m_texture{std::move(texture)}
    , m_fbx{std::move(fbx)}
    , m_side{side} {}

Expected<void> ContentIcons::use(coil::render::RenderBackend& renderer, float scale) {
    const float pixels = std::ceil(m_side * scale);
    const auto side = std::isfinite(pixels) && pixels > 0.0F ? static_cast<std::uint32_t>(pixels)
                                                             : std::uint32_t{0};
    const coil::render::SurfaceSize size{.width = side, .height = side};
    auto found = std::ranges::find(m_surfaces, &renderer, &Surfaces::renderer);
    if (found == m_surfaces.end()) {
        m_surfaces.push_back(Surfaces{.renderer = &renderer});
        found = std::prev(m_surfaces.end());
    }
    m_active = &renderer;
    if (size == found->size && found->texture && found->fbx) {
        return {};
    }
    if (Expected<void> made = remake(renderer, found->texture, m_texture, size); !made) {
        return made;
    }
    if (Expected<void> made = remake(renderer, found->fbx, m_fbx, size); !made) {
        return made;
    }
    found->size = size;
    return {};
}

std::optional<coil::render::SurfaceId> ContentIcons::surface(ContentKind kind) const noexcept {
    const auto found = std::ranges::find(m_surfaces, m_active, &Surfaces::renderer);
    if (m_active == nullptr || found == m_surfaces.end()) {
        return std::nullopt;
    }
    return kind == ContentKind::Texture ? found->texture : found->fbx;
}

Expected<void> ContentIcons::release(coil::render::RenderBackend& renderer) {
    const auto found = std::ranges::find(m_surfaces, &renderer, &Surfaces::renderer);
    if (found == m_surfaces.end()) {
        return {};
    }
    Expected<void> destroyed = destroy(*found);
    m_surfaces.erase(found);
    if (m_active == &renderer) {
        m_active = nullptr;
    }
    return destroyed;
}

Expected<void> ContentIcons::release() {
    Expected<void> result;
    for (Surfaces& surfaces : m_surfaces) {
        if (Expected<void> destroyed = destroy(surfaces); !destroyed && result) {
            result = std::move(destroyed);
        }
    }
    m_surfaces.clear();
    m_active = nullptr;
    return result;
}

Expected<void> ContentIcons::destroy(Surfaces& surfaces) {
    Expected<void> result;
    for (std::optional<coil::render::SurfaceId>* surface : {&surfaces.texture, &surfaces.fbx}) {
        if (surface->has_value()) {
            Expected<void> destroyed = surfaces.renderer->destroySurface(**surface);
            surface->reset();
            if (!destroyed && result) {
                result = std::move(destroyed);
            }
        }
    }
    return result;
}

Expected<void> ContentIcons::remake(coil::render::RenderBackend& renderer,
                                    std::optional<coil::render::SurfaceId>& surface,
                                    const coil::Image& source, coil::render::SurfaceSize size) {
    if (!surface) {
        const Expected<coil::render::SurfaceId> made = renderer.createSurface(size);
        if (!made) {
            return std::unexpected{made.error()};
        }
        surface = *made;
    } else if (Expected<void> resized = renderer.resizeSurface(*surface, size); !resized) {
        return resized;
    }
    if (size.isEmpty()) {
        return {};
    }
    return renderer.writeSurface(*surface, resampled(source, size.width, size.height));
}

} // namespace viewport_demo
