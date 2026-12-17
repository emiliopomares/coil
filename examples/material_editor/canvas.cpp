#include "canvas.hpp"

#include "document.hpp"
#include "image_library.hpp"
#include "material_graph.hpp"
#include "node_layout.hpp"
#include "theme.hpp"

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
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace material_editor {

namespace {

using coil::core::Reply;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::render::Color;
using coil::render::CornerRadii;

/// How far from a port's centre a press still counts as on it, in window DIPs.
constexpr float kPortReach = 10.0F;
/// A wheel step multiplies the zoom by this.
constexpr float kZoomPerStep = 1.1F;
/// A secondary drag this long (DIPs) pans instead of asking for a menu.
constexpr float kPanThreshold = 4.0F;
constexpr float kGridStep = 24.0F;
constexpr Size kMinimapSize{.width = 168.0F, .height = 112.0F};
constexpr float kMinimapMargin = 10.0F;
constexpr Point kDuplicateOffset{.x = 24.0F, .y = 24.0F};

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

[[nodiscard]] Point middleOf(Rect rect) noexcept {
    return Point{.x = rect.left() + (rect.size.width / 2.0F),
                 .y = rect.top() + (rect.size.height / 2.0F)};
}

[[nodiscard]] float distance(Point a, Point b) noexcept {
    return std::hypot(a.x - b.x, a.y - b.y);
}

template <typename Spec>
[[nodiscard]] const Spec& specAt(std::span<const Spec> specs, std::size_t index) {
    return *std::next(specs.begin(), static_cast<std::ptrdiff_t>(index));
}

/// "Image #1" for an outlet, "Multiply #2.A" for an inlet.
[[nodiscard]] std::string portName(const MaterialGraph& graph, Port port) {
    const Node* const node = graph.find(port.node);
    if (node == nullptr) {
        return "?";
    }
    const std::span<const InletSpec> inlets = nodeSpec(node->kind).inlets;
    return port.inlet && *port.inlet < inlets.size()
               ? std::format("{}.{}", nodeName(*node), specAt(inlets, *port.inlet).name)
               : nodeName(*node);
}

/// Connects the two ports, whichever is the outlet.
[[nodiscard]] Connection connectPorts(MaterialGraph& graph, Port a, Port b) {
    const Port outlet = a.inlet ? b : a;
    const Port inlet = a.inlet ? a : b;
    if (!inlet.inlet) {
        return Connection::BadPort;
    }
    return graph.connect(outlet.node, inlet.node, *inlet.inlet);
}

/// The first port of `node` that a wire from `wire`, carrying `type`, can go to.
[[nodiscard]] std::optional<Port> firstFit(const Node& node, Port wire, ValueType type) {
    const NodeSpec spec = nodeSpec(node.kind);
    if (wire.inlet) {
        return spec.outlet == type ? std::optional{Port{.node = node.id, .inlet = std::nullopt}}
                                   : std::nullopt;
    }
    for (std::size_t inlet = 0; inlet < spec.inlets.size(); ++inlet) {
        if (specAt(spec.inlets, inlet).type == type) {
            return Port{.node = node.id, .inlet = inlet};
        }
    }
    return std::nullopt;
}

[[nodiscard]] Color portColor(ValueType type) noexcept {
    return type == ValueType::Uv ? theme::kUvPort : theme::kColorPort;
}

} // namespace

Color headerColor(NodeKind kind) noexcept {
    switch (familyOf(kind)) {
    case NodeFamily::Input:
        return Color::fromHex(0x2E7D32FFU);
    case NodeFamily::Math:
        return Color::fromHex(0x1565C0FFU);
    case NodeFamily::Uv:
        return Color::fromHex(0x6A1B9AFFU);
    case NodeFamily::Output:
        break;
    }
    return Color::fromHex(0xB23A48FFU);
}

std::string valueText(const ParamSpec& spec, float value) {
    return spec.whole ? std::format("{:.0f}", value) : std::format("{:.2f}", value);
}

MaterialCanvas::MaterialCanvas(coil::core::UiContext& context, Document& document,
                               const coil::render::TextShaper& shaper, coil::render::FontId font)
    : Widget(context)
    , m_document(&document)
    , m_shaper(&shaper)
    , m_font(font) {
    setFocusable(true); // So that shortcuts apply to it.
}

void MaterialCanvas::setRequests(CanvasRequests requests) {
    m_requests = std::move(requests);
}

void MaterialCanvas::setPreviews(
    std::function<std::optional<coil::render::SurfaceId>(NodeId)> previews) {
    m_previews = std::move(previews);
}

void MaterialCanvas::documentChanged() {
    const std::size_t before = m_selection.size();
    std::erase_if(m_selection, [this](NodeId id) { return graph().find(id) == nullptr; });
    if (m_selection.size() != before) {
        viewMoved();
    }
    invalidate();
}

void MaterialCanvas::viewMoved() {
    invalidate();
    if (m_requests.viewChanged) {
        m_requests.viewChanged();
    }
}

void MaterialCanvas::report(std::string line) const {
    if (m_requests.report) {
        m_requests.report(std::move(line));
    }
}

// ---- Selection and editing ----

bool MaterialCanvas::isSelected(NodeId id) const {
    return std::ranges::contains(m_selection, id);
}

void MaterialCanvas::select(std::vector<NodeId> nodes) {
    std::ranges::sort(nodes);
    if (nodes != m_selection) {
        m_selection = std::move(nodes);
        viewMoved();
    }
}

void MaterialCanvas::selectAll() {
    std::vector<NodeId> all;
    std::ranges::transform(graph().nodes(), std::back_inserter(all), &Node::id);
    select(std::move(all));
}

NodeId MaterialCanvas::addNode(NodeKind kind, Point at, std::optional<Port> wire) {
    NodeId added = 0;
    const std::optional<ValueType> type = wire ? typeOf(*wire) : std::nullopt;
    m_document->change("Add node", [&](MaterialGraph& edited) {
        const Size size = nodeSize(kind, m_showPreviews);
        added = edited.add(kind, Point{.x = std::round(at.x - (size.width / 2.0F)),
                                       .y = std::round(at.y - (size.height / 2.0F))});
        if (!type) {
            return;
        }
        const Node node = *edited.find(added);
        if (const std::optional<Port> port = firstFit(node, *wire, *type)) {
            // The wire's end stays where it was dropped.
            const Point end = port->inlet ? inletPoint(node, *port->inlet) : outletPoint(node);
            edited.move(added, Point{.x = std::round(node.position.x + at.x - end.x),
                                     .y = std::round(node.position.y + at.y - end.y)});
            static_cast<void>(connectPorts(edited, *wire, *port));
        }
    });
    select({added});
    report(std::format("added: {}", nodeName(*graph().find(added))));
    return added;
}

void MaterialCanvas::deleteSelection() {
    if (m_selection.empty()) {
        return;
    }
    const std::vector<NodeId> removed = m_selection;
    m_document->change(removed.size() == 1 ? "Delete node" : "Delete nodes",
                       [&removed](MaterialGraph& edited) {
                           for (const NodeId id : removed) {
                               edited.remove(id);
                           }
                       });
    report(std::format("deleted: {} node{}", removed.size(), removed.size() == 1 ? "" : "s"));
}

void MaterialCanvas::duplicateSelection() {
    if (m_selection.empty()) {
        return;
    }
    std::map<NodeId, NodeId> copies;
    m_document->change("Duplicate", [&](MaterialGraph& edited) {
        for (const NodeId id : m_selection) {
            Node copy = *edited.find(id);
            copy.position.x += kDuplicateOffset.x;
            copy.position.y += kDuplicateOffset.y;
            copies.emplace(id, edited.addCopy(copy));
        }
        const std::vector<Link> links = edited.links();
        for (const Link& each : links) {
            const auto from = copies.find(each.from);
            const auto to = copies.find(each.to);
            if (from != copies.end() && to != copies.end()) {
                static_cast<void>(edited.connect(from->second, to->second, each.inlet));
            }
        }
    });
    std::vector<NodeId> added;
    std::ranges::copy(copies | std::views::values, std::back_inserter(added));
    report(std::format("duplicated: {} node{}", added.size(), added.size() == 1 ? "" : "s"));
    select(std::move(added));
}

// ---- The view ----

CanvasView MaterialCanvas::view() const noexcept {
    return CanvasView{.corner = contentBounds().origin, .scroll = m_scroll, .zoom = m_zoom};
}

Point MaterialCanvas::middle() const noexcept {
    return view().toCanvas(middleOf(contentBounds()));
}

void MaterialCanvas::centreOn(Point canvas) {
    const Size size = contentBounds().size;
    m_scroll = Point{.x = canvas.x - (size.width / 2.0F / m_zoom),
                     .y = canvas.y - (size.height / 2.0F / m_zoom)};
    viewMoved();
}

void MaterialCanvas::setZoom(float zoom) {
    const Point kept = middle();
    m_zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
    centreOn(kept);
}

void MaterialCanvas::frameAll() {
    const std::optional<Rect> all = boundsOf(graph(), m_showPreviews);
    const Size size = contentBounds().size;
    if (!all || size.width <= 0.0F || size.height <= 0.0F) {
        return;
    }
    constexpr float kMargin = 40.0F;
    m_zoom = std::clamp(std::min(size.width / (all->size.width + (2.0F * kMargin)),
                                 size.height / (all->size.height + (2.0F * kMargin))),
                        kMinZoom, 1.0F);
    centreOn(middleOf(*all));
}

void MaterialCanvas::setShowsPreviews(bool shown) {
    if (shown != m_showPreviews) {
        m_showPreviews = shown;
        viewMoved();
    }
}

void MaterialCanvas::setShowsMinimap(bool shown) {
    if (shown != m_showMinimap) {
        m_showMinimap = shown;
        viewMoved();
    }
}

std::vector<NodeId> MaterialCanvas::visibleNodes() const {
    std::vector<NodeId> seen;
    const CanvasView now = view();
    for (const Node& node : graph().nodes()) {
        if (touches(now.toWindow(nodeRect(node, m_showPreviews)), contentBounds())) {
            seen.push_back(node.id);
        }
    }
    return seen;
}

std::optional<Rect> MaterialCanvas::minimapBounds() const {
    const Rect area = contentBounds();
    const CanvasView now = view();
    const bool allSeen = std::ranges::all_of(graph().nodes(), [&](const Node& node) {
        return holds(area, now.toWindow(nodeRect(node, m_showPreviews)));
    });
    if (!m_showMinimap || allSeen) {
        return std::nullopt;
    }
    return Rect{.origin = {.x = area.right() - kMinimapSize.width - kMinimapMargin,
                           .y = area.bottom() - kMinimapSize.height - kMinimapMargin},
                .size = kMinimapSize};
}

CanvasView MaterialCanvas::minimapMap() const {
    const Rect box = minimapBounds().value_or(Rect{});
    const Rect area = contentBounds();
    const Point seen = view().toCanvas(area.origin);
    const Rect nodes = boundsOf(graph(), m_showPreviews).value_or(Rect{.origin = seen, .size = {}});
    const Point low{.x = std::min(nodes.left(), seen.x), .y = std::min(nodes.top(), seen.y)};
    const Point high{.x = std::max(nodes.right(), seen.x + (area.size.width / m_zoom)),
                     .y = std::max(nodes.bottom(), seen.y + (area.size.height / m_zoom))};
    const float scale = std::min(box.size.width / std::max(high.x - low.x, 1.0F),
                                 box.size.height / std::max(high.y - low.y, 1.0F)) *
                        0.92F;
    // The middle of what is mapped goes to the middle of the box.
    return CanvasView{.corner = middleOf(box),
                      .scroll = {.x = (low.x + high.x) / 2.0F, .y = (low.y + high.y) / 2.0F},
                      .zoom = scale};
}

// ---- What is where ----

const Node* MaterialCanvas::nodeAt(Point window) const {
    const Point at = view().toCanvas(window);
    for (const Node& node : std::views::reverse(graph().nodes())) {
        if (contains(nodeRect(node, m_showPreviews), at)) {
            return &node;
        }
    }
    return nullptr;
}

std::optional<Port> MaterialCanvas::portAt(Point window) const {
    const CanvasView now = view();
    const auto near = [&](Point port) {
        return distance(now.toWindow(port), window) <= kPortReach;
    };
    for (const Node& node : std::views::reverse(graph().nodes())) {
        const NodeSpec spec = nodeSpec(node.kind);
        for (std::size_t inlet = 0; inlet < spec.inlets.size(); ++inlet) {
            if (near(inletPoint(node, inlet))) {
                return Port{.node = node.id, .inlet = inlet};
            }
        }
        if (spec.outlet && near(outletPoint(node))) {
            return Port{.node = node.id, .inlet = std::nullopt};
        }
        if (contains(nodeRect(node, m_showPreviews), now.toCanvas(window))) {
            return std::nullopt; // A node on top hides the ports under it.
        }
    }
    return std::nullopt;
}

std::optional<MaterialCanvas::Field> MaterialCanvas::fieldAt(Point window) const {
    const Node* const node = nodeAt(window);
    if (node == nullptr) {
        return std::nullopt;
    }
    const Point at = view().toCanvas(window);
    for (std::size_t index = 0; index < fieldCount(node->kind); ++index) {
        if (contains(fieldRect(*node, index), at)) {
            return Field{.node = node->id, .index = index};
        }
    }
    return std::nullopt;
}

Point MaterialCanvas::portPoint(Port port) const {
    const Node* const node = graph().find(port.node);
    if (node == nullptr) {
        return {};
    }
    return view().toWindow(port.inlet ? inletPoint(*node, *port.inlet) : outletPoint(*node));
}

std::optional<ValueType> MaterialCanvas::typeOf(Port port) const {
    const Node* const node = graph().find(port.node);
    if (node == nullptr) {
        return std::nullopt;
    }
    const NodeSpec spec = nodeSpec(node->kind);
    return port.inlet ? std::optional{specAt(spec.inlets, *port.inlet).type} : spec.outlet;
}

bool MaterialCanvas::fit(Port a, Port b) const {
    // Tried on a copy: the graph knows about types and loops.
    MaterialGraph trial = graph();
    if (a.inlet.has_value() == b.inlet.has_value()) {
        return false;
    }
    const Connection outcome = connectPorts(trial, a, b);
    return outcome == Connection::Made || outcome == Connection::Replaced ||
           outcome == Connection::Exists;
}

// ---- Input ----

Reply MaterialCanvas::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        return onDown(*down);
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        if (std::holds_alternative<std::monostate>(m_gesture)) {
            return Reply::unhandled();
        }
        onMove(move->position);
        return Reply::handled();
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent)) {
        if (std::holds_alternative<std::monostate>(m_gesture)) {
            return Reply::unhandled();
        }
        onMove(up->position);
        onRelease(up->window, up->position);
        return Reply::handled().releasePointer();
    }
    if (const auto* scroll = std::get_if<coil::core::Scroll>(&intent)) {
        onScroll(*scroll);
        return Reply::handled();
    }
    if (const auto* menu = std::get_if<coil::core::OpenContextMenu>(&intent)) {
        return onMenu(*menu);
    }
    if (const auto* drop = std::get_if<coil::core::DropFiles>(&intent)) {
        onDrop(*drop);
        return Reply::handled();
    }
    return Reply::unhandled();
}

