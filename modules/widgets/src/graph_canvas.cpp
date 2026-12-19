#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/graph_canvas.hpp>
#include <coil/widgets/text_cache.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

using core::Reply;
using foundation::Point;
using foundation::Rect;
using foundation::Size;
using render::Color;
using render::CornerRadii;

/// How far from a port's centre a press still counts as on it, in window DIPs.
constexpr float kPortReach = 10.0F;
/// A wheel step multiplies the zoom by this.
constexpr float kZoomPerStep = 1.1F;
/// A secondary drag this long (window DIPs) pans instead of asking for a menu.
constexpr float kPanThreshold = 4.0F;
/// How opaque the ghost is.
constexpr float kGhostAlpha = 0.45F;
/// Texts smaller than this (window DIPs) are not drawn.
constexpr float kLeastReadable = 5.0F;

[[nodiscard]] bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() && point.x < rect.right() &&
           point.y < rect.bottom();
}

[[nodiscard]] bool touches(Rect a, Rect b) noexcept {
    return a.left() < b.right() && b.left() < a.right() && a.top() < b.bottom() &&
           b.top() < a.bottom();
}

[[nodiscard]] bool holds(Rect outer, Rect inner) noexcept {
    return inner.left() >= outer.left() && inner.top() >= outer.top() &&
           inner.right() <= outer.right() && inner.bottom() <= outer.bottom();
}

[[nodiscard]] Rect spanning(Point a, Point b) noexcept {
    return Rect{.origin = {.x = std::min(a.x, b.x), .y = std::min(a.y, b.y)},
                .size = {.width = std::abs(a.x - b.x), .height = std::abs(a.y - b.y)}};
}

[[nodiscard]] Rect united(Rect a, Rect b) noexcept {
    const float left = std::min(a.left(), b.left());
    const float top = std::min(a.top(), b.top());
    return Rect{.origin = {.x = left, .y = top},
                .size = {.width = std::max(a.right(), b.right()) - left,
                         .height = std::max(a.bottom(), b.bottom()) - top}};
}

[[nodiscard]] Point middleOf(Rect rect) noexcept {
    return Point{.x = rect.left() + (rect.size.width / 2.0F),
                 .y = rect.top() + (rect.size.height / 2.0F)};
}

[[nodiscard]] Color faded(Color color, bool isFaded) noexcept {
    if (isFaded) {
        color.a *= kGhostAlpha;
    }
    return color;
}

} // namespace

Point GraphView::toWindow(Point canvas) const noexcept {
    return Point{.x = corner.x + ((canvas.x - scroll.x) * zoom),
                 .y = corner.y + ((canvas.y - scroll.y) * zoom)};
}

Rect GraphView::toWindow(Rect canvas) const noexcept {
    return Rect{.origin = toWindow(canvas.origin),
                .size = {.width = canvas.size.width * zoom, .height = canvas.size.height * zoom}};
}

Point GraphView::toCanvas(Point window) const noexcept {
    return Point{.x = ((window.x - corner.x) / zoom) + scroll.x,
                 .y = ((window.y - corner.y) / zoom) + scroll.y};
}

namespace {

[[nodiscard]] GraphPinSide resolvedSide(GraphPinSide side, bool isOutlet) noexcept {
    if (side != GraphPinSide::Auto) {
        return side;
    }
    return isOutlet ? GraphPinSide::Right : GraphPinSide::Left;
}

[[nodiscard]] Point sideOffset(GraphPinSide side, float reach) noexcept {
    switch (side) {
    case GraphPinSide::Left: return {.x = -reach, .y = 0.0F};
    case GraphPinSide::Right: return {.x = reach, .y = 0.0F};
    case GraphPinSide::Top: return {.x = 0.0F, .y = -reach};
    case GraphPinSide::Bottom: return {.x = 0.0F, .y = reach};
    case GraphPinSide::Auto: return {.x = reach, .y = 0.0F};
    }
    return {.x = reach, .y = 0.0F};
}

} // namespace

std::array<Point, 4> wireCurve(Point from, Point to) noexcept {
    return wireCurve(from, to, GraphPinSide::Right, GraphPinSide::Left);
}

std::array<Point, 4> wireCurve(Point from, Point to, GraphPinSide fromSide,
                               GraphPinSide toSide) noexcept {
    const bool vertical = (fromSide == GraphPinSide::Top || fromSide == GraphPinSide::Bottom) &&
                          (toSide == GraphPinSide::Top || toSide == GraphPinSide::Bottom);
    const float span = vertical ? std::abs(to.y - from.y) : std::abs(to.x - from.x);
    const float reach = std::max(40.0F, span * 0.5F);
    const Point d1 = sideOffset(fromSide, reach);
    const Point d2 = sideOffset(toSide, reach);
    return {from, Point{.x = from.x + d1.x, .y = from.y + d1.y},
            Point{.x = to.x + d2.x, .y = to.y + d2.y}, to};
}

