#include "node_canvas.hpp"

#include "node_graph.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace viewport_demo {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;
using coil::render::CornerRadii;

constexpr Color kBackground = Color::fromHex(0x15151AFFU);
constexpr Color kGridLine = Color::fromHex(0x1D1D24FFU);
constexpr Color kNodeBody = Color::fromHex(0x2A2A33FFU);
constexpr Color kNodeBorder = Color::fromHex(0x4A4A56FFU);
constexpr Color kNodeTitle = Color::fromHex(0xF2F2F5FFU);
constexpr Color kPortLabel = Color::fromHex(0xB4B4C0FFU);
constexpr Color kPortIdle = Color::fromHex(0x6A6A78FFU);
constexpr Color kWire = Color::fromHex(0x8AB4F8FFU);
constexpr Color kPendingWire = Color::fromHex(0xF2C230FFU);
constexpr Color kTarget = Color::fromHex(0x66BB6AFFU);
constexpr std::array kHeaders{Color::fromHex(0x2E7D32FFU), Color::fromHex(0x1565C0FFU),
                              Color::fromHex(0x6A1B9AFFU)};
constexpr Color kSelected = Color::fromHex(0x4C9AFFFFU);
constexpr Color kMarqueeFill = Color::fromHex(0x4C9AFF26U);
constexpr Color kMinimapBackground = Color::fromHex(0x101014E6U);
constexpr Color kMinimapBorder = Color::fromHex(0x3A3A48FFU);
constexpr Color kMinimapView = Color::fromHex(0xE8E8ECFFU);
constexpr float kGridStep = 24.0F;
/// Room around the nodes and the view inside the minimap's map, in canvas DIPs.
constexpr float kMinimapWorldPadding = 20.0F;
/// Room between the minimap's edge and its map, in DIPs.
constexpr float kMinimapInset = 6.0F;
constexpr float kNodeRadius = 6.0F;
constexpr float kTextInset = 12.0F;
/// How opaque the drop preview is.
constexpr float kGhostAlpha = 0.45F;

[[nodiscard]] std::size_t kindIndex(NodeKind kind) noexcept {
    return static_cast<std::size_t>(kind);
}

[[nodiscard]] float distance(Point a, Point b) noexcept {
    return std::hypot(b.x - a.x, b.y - a.y);
}

[[nodiscard]] bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.x < rect.right() && point.y >= rect.top() &&
           point.y < rect.bottom();
}

[[nodiscard]] bool intersects(Rect a, Rect b) noexcept {
    return a.left() < b.right() && b.left() < a.right() && a.top() < b.bottom() &&
           b.top() < a.bottom();
}

[[nodiscard]] bool encloses(Rect outer, Rect inner) noexcept {
    return inner.left() >= outer.left() && inner.right() <= outer.right() &&
           inner.top() >= outer.top() && inner.bottom() <= outer.bottom();
}

/// The smallest rectangle holding `a` and `b`.
[[nodiscard]] Rect unite(Rect a, Rect b) noexcept {
    const float left = std::min(a.left(), b.left());
    const float top = std::min(a.top(), b.top());
    return Rect{.origin = {.x = left, .y = top},
                .size = {.width = std::max(a.right(), b.right()) - left,
                         .height = std::max(a.bottom(), b.bottom()) - top}};
}

/// The rectangle with corners `a` and `b`.
[[nodiscard]] Rect spanning(Point a, Point b) noexcept {
    return Rect{.origin = {.x = std::min(a.x, b.x), .y = std::min(a.y, b.y)},
                .size = {.width = std::abs(b.x - a.x), .height = std::abs(b.y - a.y)}};
}

/// `value` modulo `step`, in [0, step).
[[nodiscard]] float wrap(float value, float step) noexcept {
    const float rest = std::fmod(value, step);
    return rest < 0.0F ? rest + step : rest;
}

/// "Source #1, Add #2"
[[nodiscard]] std::string names(const NodeGraph& graph, const std::vector<NodeId>& ids) {
    std::string text;
    for (const NodeId id : ids) {
        if (const Node* node = graph.find(id)) {
            text += text.empty() ? nodeName(*node) : ", " + nodeName(*node);
        }
    }
    return text;
}

[[nodiscard]] Color faded(Color color, bool ghost) noexcept {
    if (ghost) {
        color.a *= kGhostAlpha;
    }
    return color;
}

