#pragma once

#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace video_editor {

/// The demo's footage: procedurally drawn, so the example needs no media files or decoders, and
/// Still for a picture the user imported (its pixels live in the editor's MediaBin).
enum class Footage : std::uint8_t {
    Sunset,    ///< A sun sinking into the sea under a purple-orange sky.
    Ocean,     ///< Rolling waves under a pale sky.
    Forest,    ///< Pines on a hill, light shafts drifting through.
    Neon,      ///< A night city of glowing bars sliding past.
    Voiceover, ///< Audio only: its waveform.
    Music,     ///< Audio only: its waveform.
    Still,     ///< An imported picture: the same frame throughout.
};

/// The procedural footage.
inline constexpr std::array<Footage, 6> kAllFootage{Footage::Sunset,    Footage::Ocean,
                                                    Footage::Forest,    Footage::Neon,
                                                    Footage::Voiceover, Footage::Music};

/// "Sunset", "Ocean", ...
[[nodiscard]] std::string_view titleOf(Footage footage) noexcept;

/// Whether `footage` has pictures (else it is audio).
[[nodiscard]] bool isVideo(Footage footage) noexcept;

/// Two colours that sum the footage up, for its clips on the timeline (left to right).
[[nodiscard]] std::array<coil::render::Color, 2> paletteOf(Footage footage) noexcept;

/// Frame `seconds` into `footage`, `width` x `height` pixels, opaque. The same arguments always
/// give the same pixels. Audio footage and Still (drawn from its picture instead) give black.
[[nodiscard]] coil::Image renderFootage(Footage footage, double seconds, std::uint32_t width,
                                        std::uint32_t height);

/// The loudness of audio `footage` in `count` equal slices of `seconds` from its start, each in
/// [0, 1]; video footage gives zeros. Deterministic.
[[nodiscard]] std::vector<float> loudness(Footage footage, double seconds, std::size_t count);

} // namespace video_editor
