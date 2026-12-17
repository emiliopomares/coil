#pragma once

#include "material_graph.hpp"

#include <coil/foundation/geometry.hpp>

#include <cstddef>

namespace material_editor {

/// Node geometry in canvas units: DIPs at 100 % zoom. Top to bottom: the header, a row per port
/// (inlets on the left edge, the outlet on the right), a row per setting (for Image nodes, the
/// file button), and the preview.
inline constexpr float kNodeWidth = 168.0F;
inline constexpr float kHeaderHeight = 26.0F;
inline constexpr float kRowHeight = 22.0F;
inline constexpr float kNodePadding = 12.0F;
inline constexpr float kPreviewSide = kNodeWidth - (2.0F * kNodePadding);

/// Under everything else in a node.
inline constexpr float kBottomPadding = 8.0F;

/// The height of what is under a node kind's ports: its settings, and its preview if it has one.
[[nodiscard]] float bodyHeight(NodeKind kind, bool preview) noexcept;

/// A node kind's size, with or without its preview.
[[nodiscard]] coil::foundation::Size nodeSize(NodeKind kind, bool preview) noexcept;

/// Setting `index`'s slider; for an Image node, 0 is its file button.
[[nodiscard]] coil::foundation::Rect fieldRect(const Node& node, std::size_t index) noexcept;
/// How many fieldRects a kind has.
[[nodiscard]] std::size_t fieldCount(NodeKind kind) noexcept;

[[nodiscard]] coil::foundation::Rect previewRect(const Node& node) noexcept;

} // namespace material_editor