GraphCanvas::GraphCanvas(core::UiContext& context, const render::TextShaper& shaper,
                         GraphCanvasStyle style)
    : Widget(context)
    , m_shaper(&shaper)
    , m_style(style) {}

void GraphCanvas::setGraph(Graph graph) {
    m_graph = std::move(graph);
    m_places.clear();
    for (std::size_t place = 0; place < m_graph.nodes.size(); ++place) {
        m_places.emplace(m_graph.nodes.at(place).id, place);
    }
    std::erase_if(m_graph.links, [this](const GraphLink& link) {
        return !link.outlet.isOutlet || link.inlet.isOutlet || pinOf(link.outlet) == nullptr ||
               pinOf(link.inlet) == nullptr;
    });
    m_wired.clear();
    for (const GraphLink& link : m_graph.links) {
        m_wired.insert(link.outlet);
        m_wired.insert(link.inlet);
    }
    invalidate();
    if (std::erase_if(m_selection, [this](GraphNodeId id) { return find(id) == nullptr; }) > 0) {
        viewMoved();
        selectionChanged();
    }
}

const GraphNode* GraphCanvas::find(GraphNodeId id) const {
    const auto place = m_places.find(id);
    return place != m_places.end() ? &m_graph.nodes.at(place->second) : nullptr;
}

const GraphPin* GraphCanvas::pinOf(GraphPort port) const {
    const GraphNode* const node = find(port.node);
    if (node == nullptr) {
        return nullptr;
    }
    const std::vector<GraphPin>& pins = port.isOutlet ? node->outlets : node->inlets;
    return port.index < pins.size() ? &pins.at(port.index) : nullptr;
}

void GraphCanvas::viewMoved() {
    invalidate();
    viewChanged();
}

// ---- Selection ----

bool GraphCanvas::isSelected(GraphNodeId id) const {
    return std::ranges::binary_search(m_selection, id);
}

bool GraphCanvas::takeSelection(std::vector<GraphNodeId> nodes) {
    std::erase_if(nodes, [this](GraphNodeId id) { return find(id) == nullptr; });
    std::ranges::sort(nodes);
    const auto repeated = std::ranges::unique(nodes);
    nodes.erase(repeated.begin(), repeated.end());
    if (nodes == m_selection) {
        return false;
    }
    m_selection = std::move(nodes);
    viewMoved();
    return true;
}

void GraphCanvas::select(std::vector<GraphNodeId> nodes) {
    if (takeSelection(std::move(nodes))) {
        selectionChanged();
    }
}

void GraphCanvas::selectAll() {
    std::vector<GraphNodeId> all;
    std::ranges::transform(m_graph.nodes, std::back_inserter(all), &GraphNode::id);
    select(std::move(all));
}

void GraphCanvas::clearSelection() {
    select({});
}

// ---- The view ----

GraphView GraphCanvas::view() const noexcept {
    return GraphView{.corner = contentBounds().origin, .scroll = m_scroll, .zoom = m_zoom};
}

Point GraphCanvas::middle() const noexcept {
    return view().toCanvas(middleOf(contentBounds()));
}

void GraphCanvas::setScrollOffset(Point offset) {
    if (offset != m_scroll) {
        m_scroll = offset;
        viewMoved();
    }
}

void GraphCanvas::centreOn(Point canvas) {
    const Size size = contentBounds().size;
    setScrollOffset(Point{.x = canvas.x - (size.width / 2.0F / m_zoom),
                          .y = canvas.y - (size.height / 2.0F / m_zoom)});
}

void GraphCanvas::setZoom(float zoom) {
    const Point kept = middle();
    m_zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
    centreOn(kept);
    viewMoved();
}

void GraphCanvas::frameAll() {
    const std::optional<Rect> all = graphBounds();
    const Size size = contentBounds().size;
    if (!all || size.width <= 0.0F || size.height <= 0.0F) {
        return;
    }
    constexpr float kMargin = 40.0F;
    m_zoom = std::clamp(std::min(size.width / (all->size.width + (2.0F * kMargin)),
                                 size.height / (all->size.height + (2.0F * kMargin))),
                        kMinZoom, 1.0F);
    centreOn(middleOf(*all));
    viewMoved();
}

void GraphCanvas::setShowsMinimap(bool shown) {
    if (shown != m_showMinimap) {
        m_showMinimap = shown;
        viewMoved();
    }
}

std::vector<GraphNodeId> GraphCanvas::visibleNodes() const {
    std::vector<GraphNodeId> seen;
    const GraphView now = view();
    for (const GraphNode& node : m_graph.nodes) {
        if (touches(now.toWindow(rectOf(node)), contentBounds())) {
            seen.push_back(node.id);
        }
    }
    return seen;
}

std::optional<Rect> GraphCanvas::graphBounds() const {
    std::optional<Rect> all;
    for (const GraphNode& node : m_graph.nodes) {
        const Rect rect = rectOf(node);
        all = all ? united(*all, rect) : rect;
    }
    return all;
}

