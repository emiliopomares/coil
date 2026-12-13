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
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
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
constexpr float kGridStep = 24.0F;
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

/// A wire from an outlet at `from` to an inlet at `to`: discs close enough to read as a line.
void paintWire(coil::render::Painter& painter, Point from, Point to, Color color) {
    for (const Point point : wirePoints(from, to, kWireSpacing)) {
        fillDisc(painter, point, kWireWidth / 2.0F, color);
    }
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

coil::core::Reply NodeCanvas::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        if (down->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        return onPress(down->position);
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        if (std::holds_alternative<std::monostate>(m_gesture)) {
            return coil::core::Reply::unhandled();
        }
        onMove(move->position);
        return coil::core::Reply::handled();
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent);
        up != nullptr && up->button == coil::platform::PointerButton::Primary &&
        !std::holds_alternative<std::monostate>(m_gesture)) {
        onMove(up->position);
        onRelease();
        return coil::core::Reply::handled().releasePointer();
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
}

Point NodeCanvas::origin() const {
    return contentBounds().origin;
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

coil::core::Reply NodeCanvas::onPress(Point position) {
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
        const Rect rect = nodeRect(*node, origin());
        m_gesture =
            MovingNode{.node = node->id,
                       .grab = {.x = position.x - rect.left(), .y = position.y - rect.top()},
                       .start = node->position};
        m_graph.raise(node->id);
        invalidate();
        return coil::core::Reply::handled().capturePointer();
    }
    return coil::core::Reply::unhandled();
}

void NodeCanvas::onMove(Point position) {
    if (const auto* moving = std::get_if<MovingNode>(&m_gesture)) {
        const Point corner = origin();
        const bool moved = m_graph.move(
            moving->node, Point{.x = std::round(position.x - corner.x - moving->grab.x),
                                .y = std::round(position.y - corner.y - moving->grab.y)});
        COIL_EXPECTS(moved); // Nodes are never removed.
        invalidate();
    } else if (auto* wiring = std::get_if<Wiring>(&m_gesture)) {
        wiring->pointer = position;
        wiring->target = targetAt(wiring->anchor, position);
        invalidate();
    }
}

void NodeCanvas::onRelease() {
    if (const auto* moving = std::get_if<MovingNode>(&m_gesture)) {
        const Node& node = *m_graph.find(moving->node);
        if (node.position != moving->start) {
            report(std::format("node moved: {} to ({:.0f}, {:.0f})", nodeName(node),
                               node.position.x, node.position.y));
        }
    } else if (const auto* wiring = std::get_if<Wiring>(&m_gesture)) {
        finishWire(*wiring);
    }
    m_gesture = std::monostate{};
    invalidate();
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
    const int columns = static_cast<int>(area.size.width / kGridStep);
    for (int i = 1; i <= columns; ++i) {
        painter.fillRect(Rect{.origin = {.x = area.left() + (static_cast<float>(i) * kGridStep),
                                         .y = area.top()},
                              .size = {.width = 1.0F, .height = area.size.height}},
                         kGridLine);
    }
    const int rows = static_cast<int>(area.size.height / kGridStep);
    for (int i = 1; i <= rows; ++i) {
        painter.fillRect(Rect{.origin = {.x = area.left(),
                                         .y = area.top() + (static_cast<float>(i) * kGridStep)},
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