/// A disc of `radius` centred on `centre`.
void fillDisc(coil::render::Painter& painter, Point centre, float radius, Color color) {
    painter.fillRoundedRect(Rect{.origin = {.x = centre.x - radius, .y = centre.y - radius},
                                 .size = {.width = 2.0F * radius, .height = 2.0F * radius}},
                            CornerRadii::all(radius), color);
}

/// A wire from an outlet at `from` to an inlet at `to`: its cubic curve, stroked.
void paintWire(coil::render::Painter& painter, Point from, Point to, Color color) {
    const std::array<Point, 4> curve = wireCurve(from, to);
    coil::render::Path path;
    path.moveTo(curve.at(0)).cubicTo(curve.at(1), curve.at(2), curve.at(3));
    painter.strokePath(path,
                       coil::render::StrokeStyle{.width = kWireWidth,
                                                 .cap = coil::render::LineCap::Round,
                                                 .join = coil::render::LineJoin::Round},
                       color);
}

[[nodiscard]] coil::foundation::Expected<std::vector<coil::render::MeasuredText>>
measureAll(const coil::render::TextShaper& shaper, coil::render::FontId font, float size,
           std::span<const std::string_view> texts) {
    std::vector<coil::render::MeasuredText> measured;
    measured.reserve(texts.size());
    for (const std::string_view text : texts) {
        coil::foundation::Expected<coil::render::MeasuredText> one =
            coil::render::measureText(shaper, font, size, text);
        if (!one) {
            return std::unexpected{one.error()};
        }
        measured.push_back(std::move(*one));
    }
    return measured;
}

[[nodiscard]] std::string_view nth(std::span<const std::string_view> names, std::size_t index) {
    COIL_EXPECTS(index < names.size());
    return *std::next(names.begin(), static_cast<std::ptrdiff_t>(index));
}

/// "Add #2.sum"
[[nodiscard]] std::string outletName(const Node& node, std::size_t port) {
    return std::format("{}.{}", nodeName(node), nth(nodeSpec(node.kind).outlets, port));
}

/// "Add #2.a"
[[nodiscard]] std::string inletName(const Node& node, std::size_t port) {
    return std::format("{}.{}", nodeName(node), nth(nodeSpec(node.kind).inlets, port));
}

} // namespace

coil::foundation::Expected<std::unique_ptr<NodeCanvas>>
NodeCanvas::create(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                   coil::render::FontId font, float fontSize, GraphReport report) {
    std::array<KindTexts, kNodeKinds.size()> texts;
    for (const NodeKind kind : kNodeKinds) {
        const NodeSpec spec = nodeSpec(kind);
        const std::array title{spec.title};
        auto titles = measureAll(shaper, font, fontSize, title);
        auto inlets = measureAll(shaper, font, fontSize, spec.inlets);
        auto outlets = measureAll(shaper, font, fontSize, spec.outlets);
        for (const auto* measured : {&titles, &inlets, &outlets}) {
            if (!measured->has_value()) {
                return std::unexpected{measured->error()};
            }
        }
        KindTexts& kindTexts =
            *std::next(texts.begin(), static_cast<std::ptrdiff_t>(kindIndex(kind)));
        kindTexts.title = std::move(titles->front());
        kindTexts.inlets = std::move(*inlets);
        kindTexts.outlets = std::move(*outlets);
    }
    return std::make_unique<NodeCanvas>(context, std::move(texts), std::move(report));
}

NodeCanvas::NodeCanvas(coil::core::UiContext& context,
                       std::array<KindTexts, kNodeKinds.size()> texts, GraphReport report)
    : Widget(context)
    , m_texts{std::move(texts)}
    , m_report{std::move(report)} {}

bool NodeCanvas::accepts(Point position) const {
    return contains(contentBounds(), position);
}

void NodeCanvas::previewDrop(NodeKind kind, Point position) {
    std::optional<Preview> next;
    if (accepts(position)) {
        next = Preview{.kind = kind, .position = position};
    }
    if (next.has_value() || m_preview.has_value()) {
        m_preview = next;
        invalidate();
    }
}

void NodeCanvas::endPreview() {
    if (m_preview.has_value()) {
        m_preview.reset();
        invalidate();
    }
}

std::optional<Rect> NodeCanvas::previewBounds() const {
    if (!m_preview.has_value()) {
        return std::nullopt;
    }
    const Node ghost{.kind = m_preview->kind,
                     .position = centredAt(m_preview->kind, m_preview->position)};
    return nodeRect(ghost, origin());
}