std::optional<Rect> GraphCanvas::minimapBounds() const {
    if (!m_showMinimap) {
        return std::nullopt;
    }
    const Rect area = contentBounds();
    const std::optional<Rect> all = graphBounds();
    if (!all || holds(area, view().toWindow(*all))) {
        return std::nullopt;
    }
    const Size size = m_style.minimapSize;
    return Rect{.origin = {.x = area.right() - size.width - m_style.minimapMargin,
                           .y = area.bottom() - size.height - m_style.minimapMargin},
                .size = size};
}

GraphView GraphCanvas::minimapMap() const {
    const Rect box = minimapBounds().value_or(Rect{});
    const Size size = contentBounds().size;
    const Rect seen{.origin = m_scroll,
                    .size = {.width = size.width / m_zoom, .height = size.height / m_zoom}};
    const Rect mapped = united(graphBounds().value_or(seen), seen);
    const float scale = std::min(box.size.width / std::max(mapped.size.width, 1.0F),
                                 box.size.height / std::max(mapped.size.height, 1.0F)) *
                        0.92F;
    // The middle of what is mapped goes to the middle of the box.
    return GraphView{.corner = middleOf(box), .scroll = middleOf(mapped), .zoom = scale};
}

std::optional<Rect> GraphCanvas::minimapViewBounds() const {
    if (!minimapBounds()) {
        return std::nullopt;
    }
    const Size size = contentBounds().size;
    return minimapMap().toWindow(
        Rect{.origin = m_scroll,
             .size = {.width = size.width / m_zoom, .height = size.height / m_zoom}});
}

std::optional<Rect> GraphCanvas::marqueeBounds() const {
    if (const auto* marquee = std::get_if<Marquee>(&m_gesture)) {
        return view().toWindow(spanning(marquee->anchor, marquee->pointer));
    }
    return std::nullopt;
}

// ---- What is where ----

Size GraphCanvas::nodeSize(const GraphNode& node) const noexcept {
    std::size_t leftCount = 0;
    std::size_t rightCount = 0;
    for (const GraphPin& pin : node.inlets) {
        const GraphPinSide s = resolvedSide(pin.side, false);
        if (s == GraphPinSide::Left) ++leftCount;
        else if (s == GraphPinSide::Right) ++rightCount;
    }
    for (const GraphPin& pin : node.outlets) {
        const GraphPinSide s = resolvedSide(pin.side, true);
        if (s == GraphPinSide::Left) ++leftCount;
        else if (s == GraphPinSide::Right) ++rightCount;
    }
    const auto rows = static_cast<float>(std::max(leftCount, rightCount));
    return Size{.width = node.width,
                .height = m_style.headerHeight + (rows * m_style.rowHeight) + node.bodyHeight +
                          m_style.bottomPadding};
}

Rect GraphCanvas::rectOf(const GraphNode& node) const noexcept {
    return Rect{.origin = node.position, .size = nodeSize(node)};
}

Rect GraphCanvas::bodyOf(const GraphNode& node) const noexcept {
    const Rect all = rectOf(node);
    return Rect{
        .origin = {.x = all.left(), .y = all.bottom() - m_style.bottomPadding - node.bodyHeight},
        .size = {.width = all.size.width, .height = node.bodyHeight}};
}

Point GraphCanvas::pointOf(const GraphNode& node, GraphPort port) const noexcept {
    const std::vector<GraphPin>& ownPins = port.isOutlet ? node.outlets : node.inlets;
    const GraphPinSide side =
        port.index < ownPins.size() ? resolvedSide(ownPins.at(port.index).side, port.isOutlet)
                                    : (port.isOutlet ? GraphPinSide::Right : GraphPinSide::Left);

    // Count how many pins share this edge and find this port's slot index among them.
    std::size_t slot = 0;
    std::size_t total = 0;
    for (std::size_t i = 0; i < node.inlets.size(); ++i) {
        if (resolvedSide(node.inlets.at(i).side, false) == side) {
            if (!port.isOutlet && i == port.index) slot = total;
            ++total;
        }
    }
    for (std::size_t i = 0; i < node.outlets.size(); ++i) {
        if (resolvedSide(node.outlets.at(i).side, true) == side) {
            if (port.isOutlet && i == port.index) slot = total;
            ++total;
        }
    }

    if (side == GraphPinSide::Top || side == GraphPinSide::Bottom) {
        const float frac = static_cast<float>(slot + 1) / static_cast<float>(total + 1);
        const float y = side == GraphPinSide::Top ? node.position.y
                                                  : node.position.y + nodeSize(node).height;
        return Point{.x = node.position.x + (node.width * frac), .y = y};
    }

    return Point{.x = node.position.x + (side == GraphPinSide::Right ? node.width : 0.0F),
                 .y = node.position.y + m_style.headerHeight +
                      ((static_cast<float>(slot) + 0.5F) * m_style.rowHeight)};
}

