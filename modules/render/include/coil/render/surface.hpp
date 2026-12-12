#pragma once

#include <cstdint>

namespace coil::render {

/// Identifies a GPU surface of a renderer (ADR-0009, ADR-0020 slice 5): an offscreen image the
/// application draws into, shown in a frame by DrawSurface. Unique per renderer; never reused.
struct SurfaceId {
    std::uint64_t value = 0;

    friend constexpr bool operator==(SurfaceId, SurfaceId) = default;
};

/// A surface's size in pixels. Either side may be 0 (nothing to show, e.g. a collapsed viewport).
struct SurfaceSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    [[nodiscard]] constexpr bool isEmpty() const noexcept { return width == 0 || height == 0; }

    friend constexpr bool operator==(SurfaceSize, SurfaceSize) = default;
};

} // namespace coil::render