std::optional<NodeId> NodeCanvas::drop(NodeKind kind, Point position) {
    endPreview();
    if (!accepts(position)) {
        return std::nullopt;
    }
    const Point corner = centredAt(kind, position);
    const NodeId id = m_graph.add(kind, corner);
    report(std::format("node added: {} at ({:.0f}, {:.0f})", nodeName(*m_graph.find(id)), corner.x,
                       corner.y));
    invalidate();
    return id;
}

Rect NodeCanvas::nodeBounds(NodeId id) const {
    const Node* node = m_graph.find(id);
    COIL_EXPECTS(node != nullptr);
    return nodeRect(*node, origin());
}

Point NodeCanvas::inletAt(NodeId id, std::size_t index) const {
    const Node* node = m_graph.find(id);
    COIL_EXPECTS(node != nullptr);
    return inletPoint(*node, index, origin());
}

Point NodeCanvas::outletAt(NodeId id, std::size_t index) const {
    const Node* node = m_graph.find(id);
    COIL_EXPECTS(node != nullptr);
    return outletPoint(*node, index, origin());
}

void NodeCanvas::setOnContextMenu(std::function<void(const CanvasMenuTarget&)> onContextMenu) {
    m_onContextMenu = std::move(onContextMenu);
}

bool NodeCanvas::isSelected(NodeId id) const {
    return std::ranges::find(m_selection, id) != m_selection.end();
}

void NodeCanvas::selectAll() {
    std::vector<NodeId> all;
    for (const Node& node : m_graph.nodes()) {
        all.push_back(node.id);
    }
    select(std::move(all));
}

void NodeCanvas::clearSelection() {
    select({});
}

void NodeCanvas::select(std::vector<NodeId> nodes) {
    std::ranges::sort(nodes);
    if (nodes == m_selection) {
        return;
    }
    m_selection = std::move(nodes);
    report(m_selection.empty() ? std::string{"selection cleared"}
                               : std::format("selected: {}", names(m_graph, m_selection)));
    invalidate();
}

std::size_t NodeCanvas::deleteSelection() {
    if (m_selection.empty()) {
        return 0;
    }
    const std::string removed = names(m_graph, m_selection);
    std::size_t count = 0;
    for (const NodeId id : m_selection) {
        if (m_graph.remove(id)) {
            ++count;
        }
    }
    m_selection.clear();
    m_gesture = std::monostate{};
    report(std::format("deleted: {}", removed));
    invalidate();
    return count;
}

std::size_t NodeCanvas::duplicateSelection() {
    std::vector<NodeId> copies;
    std::string pairs;
    for (const NodeId id : m_selection) {
        const Node* original = m_graph.find(id);
        if (original == nullptr) {
            continue;
        }
        const Node source = *original; // add() may move the nodes.
        const NodeId copy =
            m_graph.add(source.kind, Point{.x = source.position.x + kDuplicateOffset.x,
                                           .y = source.position.y + kDuplicateOffset.y});
        copies.push_back(copy);
        pairs += std::format("{}{} as {}", pairs.empty() ? "" : ", ", nodeName(source),
                             nodeName(*m_graph.find(copy)));
    }
    if (copies.empty()) {
        return 0;
    }
    report(std::format("duplicated: {}", pairs));
    std::ranges::sort(copies);
    m_selection = std::move(copies);
    invalidate();
    return m_selection.size();
}

std::size_t NodeCanvas::disconnectSelection() {
    std::size_t count = 0;
    for (const NodeId id : m_selection) {
        count += m_graph.disconnectAll(id).size();
    }
    if (count > 0) {
        report(std::format("links removed: {} from {}", count, names(m_graph, m_selection)));
        invalidate();
    }
    return count;
}

void NodeCanvas::setScrollOffset(Point offset) {
    if (offset != m_scroll) {
        m_scroll = offset;
        invalidate();
    }
}

void NodeCanvas::frameAll() {
    const std::optional<Rect> nodes = nodesRect();
    if (!nodes) {
        setScrollOffset({});
        return;
    }
    const coil::foundation::Size view = contentBounds().size;
    setScrollOffset(
        Point{.x = std::round(nodes->left() + ((nodes->size.width - view.width) / 2.0F)),
              .y = std::round(nodes->top() + ((nodes->size.height - view.height) / 2.0F))});
    report(std::format("view framed on {} nodes", m_graph.nodes().size()));
}