std::optional<Rect> GraphCanvas::nodeBounds(GraphNodeId id) const {
    const GraphNode* const node = find(id);
    return node != nullptr ? std::optional{view().toWindow(rectOf(*node))} : std::nullopt;
}

std::optional<Rect> GraphCanvas::bodyBounds(GraphNodeId id) const {
    const GraphNode* const node = find(id);
    return node != nullptr ? std::optional{view().toWindow(bodyOf(*node))} : std::nullopt;
}

std::optional<Point> GraphCanvas::portPoint(GraphPort port) const {
    const GraphNode* const node = find(port.node);
    if (node == nullptr || pinOf(port) == nullptr) {
        return std::nullopt;
    }
    return view().toWindow(pointOf(*node, port));
}

std::optional<GraphNodeId> GraphCanvas::nodeAt(Point window) const {
    const Point at = view().toCanvas(window);
    for (const GraphNode& node : std::views::reverse(m_graph.nodes)) {
        if (contains(rectOf(node), at)) {
            return node.id;
        }
    }
    return std::nullopt;
}

std::optional<GraphPort> GraphCanvas::portAt(Point window) const {
    const GraphView now = view();
    const auto nearOne = [&](const GraphNode& node, bool isOutlet) -> std::optional<GraphPort> {
        const std::size_t count = isOutlet ? node.outlets.size() : node.inlets.size();
        for (std::size_t index = 0; index < count; ++index) {
            const GraphPort port{.node = node.id, .index = index, .isOutlet = isOutlet};
            const Point at = now.toWindow(pointOf(node, port));
            if (std::hypot(at.x - window.x, at.y - window.y) <= kPortReach) {
                return port;
            }
        }
        return std::nullopt;
    };
    for (const GraphNode& node : std::views::reverse(m_graph.nodes)) {
        for (const bool isOutlet : {false, true}) {
            if (const std::optional<GraphPort> port = nearOne(node, isOutlet)) {
                return port;
            }
        }
        if (contains(rectOf(node), now.toCanvas(window))) {
            return std::nullopt; // A node on top hides the ports under it.
        }
    }
    return std::nullopt;
}

bool GraphCanvas::canConnect(GraphPort outlet, GraphPort inlet) const {
    return outlet.node != inlet.node;
}

bool GraphCanvas::mayConnect(GraphPort a, GraphPort b) const {
    return a.isOutlet != b.isOutlet && canConnect(a.isOutlet ? a : b, a.isOutlet ? b : a);
}

void GraphCanvas::setGhost(std::optional<GraphNode> ghost) {
    if (ghost != m_ghost) {
        m_ghost = std::move(ghost);
        invalidate();
    }
}

// ---- Input ----

bool GraphCanvas::openMenu(platform::WindowId /*window*/, Point /*at*/,
                           std::optional<GraphNodeId> /*node*/) {
    return false;
}

bool GraphCanvas::filesDropped(const std::vector<std::string>& /*paths*/, Point /*at*/,
                               std::optional<GraphNodeId> /*node*/) {
    return false;
}

GraphCanvas::BodyPress GraphCanvas::bodyPressed(GraphNodeId /*id*/, Point /*at*/) {
    return BodyPress::Ignored;
}

std::optional<platform::CursorShape> GraphCanvas::bodyCursor(GraphNodeId /*id*/,
                                                             Point /*at*/) const {
    return std::nullopt;
}

Reply GraphCanvas::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        return onDown(*down);
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        if (std::holds_alternative<std::monostate>(m_gesture)) {
            return Reply::unhandled();
        }
        onMove(move->position);
        return Reply::handled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent)) {
        const auto* const panning = std::get_if<Panning>(&m_gesture);
        const platform::PointerButton ends =
            panning != nullptr ? panning->button : platform::PointerButton::Primary;
        if (std::holds_alternative<std::monostate>(m_gesture) || up->button != ends) {
            return Reply::unhandled();
        }
        onMove(up->position);
        onRelease(up->window, up->position);
        return Reply::handled().releasePointer();
    }
    if (const auto* scroll = std::get_if<core::Scroll>(&intent)) {
        onScroll(*scroll);
        return Reply::handled();
    }
    if (const auto* menu = std::get_if<core::OpenContextMenu>(&intent)) {
        return onMenu(*menu);
    }
    if (const auto* drop = std::get_if<core::DropFiles>(&intent)) {
        return filesDropped(drop->paths, view().toCanvas(drop->position), nodeAt(drop->position))
                   ? Reply::handled()
                   : Reply::unhandled();
    }
    return Reply::unhandled();
}

Reply GraphCanvas::onDown(const core::PointerDown& down) {
    using platform::PointerButton;
    if (!std::holds_alternative<std::monostate>(m_gesture)) {
        return Reply::handled(); // One gesture at a time.
    }
    m_skipMenu = false;
    if (down.button == PointerButton::Middle || down.button == PointerButton::Secondary) {
        m_gesture = Panning{.button = down.button, .last = down.position};
        return Reply::handled().capturePointer();
    }
    if (down.button != PointerButton::Primary) {
        return Reply::unhandled();
    }
    return onPress(down.position, down.modifiers.shift);
}