Reply MaterialCanvas::onDown(const coil::core::PointerDown& down) {
    using coil::platform::PointerButton;
    if (!std::holds_alternative<std::monostate>(m_gesture)) {
        return Reply::handled(); // One gesture at a time.
    }
    m_skipMenu = false;
    if (down.button == PointerButton::Middle || down.button == PointerButton::Secondary) {
        m_gesture = Panning{.last = down.position};
        return Reply::handled().capturePointer();
    }
    if (down.button != PointerButton::Primary) {
        return Reply::unhandled();
    }
    return onPress(down.position, down.modifiers.shift);
}

Reply MaterialCanvas::onPress(Point window, bool shift) {
    if (const std::optional<Rect> box = minimapBounds(); box && contains(*box, window)) {
        m_gesture = MinimapDrag{.map = minimapMap()};
        onMove(window);
        return Reply::handled().capturePointer();
    }
    if (const std::optional<Port> port = portAt(window)) {
        return pressPort(*port, window);
    }
    if (const std::optional<Field> field = fieldAt(window)) {
        return pressField(*field, window);
    }
    if (const Node* const node = nodeAt(window)) {
        return pressNode(node->id, window, shift);
    }
    const Point at = view().toCanvas(window);
    m_gesture =
        Marquee{.anchor = at, .pointer = at, .before = shift ? m_selection : std::vector<NodeId>{}};
    return Reply::handled().capturePointer();
}