std::optional<Rect> NodeCanvas::minimapBounds() const {
    if (!minimapMap()) {
        return std::nullopt;
    }
    const Rect area = contentBounds();
    return Rect{.origin = {.x = area.right() - kMinimapMargin - kMinimapSize.width,
                           .y = area.bottom() - kMinimapMargin - kMinimapSize.height},
                .size = kMinimapSize};
}

std::optional<Rect> NodeCanvas::minimapViewBounds() const {
    const std::optional<MinimapMap> map = minimapMap();
    if (!map) {
        return std::nullopt;
    }
    const Rect view = viewRect();
    return Rect{
        .origin = {.x = map->corner.x + ((view.left() - map->world.x) * map->scale),
                   .y = map->corner.y + ((view.top() - map->world.y) * map->scale)},
        .size = {.width = view.size.width * map->scale, .height = view.size.height * map->scale}};
}

std::optional<Rect> NodeCanvas::marqueeBounds() const {
    if (const auto* marquee = std::get_if<Marquee>(&m_gesture)) {
        return spanning(marquee->anchor, marquee->pointer);
    }
    return std::nullopt;
}

Rect NodeCanvas::viewRect() const {
    return Rect{.origin = m_scroll, .size = contentBounds().size};
}

std::optional<Rect> NodeCanvas::nodesRect() const {
    std::optional<Rect> all;
    for (const Node& node : m_graph.nodes()) {
        const Rect rect = nodeRect(node);
        all = all ? unite(*all, rect) : rect;
    }
    return all;
}

std::optional<NodeCanvas::MinimapMap> NodeCanvas::minimapMap() const {
    const std::optional<Rect> nodes = nodesRect();
    const Rect view = viewRect();
    if (!nodes || encloses(view, *nodes)) {
        return std::nullopt;
    }
    const Rect united = unite(*nodes, view);
    const Rect world{.origin = {.x = united.left() - kMinimapWorldPadding,
                                .y = united.top() - kMinimapWorldPadding},
                     .size = {.width = united.size.width + (2.0F * kMinimapWorldPadding),
                              .height = united.size.height + (2.0F * kMinimapWorldPadding)}};
    const Rect area = contentBounds();
    const coil::foundation::Size inner{.width = kMinimapSize.width - (2.0F * kMinimapInset),
                                       .height = kMinimapSize.height - (2.0F * kMinimapInset)};
    const float scale = std::min(inner.width / world.size.width, inner.height / world.size.height);
    const Point mapCorner{.x = area.right() - kMinimapMargin - kMinimapSize.width + kMinimapInset,
                          .y =
                              area.bottom() - kMinimapMargin - kMinimapSize.height + kMinimapInset};
    return MinimapMap{
        .world = world.origin,
        .corner = {.x = mapCorner.x + ((inner.width - (world.size.width * scale)) / 2.0F),
                   .y = mapCorner.y + ((inner.height - (world.size.height * scale)) / 2.0F)},
        .scale = scale};
}

void NodeCanvas::jumpTo(const MinimapMap& map, Point position) {
    const coil::foundation::Size view = contentBounds().size;
    const Point target{.x = map.world.x + ((position.x - map.corner.x) / map.scale),
                       .y = map.world.y + ((position.y - map.corner.y) / map.scale)};
    setScrollOffset(Point{.x = std::round(target.x - (view.width / 2.0F)),
                          .y = std::round(target.y - (view.height / 2.0F))});
}

coil::core::Reply NodeCanvas::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        return onPointerDown(*down);
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        if (std::holds_alternative<std::monostate>(m_gesture)) {
            return coil::core::Reply::unhandled();
        }
        onMove(move->position);
        return coil::core::Reply::handled();
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent)) {
        const auto* panning = std::get_if<Panning>(&m_gesture);
        const coil::platform::PointerButton ends =
            panning != nullptr ? panning->button : coil::platform::PointerButton::Primary;
        if (std::holds_alternative<std::monostate>(m_gesture) || up->button != ends) {
            return coil::core::Reply::unhandled();
        }
        onMove(up->position);
        onRelease();
        return coil::core::Reply::handled().releasePointer();
    }
    if (const auto* scroll = std::get_if<coil::core::Scroll>(&intent)) {
        setScrollOffset(Point{.x = std::round(m_scroll.x + (scroll->deltaX * kCanvasScrollStep)),
                              .y = std::round(m_scroll.y - (scroll->deltaY * kCanvasScrollStep))});
        return coil::core::Reply::handled();
    }
    if (const auto* request = std::get_if<coil::core::OpenContextMenu>(&intent)) {
        return onContextMenu(*request);
    }
    return coil::core::Reply::unhandled();
}