Reply GraphCanvas::onPress(Point window, bool shift) {
    if (const std::optional<Rect> box = minimapBounds(); box && contains(*box, window)) {
        m_gesture = MinimapDrag{.map = minimapMap()};
        onMove(window);
        return Reply::handled().capturePointer();
    }
    if (const std::optional<GraphPort> port = portAt(window)) {
        return pressPort(*port, window);
    }
    if (const std::optional<GraphNodeId> node = nodeAt(window)) {
        if (contains(bodyBounds(*node).value_or(Rect{}), window)) {
            const BodyPress taken = bodyPressed(*node, window);
            if (taken == BodyPress::Dragged) {
                m_gesture = InBody{.node = *node};
                return Reply::handled().capturePointer();
            }
            if (taken == BodyPress::Handled) {
                return Reply::handled();
            }
        }
        return pressNode(*node, window, shift);
    }
    const Point at = view().toCanvas(window);
    m_gesture = Marquee{.anchor = at,
                        .pointer = at,
                        .kept = shift ? m_selection : std::vector<GraphNodeId>{},
                        .pressed = m_selection};
    return Reply::handled().capturePointer();
}

Reply GraphCanvas::pressPort(GraphPort port, Point window) {
    Wiring wiring{.anchor = port, .pointer = window, .target = std::nullopt, .pickedUp = false};
    editBegins();
    if (!port.isOutlet) {
        const auto link = std::ranges::find(m_graph.links, port, &GraphLink::inlet);
        if (link != m_graph.links.end()) {
            // A connected inlet gives up its wire, which then hangs from its outlet.
            wiring.anchor = link->outlet;
            wiring.pickedUp = true;
            disconnect(port);
        }
    }
    m_gesture = wiring;
    invalidate();
    return Reply::handled().capturePointer();
}

Reply GraphCanvas::pressNode(GraphNodeId id, Point window, bool shift) {
    std::vector<GraphNodeId> next = m_selection;
    if (shift && isSelected(id)) {
        std::erase(next, id); // Shift on a selected node only deselects it.
        select(std::move(next));
        return Reply::handled();
    }
    if (shift) {
        next.push_back(id);
    } else if (!isSelected(id)) {
        next = {id};
    }
    select(std::move(next));
    nodePressed(id);
    Moving moving{.grab = view().toCanvas(window), .start = {}};
    moving.start.reserve(m_selection.size());
    for (const GraphNodeId selected : m_selection) {
        if (const GraphNode* const node = find(selected)) {
            moving.start.push_back({.node = selected, .position = node->position});
        }
    }
    m_gesture = std::move(moving);
    editBegins();
    return Reply::handled().capturePointer();
}

void GraphCanvas::dragNodes(const Moving& moving, Point at) {
    const Point by{.x = std::round(at.x - moving.grab.x), .y = std::round(at.y - moving.grab.y)};
    std::vector<GraphMove> moves;
    moves.reserve(moving.start.size());
    bool isMove = false;
    for (const GraphMove& start : moving.start) {
        const GraphNode* const node = find(start.node);
        if (node == nullptr) {
            continue; // Gone meanwhile.
        }
        const Point to{.x = start.position.x + by.x, .y = start.position.y + by.y};
        isMove = isMove || node->position != to;
        moves.push_back({.node = start.node, .position = to});
    }
    if (isMove) {
        moveNodes(moves);
    }
}

void GraphCanvas::dragMarquee(Marquee& marquee, Point at) {
    marquee.pointer = at;
    std::vector<GraphNodeId> next = marquee.kept;
    const Rect area = spanning(marquee.anchor, at);
    for (const GraphNode& node : m_graph.nodes) {
        if (touches(area, rectOf(node))) {
            next.push_back(node.id);
        }
    }
    takeSelection(std::move(next)); // Told once the drag ends.
    invalidate();
}

void GraphCanvas::onMove(Point window) {
    const Point at = view().toCanvas(window);
    if (const auto* moving = std::get_if<Moving>(&m_gesture)) {
        dragNodes(*moving, at);
    } else if (auto* wiring = std::get_if<Wiring>(&m_gesture)) {
        wiring->pointer = window;
        const std::optional<GraphPort> port = portAt(window);
        wiring->target = port && mayConnect(wiring->anchor, *port) ? port : std::nullopt;
        invalidate();
    } else if (auto* marquee = std::get_if<Marquee>(&m_gesture)) {
        dragMarquee(*marquee, at);
    } else if (auto* panning = std::get_if<Panning>(&m_gesture)) {
        const Point by{.x = window.x - panning->last.x, .y = window.y - panning->last.y};
        panning->travelled += std::hypot(by.x, by.y);
        panning->last = window;
        setScrollOffset(
            Point{.x = m_scroll.x - (by.x / m_zoom), .y = m_scroll.y - (by.y / m_zoom)});
    } else if (const auto* body = std::get_if<InBody>(&m_gesture)) {
        bodyDragged(body->node, window);
    } else if (const auto* minimap = std::get_if<MinimapDrag>(&m_gesture)) {
        centreOn(minimap->map.toCanvas(window));
    }
}