Reply MaterialCanvas::pressPort(Port port, Point window) {
    Wiring wiring{.anchor = port, .pointer = window, .target = std::nullopt, .pickedUp = false};
    m_document->begin();
    if (port.inlet) {
        if (const std::optional<Link> link = graph().linkInto(port.node, *port.inlet)) {
            // A connected inlet gives up its wire, which then hangs from its outlet.
            m_document->adjust(
                [link](MaterialGraph& edited) { edited.disconnect(link->to, link->inlet); });
            wiring.anchor = Port{.node = link->from, .inlet = std::nullopt};
            wiring.pickedUp = true;
        }
    }
    m_gesture = wiring;
    invalidate();
    return Reply::handled().capturePointer();
}

Reply MaterialCanvas::pressField(Field field, Point window) {
    select({field.node});
    if (const Node* const node = graph().find(field.node);
        node != nullptr && node->kind == NodeKind::Image) {
        if (m_requests.chooseImage) {
            m_requests.chooseImage(field.node);
        }
        return Reply::handled();
    }
    const Sliding sliding{.node = field.node, .param = field.index};
    m_gesture = sliding;
    m_document->begin();
    slide(sliding, window);
    return Reply::handled().capturePointer();
}

Reply MaterialCanvas::pressNode(NodeId id, Point window, bool shift) {
    std::vector<NodeId> next = m_selection;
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
    Moving moving{.grab = view().toCanvas(window), .start = {}};
    for (const NodeId selected : m_selection) {
        moving.start.push_back(*graph().find(selected));
    }
    m_gesture = std::move(moving);
    m_document->begin();
    return Reply::handled().capturePointer();
}