coil::foundation::Size NodeCanvas::measureContent(const coil::layout::BoxConstraints& constraints) {
    return constraints.constrain(coil::foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 0.0F,
        .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 0.0F});
}

void NodeCanvas::paint(coil::render::Painter& painter) const {
    paintGrid(painter);
    const Point corner = origin();
    for (const Link& link : m_graph.links()) {
        paintWire(painter, outletPoint(*m_graph.find(link.from.node), link.from.port, corner),
                  inletPoint(*m_graph.find(link.to.node), link.to.port, corner), kWire);
    }
    for (const Node& node : m_graph.nodes()) {
        paintNode(painter, node, false);
    }
    if (const auto* wiring = std::get_if<Wiring>(&m_gesture)) {
        const Point anchor = portPoint(wiring->anchor);
        const Point loose = wiring->target ? portPoint(*wiring->target) : wiring->pointer;
        if (wiring->anchor.outlet) {
            paintWire(painter, anchor, loose, kPendingWire);
        } else {
            paintWire(painter, loose, anchor, kPendingWire);
        }
    }
    if (m_preview.has_value()) {
        paintNode(painter,
                  Node{.kind = m_preview->kind,
                       .position = centredAt(m_preview->kind, m_preview->position)},
                  true);
    }
    if (const std::optional<Rect> marquee = marqueeBounds()) {
        painter.fillRect(*marquee, kMarqueeFill);
        painter.strokeBorder(*marquee, CornerRadii{}, 1.0F, kSelected);
    }
    paintMinimap(painter);
}

void NodeCanvas::paintMinimap(coil::render::Painter& painter) const {
    const std::optional<MinimapMap> map = minimapMap();
    const std::optional<Rect> area = minimapBounds();
    const std::optional<Rect> view = minimapViewBounds();
    if (!map || !area || !view) {
        return;
    }
    painter.fillRoundedRect(*area, CornerRadii::all(4.0F), kMinimapBackground);
    painter.strokeBorder(*area, CornerRadii::all(4.0F), 1.0F, kMinimapBorder);
    painter.pushClip(*area);
    for (const Node& node : m_graph.nodes()) {
        const Rect rect = nodeRect(node);
        painter.fillRect(
            Rect{.origin = {.x = map->corner.x + ((rect.left() - map->world.x) * map->scale),
                            .y = map->corner.y + ((rect.top() - map->world.y) * map->scale)},
                 .size = {.width = std::max(rect.size.width * map->scale, 2.0F),
                          .height = std::max(rect.size.height * map->scale, 2.0F)}},
            isSelected(node.id)
                ? kSelected
                : *std::next(kHeaders.begin(), static_cast<std::ptrdiff_t>(kindIndex(node.kind))));
    }
    painter.strokeBorder(*view, CornerRadii{}, 1.0F, kMinimapView);
    painter.popClip();
}

Point NodeCanvas::origin() const {
    const Point corner = contentBounds().origin;
    return Point{.x = corner.x - m_scroll.x, .y = corner.y - m_scroll.y};
}

Point NodeCanvas::portPoint(Port port) const {
    return port.outlet ? outletAt(port.ref.node, port.ref.port)
                       : inletAt(port.ref.node, port.ref.port);
}

std::optional<NodeCanvas::Port> NodeCanvas::portAt(Point position) const {
    const Point corner = origin();
    for (const Node& node : std::views::reverse(m_graph.nodes())) {
        const NodeSpec spec = nodeSpec(node.kind);
        for (std::size_t i = 0; i < spec.inlets.size(); ++i) {
            if (distance(inletPoint(node, i, corner), position) <= kPortHitRadius) {
                return Port{.ref = {.node = node.id, .port = i}, .outlet = false};
            }
        }
        for (std::size_t i = 0; i < spec.outlets.size(); ++i) {
            if (distance(outletPoint(node, i, corner), position) <= kPortHitRadius) {
                return Port{.ref = {.node = node.id, .port = i}, .outlet = true};
            }
        }
        if (contains(nodeRect(node, corner), position)) {
            return std::nullopt; // A node on top hides the ports under it.
        }
    }
    return std::nullopt;
}

