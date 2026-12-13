#include "media.hpp"

#include "footage.hpp"
#include "timeline.hpp"

#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/surface.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace video_editor {

namespace {

/// Alpha-weighted colour sums of some pixels.
struct Sum {
    std::uint64_t r = 0;
    std::uint64_t g = 0;
    std::uint64_t b = 0;
    std::uint64_t a = 0;
    std::uint64_t count = 0;

    void add(coil::Pixel pixel) noexcept {
        r += std::uint64_t{pixel.r} * pixel.a;
        g += std::uint64_t{pixel.g} * pixel.a;
        b += std::uint64_t{pixel.b} * pixel.a;
        a += pixel.a;
        ++count;
    }
};

/// The pixel at (x, y) of `image`, which must hold it.
coil::Pixel at(const coil::Image& image, std::uint32_t x, std::uint32_t y) noexcept {
    const std::size_t index = (std::size_t{y} * image.width()) + x;
    return *std::next(image.pixels().begin(), static_cast<std::ptrdiff_t>(index));
}

/// The sum of the pixels of `image` in columns [x0, x1) and rows [y0, y1).
Sum sumOf(const coil::Image& image, std::uint32_t x0, std::uint32_t x1, std::uint32_t y0,
          std::uint32_t y1) noexcept {
    Sum sum;
    for (std::uint32_t y = y0; y < y1; ++y) {
        for (std::uint32_t x = x0; x < x1; ++x) {
            sum.add(at(image, x, y));
        }
    }
    return sum;
}

/// The source rows (or columns) [begin, end) that destination row `i` of `count` covers in a
/// source of `size`: at least one.
std::pair<std::uint32_t, std::uint32_t> span(std::uint32_t i, std::uint32_t count,
                                             std::uint32_t size) noexcept {
    const auto begin = static_cast<std::uint32_t>(std::uint64_t{i} * size / count);
    const auto end = static_cast<std::uint32_t>(std::uint64_t{i + 1} * size / count);
    return {begin, std::max(end, begin + 1)};
}

/// The sum's colour over black, as an opaque pixel.
coil::Pixel overBlack(const Sum& sum) noexcept {
    if (sum.count == 0) {
        return coil::Pixel{.r = 0, .g = 0, .b = 0, .a = 255};
    }
    const std::uint64_t scale = sum.count * 255;
    return coil::Pixel{.r = static_cast<std::uint8_t>(sum.r / scale),
                       .g = static_cast<std::uint8_t>(sum.g / scale),
                       .b = static_cast<std::uint8_t>(sum.b / scale),
                       .a = 255};
}

/// The sum's average colour, ignoring transparency; black when it holds nothing opaque.
coil::render::Color averageOf(const Sum& sum) noexcept {
    if (sum.a == 0) {
        return coil::render::Color{.r = 0, .g = 0, .b = 0, .a = 1};
    }
    const auto weight = static_cast<float>(sum.a) * 255.0F;
    return coil::render::Color{.r = static_cast<float>(sum.r) / weight,
                               .g = static_cast<float>(sum.g) / weight,
                               .b = static_cast<float>(sum.b) / weight,
                               .a = 1.0F};
}

} // namespace

StillId MediaBin::add(std::string name, const coil::Image& image, coil::render::SurfaceSize size) {
    const StillId id{.value = m_nextId++};
    m_stills.emplace_back(id, Still{.name = std::move(name),
                                    .frame = fitted(image, size.width, size.height),
                                    .palette = paletteOf(image)});
    return id;
}

const Still* MediaBin::find(StillId id) const noexcept {
    const auto found = std::ranges::find(m_stills, id, &std::pair<StillId, Still>::first);
    return found == m_stills.end() ? nullptr : &found->second;
}

coil::Image fitted(const coil::Image& image, std::uint32_t width, std::uint32_t height) {
    coil::Image out{width, height};
    std::ranges::fill(out.pixels(), coil::Pixel{.r = 0, .g = 0, .b = 0, .a = 255});
    if (image.width() == 0 || image.height() == 0 || width == 0 || height == 0) {
        return out;
    }
    const double scale = std::min(static_cast<double>(width) / image.width(),
                                  static_cast<double>(height) / image.height());
    const auto fitWidth = std::clamp<std::uint32_t>(
        static_cast<std::uint32_t>(std::lround(image.width() * scale)), 1, width);
    const auto fitHeight = std::clamp<std::uint32_t>(
        static_cast<std::uint32_t>(std::lround(image.height() * scale)), 1, height);
    const std::uint32_t left = (width - fitWidth) / 2;
    const std::uint32_t top = (height - fitHeight) / 2;
    for (std::uint32_t y = 0; y < fitHeight; ++y) {
        const auto [y0, y1] = span(y, fitHeight, image.height());
        auto row = std::next(out.pixels().begin(),
                             static_cast<std::ptrdiff_t>((std::size_t{top + y} * width) + left));
        for (std::uint32_t x = 0; x < fitWidth; ++x) {
            const auto [x0, x1] = span(x, fitWidth, image.width());
            *row++ = overBlack(sumOf(image, x0, x1, y0, y1));
        }
    }
    return out;
}

std::array<coil::render::Color, 2> paletteOf(const coil::Image& image) {
    const std::uint32_t half = image.width() / 2;
    return {averageOf(sumOf(image, 0, half, 0, image.height())),
            averageOf(sumOf(image, half, image.width(), 0, image.height()))};
}

bool isPng(std::string_view path) {
    constexpr std::string_view kExtension = ".png";
    if (path.size() <= kExtension.size()) {
        return false;
    }
    return std::ranges::equal(
        path.substr(path.size() - kExtension.size()), kExtension,
        [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
}

std::string_view fileNameOf(std::string_view path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string_view titleOf(const Clip& clip, const MediaBin& media) noexcept {
    if (const Still* still = media.find(clip.still)) {
        return still->name;
    }
    return titleOf(clip.footage);
}

std::array<coil::render::Color, 2> paletteOf(const Clip& clip, const MediaBin& media) noexcept {
    if (const Still* still = media.find(clip.still)) {
        return still->palette;
    }
    return paletteOf(clip.footage);
}

} // namespace video_editor