void MaterialCanvas::slide(const Sliding& sliding, Point window) {
    const Node* const node = graph().find(sliding.node);
    if (node == nullptr) {
        return;
    }
    const ParamSpec& spec = specAt(nodeSpec(node->kind).params, sliding.param);
    const Rect track = view().toWindow(fieldRect(*node, sliding.param));
    const float along =
        std::clamp((window.x - track.left()) / std::max(track.size.width, 1.0F), 0.0F, 1.0F);
    const float value = std::lerp(spec.minimum, spec.maximum, along);
    m_document->adjust(
        [&](MaterialGraph& edited) { edited.setParam(sliding.node, sliding.param, value); });
}

void MaterialCanvas::onMove(Point window) {
    const Point at = view().toCanvas(window);
    if (const auto* moving = std::get_if<Moving>(&m_gesture)) {
        const Point by{.x = std::round(at.x - moving->grab.x),
                       .y = std::round(at.y - moving->grab.y)};
        m_document->adjust([&](MaterialGraph& edited) {
            for (const Node& start : moving->start) {
                edited.move(start.id,
                            Point{.x = start.position.x + by.x, .y = start.position.y + by.y});
            }
        });
    } else if (auto* wiring = std::get_if<Wiring>(&m_gesture)) {
        wiring->pointer = window;
        const std::optional<Port> port = portAt(window);
        wiring->target = port && fit(wiring->anchor, *port) ? port : std::nullopt;
        invalidate();
    } else if (auto* marquee = std::get_if<Marquee>(&m_gesture)) {
        marquee->pointer = at;
        std::vector<NodeId> next = marquee->before;
        const Rect area = spanning(marquee->anchor, at);
        for (const Node& node : graph().nodes()) {
            if (touches(area, nodeRect(node, m_showPreviews)) &&
                !std::ranges::contains(next, node.id)) {
                next.push_back(node.id);
            }
        }
        select(std::move(next));
        invalidate();
    } else if (auto* panning = std::get_if<Panning>(&m_gesture)) {
        const Point by{.x = window.x - panning->last.x, .y = window.y - panning->last.y};
        panning->travelled += std::hypot(by.x, by.y);
        panning->last = window;
        m_scroll = Point{.x = m_scroll.x - (by.x / m_zoom), .y = m_scroll.y - (by.y / m_zoom)};
        viewMoved();
    } else if (const auto* sliding = std::get_if<Sliding>(&m_gesture)) {
        slide(*sliding, window);
    } else if (const auto* minimap = std::get_if<MinimapDrag>(&m_gesture)) {
        centreOn(minimap->map.toCanvas(window));
    }
}