const Node* NodeCanvas::nodeAt(Point position) const {
    const Point corner = origin();
    for (const Node& node : std::views::reverse(m_graph.nodes())) {
        if (contains(nodeRect(node, corner), position)) {
            return &node;
        }
    }
    return nullptr;
}

std::optional<NodeCanvas::Port> NodeCanvas::targetAt(Port anchor, Point position) const {
    const std::optional<Port> port = portAt(position);
    if (!port || port->outlet == anchor.outlet || port->ref.node == anchor.ref.node) {
        return std::nullopt;
    }
    return port;
}

Point NodeCanvas::centredAt(NodeKind kind, Point position) const {
    const coil::foundation::Size size = nodeSize(kind);
    const Point corner = origin();
    return Point{.x = std::round(position.x - corner.x - (size.width / 2.0F)),
                 .y = std::round(position.y - corner.y - (size.height / 2.0F))};
}

coil::core::Reply NodeCanvas::onPointerDown(const coil::core::PointerDown& down) {
    if (!std::holds_alternative<std::monostate>(m_gesture)) {
        return coil::core::Reply::handled(); // One gesture at a time.
    }
    m_skipMenu = false;
    if (down.button == coil::platform::PointerButton::Middle ||
        down.button == coil::platform::PointerButton::Secondary) {
        m_gesture = Panning{.last = down.position, .travelled = 0.0F, .button = down.button};
        return coil::core::Reply::handled().capturePointer();
    }
    if (down.button != coil::platform::PointerButton::Primary) {
        return coil::core::Reply::unhandled();
    }
    return onPress(down.position, down.modifiers.shift);
}

coil::core::Reply NodeCanvas::onPress(Point position, bool shift) {
    if (const std::optional<MinimapMap> map = minimapMap();
        map && contains(minimapBounds().value_or(Rect{}), position)) {
        jumpTo(*map, position);
        m_gesture = MinimapDrag{.map = *map};
        return coil::core::Reply::handled().capturePointer();
    }
    if (const std::optional<Port> port = portAt(position)) {
        Port anchor = *port;
        if (!port->outlet) {
            // A connected inlet gives up its wire, which then hangs from its outlet.
            if (const std::optional<Link> link = m_graph.disconnect(port->ref)) {
                report(std::format("link removed: {} -> {}",
                                   outletName(*m_graph.find(link->from.node), link->from.port),
                                   inletName(*m_graph.find(link->to.node), link->to.port)));
                anchor = Port{.ref = link->from, .outlet = true};
            }
        }
        m_gesture = Wiring{.anchor = anchor, .pointer = position, .target = std::nullopt};
        invalidate();
        return coil::core::Reply::handled().capturePointer();
    }
    if (const Node* node = nodeAt(position)) {
        const NodeId id = node->id;
        std::vector<NodeId> next = m_selection;
        if (shift && isSelected(id)) {
            std::erase(next, id); // Shift on a selected node only deselects it.
            select(std::move(next));
            return coil::core::Reply::handled();
        }
        if (shift) {
            next.push_back(id);
        } else if (!isSelected(id)) {
            next = {id};
        }
        select(std::move(next));
        m_graph.raise(id);
        MovingNodes moving{.grab = position, .start = {}};
        for (const NodeId selected : m_selection) {
            moving.start.push_back(*m_graph.find(selected));
        }
        m_gesture = std::move(moving);
        invalidate();
        return coil::core::Reply::handled().capturePointer();
    }
    m_gesture = Marquee{.anchor = position,
                        .pointer = position,
                        .additive = shift,
                        .before = shift ? m_selection : std::vector<NodeId>{},
                        .pressed = m_selection};
    invalidate();
    return coil::core::Reply::handled().capturePointer();
}

coil::core::Reply NodeCanvas::onContextMenu(const coil::core::OpenContextMenu& request) {
    const Point position = request.position;
    if (m_skipMenu) {
        m_skipMenu = false;
        return coil::core::Reply::handled();
    }
    if (!m_onContextMenu) {
        return coil::core::Reply::unhandled();
    }
    CanvasMenuTarget target{.node = std::nullopt, .window = request.window, .position = position};
    if (const Node* node = nodeAt(position)) {
        target.node = node->id;
        if (!isSelected(node->id)) {
            select({node->id});
        }
    }
    m_onContextMenu(target);
    return coil::core::Reply::handled();
}

