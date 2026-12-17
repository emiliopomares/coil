#include "node_layout.hpp"

#include "material_graph.hpp"

#include <coil/foundation/geometry.hpp>

#include <algorithm>
#include <cstddef>

namespace material_editor {

namespace {

using coil::foundation::Rect;
using coil::foundation::Size;

[[nodiscard]] std::size_t portRows(NodeKind kind) noexcept {
    const NodeSpec spec = nodeSpec(kind);
    return std::max<std::size_t>(spec.inlets.size(), spec.outlet ? 1 : 0);
}

[[nodiscard]] float rows(std::size_t count) noexcept {
    return static_cast<float>(count) * kRowHeight;
}

} // namespace

std::size_t fieldCount(NodeKind kind) noexcept {
    return kind == NodeKind::Image ? 1 : nodeSpec(kind).params.size();
}

float bodyHeight(NodeKind kind, bool preview) noexcept {
    return rows(fieldCount(kind)) + (preview ? kPreviewSide + kNodePadding : 0.0F);
}

Size nodeSize(NodeKind kind, bool preview) noexcept {
    return Size{.width = kNodeWidth,
                .height = kHeaderHeight + rows(portRows(kind)) + bodyHeight(kind, preview) +
                          kBottomPadding};
}

Rect fieldRect(const Node& node, std::size_t index) noexcept {
    return Rect{
        .origin = {.x = node.position.x + kNodePadding,
                   .y = node.position.y + kHeaderHeight + rows(portRows(node.kind) + index) + 2.0F},
        .size = {.width = kPreviewSide, .height = kRowHeight - 4.0F}};
}

Rect previewRect(const Node& node) noexcept {
    return Rect{.origin = {.x = node.position.x + kNodePadding,
                           .y = node.position.y + nodeSize(node.kind, false).height},
                .size = {.width = kPreviewSide, .height = kPreviewSide}};
}

} // namespace material_editor
