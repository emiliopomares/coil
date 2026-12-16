#include "node_layout.hpp"

#include "material_graph.hpp"

#include <coil/foundation/geometry.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace material_editor {

namespace {

using coil::foundation::Point;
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

Size nodeSize(NodeKind kind, bool preview) noexcept {
    const float fields = kHeaderHeight + rows(portRows(kind) + fieldCount(kind));
    return Size{.width = kNodeWidth,
                .height = fields + 8.0F + (preview ? kPreviewSide + kNodePadding : 0.0F)};
}

Rect nodeRect(const Node& node, bool preview) noexcept {
    return Rect{.origin = node.position, .size = nodeSize(node.kind, preview)};
}

Point inletPoint(const Node& node, std::size_t index) noexcept {
    return Point{.x = node.position.x,
                 .y = node.position.y + kHeaderHeight + rows(index) + (kRowHeight / 2.0F)};
}

Point outletPoint(const Node& node) noexcept {
    return Point{.x = node.position.x + kNodeWidth,
                 .y = node.position.y + kHeaderHeight + (kRowHeight / 2.0F)};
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

std::array<Point, 4> wireCurve(Point from, Point to) noexcept {
    const float reach = std::max(40.0F, std::abs(to.x - from.x) * 0.5F);
    return {from, Point{.x = from.x + reach, .y = from.y}, Point{.x = to.x - reach, .y = to.y}, to};
}

std::optional<Rect> boundsOf(const MaterialGraph& graph, bool preview) noexcept {
    std::optional<Rect> all;
    for (const Node& node : graph.nodes()) {
        const Rect rect = nodeRect(node, preview);
        if (!all) {
            all = rect;
            continue;
        }
        const float left = std::min(all->left(), rect.left());
        const float top = std::min(all->top(), rect.top());
        all = Rect{.origin = {.x = left, .y = top},
                   .size = {.width = std::max(all->right(), rect.right()) - left,
                            .height = std::max(all->bottom(), rect.bottom()) - top}};
    }
    return all;
}

Point CanvasView::toWindow(Point canvas) const noexcept {
    return Point{.x = corner.x + ((canvas.x - scroll.x) * zoom),
                 .y = corner.y + ((canvas.y - scroll.y) * zoom)};
}

Rect CanvasView::toWindow(Rect canvas) const noexcept {
    return Rect{.origin = toWindow(canvas.origin),
                .size = {.width = canvas.size.width * zoom, .height = canvas.size.height * zoom}};
}

Point CanvasView::toCanvas(Point window) const noexcept {
    return Point{.x = ((window.x - corner.x) / zoom) + scroll.x,
                 .y = ((window.y - corner.y) / zoom) + scroll.y};
}

} // namespace material_editor