void NodeCanvas::onMove(Point position) {
    if (const auto* moving = std::get_if<MovingNodes>(&m_gesture)) {
        const Point by{.x = std::round(position.x - moving->grab.x),
                       .y = std::round(position.y - moving->grab.y)};
        for (const Node& start : moving->start) {
            static_cast<void>(m_graph.move(
                start.id, Point{.x = start.position.x + by.x, .y = start.position.y + by.y}));
        }
        invalidate();
    } else if (auto* wiring = std::get_if<Wiring>(&m_gesture)) {
        wiring->pointer = position;
        wiring->target = targetAt(wiring->anchor, position);
        invalidate();
    } else if (auto* marquee = std::get_if<Marquee>(&m_gesture)) {
        marquee->pointer = position;
        // The selection follows the rectangle live; it is reported on release.
        std::vector<NodeId> next = marquee->before;
        const Rect area = spanning(marquee->anchor, position);
        for (const Node& node : m_graph.nodes()) {
            if (intersects(area, nodeRect(node, origin())) &&
                std::ranges::find(next, node.id) == next.end()) {
                next.push_back(node.id);
            }
        }
        std::ranges::sort(next);
        m_selection = std::move(next);
        invalidate();
    } else if (auto* panning = std::get_if<Panning>(&m_gesture)) {
        const Point by{.x = position.x - panning->last.x, .y = position.y - panning->last.y};
        panning->travelled += std::hypot(by.x, by.y);
        panning->last = position;
        setScrollOffset(Point{.x = m_scroll.x - by.x, .y = m_scroll.y - by.y});
    } else if (const auto* minimap = std::get_if<MinimapDrag>(&m_gesture)) {
        jumpTo(minimap->map, position);
    }
}

void NodeCanvas::onRelease() {
    if (const auto* moving = std::get_if<MovingNodes>(&m_gesture)) {
        finishMove(*moving);
    } else if (const auto* wiring = std::get_if<Wiring>(&m_gesture)) {
        finishWire(*wiring);
    } else if (const auto* marquee = std::get_if<Marquee>(&m_gesture)) {
        finishMarquee(*marquee);
    } else if (const auto* panning = std::get_if<Panning>(&m_gesture)) {
        m_skipMenu = panning->button == coil::platform::PointerButton::Secondary &&
                     panning->travelled > kPanThreshold;
    }
    m_gesture = std::monostate{};
    invalidate();
}

void NodeCanvas::finishMove(const MovingNodes& moving) {
    if (moving.start.empty()) {
        return;
    }
    const Node& first = *m_graph.find(moving.start.front().id);
    const Point by{.x = first.position.x - moving.start.front().position.x,
                   .y = first.position.y - moving.start.front().position.y};
    if (by.x == 0.0F && by.y == 0.0F) {
        return;
    }
    if (moving.start.size() == 1) {
        report(std::format("node moved: {} to ({:.0f}, {:.0f})", nodeName(first), first.position.x,
                           first.position.y));
    } else {
        report(std::format("nodes moved: {} by ({:.0f}, {:.0f})", moving.start.size(), by.x, by.y));
    }
}

void NodeCanvas::finishMarquee(const Marquee& marquee) {
    if (m_selection == marquee.pressed) {
        return;
    }
    report(m_selection.empty() ? std::string{"selection cleared"}
                               : std::format("selected: {}", names(m_graph, m_selection)));
}

void NodeCanvas::finishWire(const Wiring& wiring) {
    if (!wiring.target) {
        return;
    }
    const PortRef outlet = wiring.anchor.outlet ? wiring.anchor.ref : wiring.target->ref;
    const PortRef inlet = wiring.anchor.outlet ? wiring.target->ref : wiring.anchor.ref;
    const std::optional<Link> previous = m_graph.linkInto(inlet);
    const Connection connection = m_graph.connect(outlet, inlet);
    if (connection != Connection::Made && connection != Connection::Replaced &&
        connection != Connection::Cycle) {
        return; // Nothing changed, and nothing worth telling.
    }
    const std::string names =
        std::format("{} -> {}", outletName(*m_graph.find(outlet.node), outlet.port),
                    inletName(*m_graph.find(inlet.node), inlet.port));
    if (connection == Connection::Cycle) {
        report(std::format("link refused: {} would close a loop", names));
    } else if (connection == Connection::Replaced && previous.has_value()) {
        report(std::format("link made: {} (replacing {})", names,
                           outletName(*m_graph.find(previous->from.node), previous->from.port)));
    } else {
        report(std::format("link made: {}", names));
    }
}