void GraphCanvas::dropWire(const Wiring& wiring, platform::WindowId windowId, Point window) {
    // Its ends may have gone meanwhile.
    if (wiring.target && pinOf(wiring.anchor) != nullptr && pinOf(*wiring.target) != nullptr) {
        const bool fromOutlet = wiring.anchor.isOutlet;
        connect(fromOutlet ? wiring.anchor : *wiring.target,
                fromOutlet ? *wiring.target : wiring.anchor);
        editEnds(GraphEdit::Connect);
        return;
    }
    editEnds(GraphEdit::Disconnect);
    // A port reaches out of its node: a wire it did not take is not on the empty canvas either.
    if (!wiring.pickedUp && !nodeAt(window) && !portAt(window) && pinOf(wiring.anchor) != nullptr) {
        wireDropped(windowId, window, wiring.anchor);
    }
}

void GraphCanvas::onRelease(platform::WindowId windowId, Point window) {
    const auto gesture = std::exchange(m_gesture, std::monostate{});
    invalidate();
    if (std::holds_alternative<Moving>(gesture)) {
        editEnds(GraphEdit::Move);
    } else if (const auto* wiring = std::get_if<Wiring>(&gesture)) {
        dropWire(*wiring, windowId, window);
    } else if (const auto* marquee = std::get_if<Marquee>(&gesture)) {
        if (marquee->pressed != m_selection) {
            selectionChanged();
        }
    } else if (const auto* body = std::get_if<InBody>(&gesture)) {
        bodyReleased(body->node);
    } else if (const auto* panning = std::get_if<Panning>(&gesture)) {
        m_skipMenu = panning->button == platform::PointerButton::Secondary &&
                     panning->travelled > kPanThreshold;
    }
}

void GraphCanvas::onScroll(const core::Scroll& scroll) {
    const Point kept = view().toCanvas(scroll.position);
    m_zoom = std::clamp(m_zoom * std::pow(kZoomPerStep, scroll.deltaY), kMinZoom, kMaxZoom);
    const Point corner = contentBounds().origin;
    m_scroll = Point{.x = kept.x - ((scroll.position.x - corner.x) / m_zoom),
                     .y = kept.y - ((scroll.position.y - corner.y) / m_zoom)};
    viewMoved();
}

Reply GraphCanvas::onMenu(const core::OpenContextMenu& request) {
    if (std::exchange(m_skipMenu, false)) {
        return Reply::handled();
    }
    const std::optional<GraphNodeId> node = nodeAt(request.position);
    if (node && !isSelected(*node)) {
        select({*node});
    }
    return openMenu(request.window, request.position, node) ? Reply::handled() : Reply::unhandled();
}

std::optional<platform::CursorShape> GraphCanvas::cursor(Point position) const {
    using platform::CursorShape;
    if (std::holds_alternative<Panning>(m_gesture)) {
        return CursorShape::Move;
    }
    if (const std::optional<Rect> box = minimapBounds(); box && contains(*box, position)) {
        return CursorShape::PointingHand;
    }
    if (portAt(position)) {
        return CursorShape::PointingHand;
    }
    const std::optional<GraphNodeId> node = nodeAt(position);
    if (node && contains(bodyBounds(*node).value_or(Rect{}), position)) {
        return bodyCursor(*node, position);
    }
    return std::nullopt;
}

// ---- Painting ----

Size GraphCanvas::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(
        Size{.width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 800.0F,
             .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 600.0F});
}

void GraphCanvas::paintText(render::Painter& painter, std::string_view text, Rect row, float align,
                            Color color) const {
    const float size = m_style.text.size * m_zoom;
    if (size < kLeastReadable) {
        return;
    }
    const int halves = static_cast<int>(std::lround(size * 2.0F));
    const TextCache& texts =
        m_texts.try_emplace(halves, *m_shaper, m_style.text.font, static_cast<float>(halves) / 2.0F)
            .first->second;
    const render::MeasuredText* const line = texts.fitted(text, row.size.width);
    if (line == nullptr) {
        return;
    }
    painter.drawGlyphRun(
        Point{.x = row.left() + ((row.size.width - line->size.width) * align),
              .y = row.top() + ((row.size.height - line->size.height) / 2.0F) + line->baseline},
        line->run, color);
}

