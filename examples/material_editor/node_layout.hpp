#pragma once

#include "material_graph.hpp"

#include <coil/foundation/geometry.hpp>

#include <array>
#include <cstddef>
#include <optional>

namespace material_editor {

/// Node geometry in canvas units: DIPs at 100 % zoom. Top to bottom: the header, a row per port
/// (inlets on the left edge, the outlet on the right), a row per setting (for Image nodes, the
/// file button), and the preview.
inline constexpr float kNodeWidth = 168.0F;
inline constexpr float kHeaderHeight = 26.0F;
inline constexpr float kRowHeight = 22.0F;
inline constexpr float kNodePadding = 12.0F;
inline constexpr float kNodeRadius = 6.0F;
inline constexpr float kPreviewSide = kNodeWidth - (2.0F * kNodePadding);
inline constexpr float kPortRadius = 6.0F;

/// A node kind's size, with or without its preview.
[[nodiscard]] coil::foundation::Size nodeSize(NodeKind kind, bool preview) noexcept;
[[nodiscard]] coil::foundation::Rect nodeRect(const Node& node, bool preview) noexcept;

/// The centres of inlet `index` and of the outlet.
[[nodiscard]] coil::foundation::Point inletPoint(const Node& node, std::size_t index) noexcept;
[[nodiscard]] coil::foundation::Point outletPoint(const Node& node) noexcept;

/// Setting `index`'s slider; for an Image node, 0 is its file button.
[[nodiscard]] coil::foundation::Rect fieldRect(const Node& node, std::size_t index) noexcept;
/// How many fieldRects a kind has.
[[nodiscard]] std::size_t fieldCount(NodeKind kind) noexcept;

[[nodiscard]] coil::foundation::Rect previewRect(const Node& node) noexcept;

/// A wire from an outlet to an inlet: the control points of a cubic bezier that leaves to the
/// right and arrives from the left. The handles reach half the horizontal distance, and at least
/// 40 units.
[[nodiscard]] std::array<coil::foundation::Point, 4> wireCurve(coil::foundation::Point from,
                                                               coil::foundation::Point to) noexcept;

/// The smallest rectangle around every node of `graph`; none if it is empty.
[[nodiscard]] std::optional<coil::foundation::Rect> boundsOf(const MaterialGraph& graph,
                                                             bool preview) noexcept;

/// How canvas units map to the window: `corner` (window DIPs) shows the canvas point `scroll`, and
/// one unit is `zoom` DIPs.
struct CanvasView {
    coil::foundation::Point corner;
    coil::foundation::Point scroll;
    float zoom = 1.0F;

    [[nodiscard]] coil::foundation::Point toWindow(coil::foundation::Point canvas) const noexcept;
    [[nodiscard]] coil::foundation::Rect toWindow(coil::foundation::Rect canvas) const noexcept;
    [[nodiscard]] coil::foundation::Point toCanvas(coil::foundation::Point window) const noexcept;
};

} // namespace material_editor