void NodeCanvas::report(std::string line) const {
    if (m_report) {
        m_report(std::move(line));
    }
}

void NodeCanvas::paintGrid(coil::render::Painter& painter) const {
    const Rect area = contentBounds();
    painter.fillRect(area, kBackground);
    // Lines on the canvas's multiples of kGridStep, so the grid moves with the view.
    const float shiftX = wrap(m_scroll.x, kGridStep);
    const float shiftY = wrap(m_scroll.y, kGridStep);
    const int columns = static_cast<int>((area.size.width + shiftX) / kGridStep);
    for (int i = 1; i <= columns; ++i) {
        painter.fillRect(
            Rect{.origin = {.x = area.left() + (static_cast<float>(i) * kGridStep) - shiftX,
                            .y = area.top()},
                 .size = {.width = 1.0F, .height = area.size.height}},
            kGridLine);
    }
    const int rows = static_cast<int>((area.size.height + shiftY) / kGridStep);
    for (int i = 1; i <= rows; ++i) {
        painter.fillRect(
            Rect{.origin = {.x = area.left(),
                            .y = area.top() + (static_cast<float>(i) * kGridStep) - shiftY},
                 .size = {.width = area.size.width, .height = 1.0F}},
            kGridLine);
    }
}

void NodeCanvas::paintNode(coil::render::Painter& painter, const Node& node, bool ghost) const {
    const Rect rect = nodeRect(node, origin());
    const KindTexts& texts =
        *std::next(m_texts.begin(), static_cast<std::ptrdiff_t>(kindIndex(node.kind)));
    painter.fillRoundedRect(rect, CornerRadii::all(kNodeRadius), faded(kNodeBody, ghost));
    painter.fillRoundedRect(
        Rect{.origin = rect.origin, .size = {.width = rect.size.width, .height = kNodeHeader}},
        CornerRadii{.topLeft = kNodeRadius, .topRight = kNodeRadius},
        faded(*std::next(kHeaders.begin(), static_cast<std::ptrdiff_t>(kindIndex(node.kind))),
              ghost));
    painter.strokeBorder(rect, CornerRadii::all(kNodeRadius), 1.0F, faded(kNodeBorder, ghost));
    if (!ghost && isSelected(node.id)) {
        painter.strokeBorder(rect, CornerRadii::all(kNodeRadius), 2.0F, kSelected);
    }
    painter.drawGlyphRun(Point{.x = rect.left() + kTextInset,
                               .y = rect.top() + ((kNodeHeader - texts.title.size.height) / 2.0F) +
                                    texts.title.baseline},
                         texts.title.run, faded(kNodeTitle, ghost));
    for (std::size_t i = 0; i < texts.inlets.size(); ++i) {
        const Point at = inletPoint(node, i, origin());
        const coil::render::MeasuredText& label = texts.inlets.at(i);
        painter.drawGlyphRun(
            Point{.x = at.x + kTextInset, .y = at.y - (label.size.height / 2.0F) + label.baseline},
            label.run, faded(kPortLabel, ghost));
        if (!ghost) {
            paintPort(painter, Port{.ref = {.node = node.id, .port = i}, .outlet = false}, at);
        }
    }
    for (std::size_t i = 0; i < texts.outlets.size(); ++i) {
        const Point at = outletPoint(node, i, origin());
        const coil::render::MeasuredText& label = texts.outlets.at(i);
        painter.drawGlyphRun(Point{.x = at.x - kTextInset - label.size.width,
                                   .y = at.y - (label.size.height / 2.0F) + label.baseline},
                             label.run, faded(kPortLabel, ghost));
        if (!ghost) {
            paintPort(painter, Port{.ref = {.node = node.id, .port = i}, .outlet = true}, at);
        }
    }
}

void NodeCanvas::paintPort(coil::render::Painter& painter, Port port, Point at) const {
    const auto* wiring = std::get_if<Wiring>(&m_gesture);
    Color color = kPortIdle;
    if (wiring != nullptr && (wiring->target == port || wiring->anchor == port)) {
        color = wiring->anchor == port ? kPendingWire : kTarget;
    } else if (port.outlet ? m_graph.feeds(port.ref) : m_graph.linkInto(port.ref).has_value()) {
        color = kWire;
    }
    fillDisc(painter, at, kPortRadius, color);
}

} // namespace viewport_demo