void MaterialCanvas::link(Port a, Port b) {
    m_document->adjust(
        [&](MaterialGraph& edited) { static_cast<void>(connectPorts(edited, a, b)); });
    const Port outlet = a.inlet ? b : a;
    const Port inlet = a.inlet ? a : b;
    report(std::format("linked: {} -> {}", portName(graph(), outlet), portName(graph(), inlet)));
}

void MaterialCanvas::onRelease(coil::platform::WindowId windowId, Point window) {
    const auto gesture = std::exchange(m_gesture, std::monostate{});
    invalidate();
    if (const auto* moving = std::get_if<Moving>(&gesture)) {
        m_document->commit(moving->start.size() == 1 ? "Move node" : "Move nodes");
    } else if (const auto* wiring = std::get_if<Wiring>(&gesture)) {
        if (wiring->target) {
            link(wiring->anchor, *wiring->target);
        }
        m_document->commit(wiring->target ? "Connect" : "Disconnect");
        if (!wiring->target && !wiring->pickedUp && nodeAt(window) == nullptr &&
            m_requests.addNodeMenu) {
            m_requests.addNodeMenu(windowId, window, wiring->anchor);
        }
    } else if (const auto* sliding = std::get_if<Sliding>(&gesture)) {
        const Node* const node = graph().find(sliding->node);
        const std::string_view name =
            node != nullptr ? specAt(nodeSpec(node->kind).params, sliding->param).name : "setting";
        m_document->commit(std::format("Set {}", name));
    } else if (const auto* panning = std::get_if<Panning>(&gesture)) {
        m_skipMenu = panning->travelled > kPanThreshold;
    }
}

