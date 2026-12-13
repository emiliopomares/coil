#pragma once

#include "timeline.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/surface.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace video_editor {

/// Reads the picture in a file: the app's way to open what the user drops (PNG files in the
/// shipped app, a fake in tests).
using ImageLoader = std::function<coil::foundation::Expected<coil::Image>(const std::string& path)>;

/// How long a picture dropped on the timeline lasts, in seconds.
inline constexpr double kStillLength = 5.0;

/// A picture imported into the editor. Kept fitted to the preview's size, so showing it is a copy.
struct Still {
    std::string name;                           ///< The file's name, without its folder.
    coil::Image frame;                          ///< Fitted, opaque.
    std::array<coil::render::Color, 2> palette; ///< Its left and right halves' average colours.
};

/// The pictures imported so far, each under the id its clips refer to.
class MediaBin {
public:
    /// Keeps `image` fitted into `size`, named `name`; returns its id (never 0).
    StillId add(std::string name, const coil::Image& image, coil::render::SurfaceSize size);

    /// The still with `id`, or nullptr.
    [[nodiscard]] const Still* find(StillId id) const noexcept;

private:
    std::vector<std::pair<StillId, Still>> m_stills;
    std::uint32_t m_nextId = 1;
};

/// `image` scaled to fit inside `width` x `height` with its proportions kept, centred, over opaque
/// black. Each pixel averages the source pixels it covers, weighted by their alpha.
[[nodiscard]] coil::Image fitted(const coil::Image& image, std::uint32_t width,
                                 std::uint32_t height);

/// The average colours of `image`'s left and right halves, weighted by alpha.
[[nodiscard]] std::array<coil::render::Color, 2> paletteOf(const coil::Image& image);

/// Whether `path` names a PNG file by its extension (any case).
[[nodiscard]] bool isPng(std::string_view path);

/// The last part of `path`, after its final '/' or '\\'.
[[nodiscard]] std::string_view fileNameOf(std::string_view path);

/// What a clip is called: its picture's file name for a still, else its footage's title.
[[nodiscard]] std::string_view titleOf(const Clip& clip, const MediaBin& media) noexcept;

/// A clip's two colours on the timeline: its picture's for a still, else its footage's.
[[nodiscard]] std::array<coil::render::Color, 2> paletteOf(const Clip& clip,
                                                           const MediaBin& media) noexcept;

} // namespace video_editor