void GraphCanvas::paintGrid(render::Painter& painter) const {
    const Rect area = contentBounds();
    const GraphView now = view();
    const float step = m_zoom < 0.5F ? m_style.gridStep * 4.0F : m_style.gridStep;
    const Point first{.x = std::ceil(m_scroll.x / step), .y = std::ceil(m_scroll.y / step)};
    const auto columns = static_cast<int>(area.size.width / (step * m_zoom)) + 1;
    const auto lines = static_cast<int>(area.size.height / (step * m_zoom)) + 1;
    for (int i = 0; i < columns; ++i) {
        const float x = now.toWindow(Point{.x = (first.x + static_cast<float>(i)) * step}).x;
        painter.fillRect(Rect{.origin = {.x = std::round(x), .y = area.top()},
                              .size = {.width = 1.0F, .height = area.size.height}},
                         m_style.grid);
    }
    for (int i = 0; i < lines; ++i) {
        const float y =
            now.toWindow(Point{.x = 0.0F, .y = (first.y + static_cast<float>(i)) * step}).y;
        painter.fillRect(Rect{.origin = {.x = area.left(), .y = std::round(y)},
                              .size = {.width = area.size.width, .height = 1.0F}},
                         m_style.grid);
    }
}

void GraphCanvas::paintWire(render::Painter& painter, Point from, Point to, Color color,
                            GraphPinSide fromSide, GraphPinSide toSide) const {
    // Curved in canvas units, so that a wire keeps its shape at any zoom.
    const GraphView now = view();
    const std::array<Point, 4> curve =
        wireCurve(now.toCanvas(from), now.toCanvas(to), fromSide, toSide);
    // The curve stays between its control points: if these are all out of view, so is it.
    const Rect reach = now.toWindow(
        united(united(spanning(curve.at(0), curve.at(1)), spanning(curve.at(2), curve.at(3))),
               spanning(curve.at(0), curve.at(3))));
    const float width = std::max(m_style.wireWidth * m_zoom, 1.25F);
    const Rect inked{.origin = {.x = reach.left() - width, .y = reach.top() - width},
                     .size = {.width = reach.size.width + (2.0F * width),
                              .height = reach.size.height + (2.0F * width)}};
    if (!touches(inked, contentBounds())) {
        return;
    }
    render::Path path;
    path.moveTo(now.toWindow(curve.at(0)))
        .cubicTo(now.toWindow(curve.at(1)), now.toWindow(curve.at(2)), now.toWindow(curve.at(3)));
    painter.strokePath(path,
                       render::StrokeStyle{.width = width,
                                           .cap = render::LineCap::Round,
                                           .join = render::LineJoin::Round},
                       color);
}

void GraphCanvas::paintWires(render::Painter& painter) const {
    for (const GraphLink& link : m_graph.links) {
        const std::optional<Point> from = portPoint(link.outlet);
        const std::optional<Point> to = portPoint(link.inlet);
        const GraphPin* const outPin = pinOf(link.outlet);
        const GraphPin* const inPin = pinOf(link.inlet);
        if (from && to && outPin != nullptr && inPin != nullptr) {
            paintWire(painter, *from, *to, outPin->color, resolvedSide(outPin->side, true),
                      resolvedSide(inPin->side, false));
        }
    }
}

void GraphCanvas::paintPending(render::Painter& painter, const Wiring& wiring) const {
    const std::optional<Point> anchor = portPoint(wiring.anchor);
    const GraphPin* const anchorPin = pinOf(wiring.anchor);
    if (!anchor || anchorPin == nullptr) {
        return;
    }
    const Point loose =
        (wiring.target ? portPoint(*wiring.target) : std::nullopt).value_or(wiring.pointer);
    const bool fromOutlet = wiring.anchor.isOutlet;
    const GraphPinSide anchorSide = resolvedSide(anchorPin->side, fromOutlet);
    const GraphPin* const targetPin = wiring.target ? pinOf(*wiring.target) : nullptr;
    const GraphPinSide targetSide =
        targetPin != nullptr ? resolvedSide(targetPin->side, !fromOutlet)
                             : (anchorSide == GraphPinSide::Bottom  ? GraphPinSide::Top
                                : anchorSide == GraphPinSide::Top   ? GraphPinSide::Bottom
                                : anchorSide == GraphPinSide::Left  ? GraphPinSide::Right
                                                                    : GraphPinSide::Left);
    paintWire(painter, fromOutlet ? *anchor : loose, fromOutlet ? loose : *anchor,
              m_style.pendingWire, fromOutlet ? anchorSide : targetSide,
              fromOutlet ? targetSide : anchorSide);
}