void MaterialCanvas::onScroll(const coil::core::Scroll& scroll) {
    const Point kept = view().toCanvas(scroll.position);
    m_zoom = std::clamp(m_zoom * std::pow(kZoomPerStep, scroll.deltaY), kMinZoom, kMaxZoom);
    const Point corner = contentBounds().origin;
    m_scroll = Point{.x = kept.x - ((scroll.position.x - corner.x) / m_zoom),
                     .y = kept.y - ((scroll.position.y - corner.y) / m_zoom)};
    viewMoved();
}

Reply MaterialCanvas::onMenu(const coil::core::OpenContextMenu& request) {
    if (std::exchange(m_skipMenu, false)) {
        return Reply::handled();
    }
    if (const Node* const node = nodeAt(request.position)) {
        if (!isSelected(node->id)) {
            select({node->id});
        }
        if (m_requests.nodeMenu) {
            m_requests.nodeMenu(request.window, request.position);
        }
    } else if (m_requests.addNodeMenu) {
        m_requests.addNodeMenu(request.window, request.position, std::nullopt);
    }
    return Reply::handled();
}

void MaterialCanvas::onDrop(const coil::core::DropFiles& drop) const {
    if (!m_requests.dropFiles) {
        return;
    }
    const Node* const under = nodeAt(drop.position);
    const bool onImage = under != nullptr && under->kind == NodeKind::Image;
    m_requests.dropFiles(drop.paths, view().toCanvas(drop.position),
                         onImage ? std::optional{under->id} : std::nullopt);
}

std::optional<coil::platform::CursorShape> MaterialCanvas::cursor(Point position) const {
    using coil::platform::CursorShape;
    if (std::holds_alternative<Panning>(m_gesture)) {
        return CursorShape::Move;
    }
    if (const std::optional<Rect> box = minimapBounds(); box && contains(*box, position)) {
        return CursorShape::PointingHand;
    }
    if (portAt(position)) {
        return CursorShape::PointingHand;
    }
    if (const std::optional<Field> field = fieldAt(position)) {
        const Node* const node = graph().find(field->node);
        return node != nullptr && node->kind == NodeKind::Image ? CursorShape::PointingHand
                                                                : CursorShape::ResizeHorizontal;
    }
    return std::nullopt;
}

// ---- Painting ----

Size MaterialCanvas::measureContent(const coil::layout::BoxConstraints& constraints) {
    return constraints.constrain(
        Size{.width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 800.0F,
             .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 600.0F});
}

const TextCache& MaterialCanvas::texts() const {
    const int halves = static_cast<int>(std::lround(kFontSize * m_zoom * 2.0F));
    return m_texts
        .try_emplace(halves, *m_shaper, m_font, static_cast<float>(std::max(halves, 1)) / 2.0F)
        .first->second;
}

void MaterialCanvas::paintText(coil::render::Painter& painter, std::string_view text, Rect row,
                               float align, Color color) const {
    constexpr float kLeastReadable = 5.0F;
    if (kFontSize * m_zoom < kLeastReadable) {
        return;
    }
    const coil::render::MeasuredText* line = texts().text(text);
    std::string shortened{text};
    while (line != nullptr && line->size.width > row.size.width && shortened.size() > 4) {
        // Too long: the end gives way, whole UTF-8 characters at a time.
        shortened.resize(shortened.size() - (shortened.ends_with("…") ? 4 : 1));
        while (!shortened.empty() &&
               (static_cast<unsigned char>(shortened.back()) & 0xC0U) == 0x80U) {
            shortened.pop_back();
        }
        shortened += "…";
        line = texts().text(shortened);
    }
    if (line == nullptr) {
        return;
    }
    const Point at{.x = row.left() + ((row.size.width - line->size.width) * align),
                   .y =
                       row.top() + ((row.size.height - line->size.height) / 2.0F) + line->baseline};
    painter.drawGlyphRun(at, line->run, color);
}

void MaterialCanvas::paintGrid(coil::render::Painter& painter) const {
    const Rect area = contentBounds();
    const CanvasView now = view();
    const float step = m_zoom < 0.5F ? kGridStep * 4.0F : kGridStep;
    const Point first{.x = std::ceil(m_scroll.x / step), .y = std::ceil(m_scroll.y / step)};
    const auto columns = static_cast<int>(area.size.width / (step * m_zoom)) + 1;
    const auto lines = static_cast<int>(area.size.height / (step * m_zoom)) + 1;
    for (int i = 0; i < columns; ++i) {
        const float x = now.toWindow(Point{.x = (first.x + static_cast<float>(i)) * step}).x;
        painter.fillRect(Rect{.origin = {.x = std::round(x), .y = area.top()},
                              .size = {.width = 1.0F, .height = area.size.height}},
                         theme::kGridLine);
    }
    for (int i = 0; i < lines; ++i) {
        const float y =
            now.toWindow(Point{.x = 0.0F, .y = (first.y + static_cast<float>(i)) * step}).y;
        painter.fillRect(Rect{.origin = {.x = area.left(), .y = std::round(y)},
                              .size = {.width = area.size.width, .height = 1.0F}},
                         theme::kGridLine);
    }
}

