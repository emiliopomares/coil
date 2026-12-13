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

ContentIcons::ContentIcons(coil::render::RenderBackend& renderer, coil::Image texture,
                           coil::Image fbx, float side)
    : m_renderer{&renderer}
    , m_texture{.source = std::move(texture), .surface = std::nullopt}
    , m_fbx{.source = std::move(fbx), .surface = std::nullopt}
    , m_side{side} {}

Expected<void> ContentIcons::update(float scale) {
    const float pixels = std::ceil(m_side * scale);
    const auto side = std::isfinite(pixels) && pixels > 0.0F ? static_cast<std::uint32_t>(pixels)
                                                             : std::uint32_t{0};
    const coil::render::SurfaceSize size{.width = side, .height = side};
    if (size == m_size && m_texture.surface && m_fbx.surface) {
        return {};
    }
    if (Expected<void> made = remake(m_texture, size); !made) {
        return made;
    }
    if (Expected<void> made = remake(m_fbx, size); !made) {
        return made;
    }
    m_size = size;
    return {};
}

std::optional<coil::render::SurfaceId> ContentIcons::surface(ContentKind kind) const noexcept {
    return kind == ContentKind::Texture ? m_texture.surface : m_fbx.surface;
}

Expected<void> ContentIcons::release() {
    Expected<void> result;
    for (Icon* icon : {&m_texture, &m_fbx}) {
        if (icon->surface) {
            Expected<void> destroyed = m_renderer->destroySurface(*icon->surface);
            icon->surface.reset();
            if (!destroyed && result) {
                result = std::move(destroyed);
            }
        }
    }
    return result;
}

Expected<void> ContentIcons::remake(Icon& icon, coil::render::SurfaceSize size) {
    if (!icon.surface) {
        const Expected<coil::render::SurfaceId> made = m_renderer->createSurface(size);
        if (!made) {
            return std::unexpected{made.error()};
        }
        icon.surface = *made;
    } else if (Expected<void> resized = m_renderer->resizeSurface(*icon.surface, size); !resized) {
        return resized;
    }
    if (size.isEmpty()) {
        return {};
    }
    return m_renderer->writeSurface(*icon.surface, resampled(icon.source, size.width, size.height));
}

} // namespace viewport_demo