void GraphCanvas::paintPort(render::Painter& painter, const GraphNode& node, GraphPort port) const {
    const GraphPin* const pin = pinOf(port);
    if (pin == nullptr) {
        return;
    }
    const GraphPinSide side = resolvedSide(pin->side, port.isOutlet);
    const Point centre = pointOf(node, port);
    if (side == GraphPinSide::Left || side == GraphPinSide::Right) {
        const Rect row{.origin = {.x = node.position.x + m_style.padding,
                                  .y = centre.y - (m_style.rowHeight / 2.0F)},
                       .size = {.width = std::max(node.width - (2.0F * m_style.padding), 0.0F),
                                .height = m_style.rowHeight}};
        paintText(painter, pin->label, view().toWindow(row),
                  side == GraphPinSide::Right ? 1.0F : 0.0F, m_style.text.color);
    }

    const Point at = view().toWindow(centre);
    const float radius = m_style.portRadius * m_zoom;
    const auto disc = [&](float r, Color fill) {
        painter.fillRoundedRect(Rect{.origin = {.x = at.x - r, .y = at.y - r},
                                     .size = {.width = 2.0F * r, .height = 2.0F * r}},
                                CornerRadii::all(r), fill);
    };
    if (const auto* wiring = std::get_if<Wiring>(&m_gesture);
        wiring != nullptr && (port == wiring->anchor || port == wiring->target)) {
        disc(radius * 1.25F, port == wiring->anchor ? m_style.pendingWire : m_style.target);
        return;
    }
    // Connected ports are full; free ones are rings.
    disc(radius, pin->color);
    if (!m_wired.contains(port)) {
        disc(radius * 0.55F, m_style.freePort);
    }
}

void GraphCanvas::paintNode(render::Painter& painter, const GraphNode& node, bool ghost) const {
    const Rect rect = view().toWindow(rectOf(node));
    // Ports and labels reach out of the node by less than this.
    const float around = m_style.portRadius * m_zoom * 1.25F;
    if (!touches(
            Rect{.origin = {.x = rect.left() - around, .y = rect.top() - around},
                 .size = {.width = rect.size.width + (2.0F * around),
                          .height = rect.size.height + (2.0F * around)}},
            contentBounds())) {
        return;
    }
    const float radius = m_style.cornerRadius * m_zoom;
    painter.fillRoundedRect(rect, CornerRadii::all(radius), faded(m_style.node, ghost));
    const Rect header{.origin = rect.origin,
                      .size = {.width = rect.size.width, .height = m_style.headerHeight * m_zoom}};
    painter.fillRoundedRect(header, CornerRadii{.topLeft = radius, .topRight = radius},
                            faded(node.header, ghost));
    const float padding = m_style.padding * m_zoom;
    paintText(painter, node.title,
              Rect{.origin = {.x = header.left() + padding, .y = header.top()},
                   .size = {.width = std::max(header.size.width - (2.0F * padding), 0.0F),
                            .height = header.size.height}},
              0.0F, faded(m_style.title, ghost));
    if (!ghost && isSelected(node.id)) {
        painter.strokeBorder(rect, CornerRadii::all(radius), 2.0F, m_style.selected);
    } else {
        painter.strokeBorder(rect, CornerRadii::all(radius), 1.0F, faded(m_style.border, ghost));
    }
    if (ghost) {
        return;
    }
    if (node.bodyHeight > 0.0F) {
        paintBody(painter, node.id, view().toWindow(bodyOf(node)));
    }
    for (std::size_t index = 0; index < node.inlets.size(); ++index) {
        paintPort(painter, node, {.node = node.id, .index = index, .isOutlet = false});
    }
    for (std::size_t index = 0; index < node.outlets.size(); ++index) {
        paintPort(painter, node, {.node = node.id, .index = index, .isOutlet = true});
    }
}

void GraphCanvas::paintMinimap(render::Painter& painter) const {
    const std::optional<Rect> box = minimapBounds();
    const std::optional<Rect> seen = minimapViewBounds();
    if (!box || !seen) {
        return;
    }
    const CornerRadii round = CornerRadii::all(4.0F);
    const GraphView map = minimapMap();
    painter.fillRoundedRect(*box, round, m_style.minimap);
    painter.pushClip(*box);
    for (const GraphNode& node : m_graph.nodes) {
        Rect rect = map.toWindow(rectOf(node));
        rect.size.width = std::max(rect.size.width, 2.0F);
        rect.size.height = std::max(rect.size.height, 2.0F);
        painter.fillRect(rect, isSelected(node.id) ? m_style.selected : node.header);
    }
    painter.strokeBorder(*seen, CornerRadii{}, 1.0F, m_style.minimapView);
    painter.popClip();
    painter.strokeBorder(*box, round, 1.0F, m_style.border);
}

void GraphCanvas::paint(render::Painter& painter) const {
    painter.fillRect(bounds(), m_style.background);
    painter.pushClip(contentBounds());
    paintGrid(painter);
    paintWires(painter);
    for (const GraphNode& node : m_graph.nodes) {
        paintNode(painter, node, false);
    }
    if (const auto* wiring = std::get_if<Wiring>(&m_gesture)) {
        paintPending(painter, *wiring);
    }
    if (m_ghost) {
        paintNode(painter, *m_ghost, true);
    }
    if (const std::optional<Rect> marquee = marqueeBounds()) {
        Color fill = m_style.selected;
        fill.a *= 0.15F;
        painter.fillRect(*marquee, fill);
        painter.strokeBorder(*marquee, CornerRadii{}, 1.0F, m_style.selected);
    }
    paintMinimap(painter);
    painter.popClip();
}

core::AutomationInfo GraphCanvas::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::Panel, .name = {}, .state = {}, .actions = {}};
}

} // namespace coil::widgets