void MaterialCanvas::paintWire(coil::render::Painter& painter, Point from, Point to,
                               Color color) const {
    // Curved in canvas units, so that a wire keeps its shape at any zoom.
    const CanvasView now = view();
    const std::array<Point, 4> curve = wireCurve(now.toCanvas(from), now.toCanvas(to));
    coil::render::Path path;
    path.moveTo(now.toWindow(curve.at(0)))
        .cubicTo(now.toWindow(curve.at(1)), now.toWindow(curve.at(2)), now.toWindow(curve.at(3)));
    painter.strokePath(path,
                       coil::render::StrokeStyle{.width = std::max(3.0F * m_zoom, 1.25F),
                                                 .cap = coil::render::LineCap::Round,
                                                 .join = coil::render::LineJoin::Round},
                       color);
}

void MaterialCanvas::paintWires(coil::render::Painter& painter) const {
    for (const Link& each : graph().links()) {
        const Port from{.node = each.from, .inlet = std::nullopt};
        paintWire(painter, portPoint(from), portPoint(Port{.node = each.to, .inlet = each.inlet}),
                  portColor(typeOf(from).value_or(ValueType::Color)));
    }
}

void MaterialCanvas::paintPort(coil::render::Painter& painter, Port port) const {
    const Color color = portColor(typeOf(port).value_or(ValueType::Color));
    const bool used = port.inlet ? graph().linkInto(port.node, *port.inlet).has_value()
                                 : graph().feeds(port.node);
    const auto* wiring = std::get_if<Wiring>(&m_gesture);
    const Point at = portPoint(port);
    const float radius = kPortRadius * m_zoom;
    const auto disc = [&](float r, Color fill) {
        painter.fillRoundedRect(Rect{.origin = {.x = at.x - r, .y = at.y - r},
                                     .size = {.width = 2.0F * r, .height = 2.0F * r}},
                                CornerRadii::all(r), fill);
    };
    if (wiring != nullptr && (port == wiring->anchor || wiring->target == port)) {
        disc(radius * 1.25F, port == wiring->anchor ? theme::kPending : theme::kTarget);
        return;
    }
    // Connected ports are full; free ones are rings.
    disc(radius, color);
    if (!used) {
        disc(radius * 0.55F, theme::kField);
    }
}

void MaterialCanvas::paintPorts(coil::render::Painter& painter, const Node& node) const {
    const NodeSpec spec = nodeSpec(node.kind);
    const auto label = [&](Point port, std::string_view text, float align) {
        const Rect row{
            .origin = {.x = node.position.x + kNodePadding, .y = port.y - (kRowHeight / 2.0F)},
            .size = {.width = kPreviewSide, .height = kRowHeight}};
        paintText(painter, text, view().toWindow(row), align, theme::kLabel);
    };
    for (std::size_t inlet = 0; inlet < spec.inlets.size(); ++inlet) {
        label(inletPoint(node, inlet), specAt(spec.inlets, inlet).name, 0.0F);
        paintPort(painter, Port{.node = node.id, .inlet = inlet});
    }
    if (spec.outlet) {
        label(outletPoint(node), *spec.outlet == ValueType::Uv ? "UV" : "Color", 1.0F);
        paintPort(painter, Port{.node = node.id, .inlet = std::nullopt});
    }
}

void MaterialCanvas::paintFields(coil::render::Painter& painter, const Node& node) const {
    const CornerRadii round = CornerRadii::all(4.0F * m_zoom);
    const auto inset = [this](Rect rect) {
        const float by = 6.0F * m_zoom;
        return Rect{.origin = {.x = rect.left() + by, .y = rect.top()},
                    .size = {.width = std::max(rect.size.width - (2.0F * by), 0.0F),
                             .height = rect.size.height}};
    };
    if (node.kind == NodeKind::Image) {
        const Rect button = view().toWindow(fieldRect(node, 0));
        const Picture* const picture = m_document->library().find(node.image);
        painter.fillRoundedRect(button, round, theme::kPressed);
        paintText(painter,
                  picture != nullptr ? fileNameOf(picture->path) : std::string_view{"Choose PNG…"},
                  inset(button), 0.5F, theme::kText);
        return;
    }
    const std::span<const ParamSpec> params = nodeSpec(node.kind).params;
    for (std::size_t index = 0; index < params.size(); ++index) {
        const ParamSpec& spec = specAt(params, index);
        const float value = node.params.at(index);
        const Rect track = view().toWindow(fieldRect(node, index));
        painter.fillRoundedRect(track, round, theme::kField);
        Rect filled = track;
        filled.size.width *= (value - spec.minimum) / (spec.maximum - spec.minimum);
        painter.pushClip(filled);
        painter.fillRoundedRect(track, round, theme::kFieldFill);
        painter.popClip();
        paintText(painter, spec.name, inset(track), 0.0F, theme::kLabel);
        paintText(painter, valueText(spec, value), inset(track), 1.0F, theme::kText);
    }
}

void MaterialCanvas::paintNode(coil::render::Painter& painter, const Node& node) const {
    const Rect rect = view().toWindow(nodeRect(node, m_showPreviews));
    if (!touches(rect, contentBounds())) {
        return;
    }
    const float radius = kNodeRadius * m_zoom;
    painter.fillRoundedRect(rect, CornerRadii::all(radius), theme::kNodeBody);
    const Rect header{.origin = rect.origin,
                      .size = {.width = rect.size.width, .height = kHeaderHeight * m_zoom}};
    painter.fillRoundedRect(header, CornerRadii{.topLeft = radius, .topRight = radius},
                            headerColor(node.kind));
    const Rect title{.origin = {.x = header.left() + (kNodePadding * m_zoom), .y = header.top()},
                     .size = {.width = kPreviewSide * m_zoom, .height = header.size.height}};
    paintText(painter, nodeSpec(node.kind).title, title, 0.0F, theme::kTitle);
    if (isSelected(node.id)) {
        painter.strokeBorder(rect, CornerRadii::all(radius), 2.0F, theme::kAccent);
    } else {
        painter.strokeBorder(rect, CornerRadii::all(radius), 1.0F, theme::kBorder);
    }
    paintFields(painter, node);
    if (m_showPreviews) {
        const Rect preview = view().toWindow(previewRect(node));
        painter.fillRect(preview, theme::kField);
        if (const std::optional<coil::render::SurfaceId> surface =
                m_previews ? m_previews(node.id) : std::nullopt) {
            painter.drawSurface(preview, *surface);
        }
    }
    paintPorts(painter, node);
}

void MaterialCanvas::paintMinimap(coil::render::Painter& painter) const {
    const std::optional<Rect> box = minimapBounds();
    if (!box) {
        return;
    }
    const CornerRadii round = CornerRadii::all(4.0F);
    const CanvasView map = minimapMap();
    painter.fillRoundedRect(*box, round, theme::kMinimap);
    painter.pushClip(*box);
    for (const Node& node : graph().nodes()) {
        painter.fillRect(map.toWindow(nodeRect(node, m_showPreviews)),
                         isSelected(node.id) ? theme::kAccent : headerColor(node.kind));
    }
    const Size size = contentBounds().size;
    const Rect seen =
        map.toWindow(Rect{.origin = m_scroll,
                          .size = {.width = size.width / m_zoom, .height = size.height / m_zoom}});
    painter.strokeBorder(seen, CornerRadii{}, 1.0F, theme::kText);
    painter.popClip();
    painter.strokeBorder(*box, round, 1.0F, theme::kBorder);
}

void MaterialCanvas::paint(coil::render::Painter& painter) const {
    painter.fillRect(bounds(), theme::kCanvas);
    painter.pushClip(contentBounds());
    paintGrid(painter);
    paintWires(painter);
    for (const Node& node : graph().nodes()) {
        paintNode(painter, node);
    }
    if (const auto* wiring = std::get_if<Wiring>(&m_gesture)) {
        const Point anchor = portPoint(wiring->anchor);
        const Point free = wiring->target ? portPoint(*wiring->target) : wiring->pointer;
        paintWire(painter, wiring->anchor.inlet ? free : anchor,
                  wiring->anchor.inlet ? anchor : free, theme::kPending);
    }
    if (const auto* marquee = std::get_if<Marquee>(&m_gesture)) {
        const Rect area = view().toWindow(spanning(marquee->anchor, marquee->pointer));
        painter.fillRect(area, theme::kMarquee);
        painter.strokeBorder(area, CornerRadii{}, 1.0F, theme::kAccent);
    }
    paintMinimap(painter);
    painter.popClip();
}

coil::core::AutomationInfo MaterialCanvas::automationInfo() const {
    return coil::core::AutomationInfo{.role = coil::core::AutomationRole::Panel,
                                      .name = "Material graph",
                                      .state = {},
                                      .actions = {}};
}

} // namespace material_editor
