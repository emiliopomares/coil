#include "canvas.hpp"

#include "document.hpp"
#include "image_library.hpp"
#include "material_graph.hpp"
#include "node_layout.hpp"
#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/graph_canvas.hpp>

#include <algorithm>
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
#include <vector>

namespace material_editor {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::render::Color;
using coil::render::CornerRadii;
using coil::widgets::GraphEdit;
using coil::widgets::GraphMove;
using coil::widgets::GraphNode;
using coil::widgets::GraphPort;

constexpr Point kDuplicateOffset{.x = 24.0F, .y = 24.0F};

[[nodiscard]] bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() && point.x < rect.right() &&
           point.y < rect.bottom();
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

/// A port's centre, from its node's corner.
[[nodiscard]] Point portOffset(Port port) noexcept {
    const auto row = static_cast<float>(port.inlet.value_or(0));
    return Point{.x = port.inlet ? 0.0F : kNodeWidth,
                 .y = kHeaderHeight + ((row + 0.5F) * kRowHeight)};
}

/// A canvas port as the material has it, whose nodes have one outlet.
[[nodiscard]] Port materialPort(GraphPort port) noexcept {
    return Port{.node = port.node,
                .inlet = port.isOutlet ? std::nullopt : std::optional{port.index}};
}

[[nodiscard]] GraphNode shown(const Node& node, bool preview) {
    const NodeSpec spec = nodeSpec(node.kind);
    GraphNode made{.id = node.id,
                   .position = node.position,
                   .width = kNodeWidth,
                   .title = std::string{spec.title},
                   .header = headerColor(node.kind),
                   .inlets = {},
                   .outlets = {},
                   .bodyHeight = bodyHeight(node.kind, preview)};
    made.inlets.reserve(spec.inlets.size());
    for (const InletSpec& inlet : spec.inlets) {
        made.inlets.push_back({.label = std::string{inlet.name}, .color = portColor(inlet.type)});
    }
    if (spec.outlet) {
        made.outlets.push_back({.label = *spec.outlet == ValueType::Uv ? "UV" : "Color",
                                .color = portColor(*spec.outlet)});
    }
    return made;
}

[[nodiscard]] coil::widgets::GraphCanvasStyle canvasStyle(coil::render::FontId font) {
    coil::widgets::GraphCanvasStyle style;
    style.text = {.font = font, .size = MaterialCanvas::kFontSize, .color = theme::kLabel};
    style.title = theme::kTitle;
    style.background = theme::kCanvas;
    style.grid = theme::kGridLine;
    style.node = theme::kNodeBody;
    style.border = theme::kBorder;
    style.selected = theme::kAccent;
    style.freePort = theme::kField;
    style.pendingWire = theme::kPending;
    style.target = theme::kTarget;
    style.minimap = theme::kMinimap;
    style.minimapView = theme::kText;
    style.headerHeight = kHeaderHeight;
    style.rowHeight = kRowHeight;
    style.padding = kNodePadding;
    style.bottomPadding = kBottomPadding;
    return style;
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
    : GraphCanvas(context, shaper, canvasStyle(font))
    , m_document(&document) {
    setFocusable(true); // So that shortcuts apply to it.
    documentChanged();
}

void MaterialCanvas::setRequests(CanvasRequests requests) {
    m_requests = std::move(requests);
}

void MaterialCanvas::setPreviews(
    std::function<std::optional<coil::render::SurfaceId>(NodeId)> previews) {
    m_previews = std::move(previews);
}

void MaterialCanvas::documentChanged() {
    coil::widgets::Graph graph;
    graph.nodes.reserve(material().nodes().size());
    for (const Node& node : material().nodes()) {
        graph.nodes.push_back(shown(node, m_showPreviews));
    }
    graph.links.reserve(material().links().size());
    for (const Link& link : material().links()) {
        graph.links.push_back({.outlet = {.node = link.from, .index = 0, .isOutlet = true},
                               .inlet = {.node = link.to, .index = link.inlet, .isOutlet = false}});
    }
    setGraph(std::move(graph));
}

void MaterialCanvas::setShowsPreviews(bool shown) {
    if (shown != m_showPreviews) {
        m_showPreviews = shown;
        documentChanged();
        viewChanged();
    }
}

void MaterialCanvas::viewChanged() {
    if (m_requests.viewChanged) {
        m_requests.viewChanged();
    }
}

void MaterialCanvas::report(std::string line) const {
    if (m_requests.report) {
        m_requests.report(std::move(line));
    }
}

// ---- Editing ----

NodeId MaterialCanvas::addNode(NodeKind kind, Point at, std::optional<Port> wire) {
    NodeId added = 0;
    const std::optional<ValueType> type = wire ? typeOf(*wire) : std::nullopt;
    m_document->change("Add node", [&](MaterialGraph& edited) {
        const Size size = material_editor::nodeSize(kind, m_showPreviews);
        added = edited.add(kind, Point{.x = std::round(at.x - (size.width / 2.0F)),
                                       .y = std::round(at.y - (size.height / 2.0F))});
        if (!type) {
            return;
        }
        const Node node = *edited.find(added);
        if (const std::optional<Port> port = firstFit(node, *wire, *type)) {
            // The wire's end stays where it was dropped.
            const Point end = portOffset(*port);
            edited.move(added, Point{.x = std::round(at.x - end.x), .y = std::round(at.y - end.y)});
            static_cast<void>(connectPorts(edited, *wire, *port));
        }
    });
    select({added});
    report(std::format("added: {}", nodeName(*material().find(added))));
    return added;
}

void MaterialCanvas::deleteSelection() {
    if (selection().empty()) {
        return;
    }
    const std::vector<NodeId> removed = selection();
    m_document->change(removed.size() == 1 ? "Delete node" : "Delete nodes",
                       [&removed](MaterialGraph& edited) {
                           for (const NodeId id : removed) {
                               edited.remove(id);
                           }
                       });
    report(std::format("deleted: {} node{}", removed.size(), removed.size() == 1 ? "" : "s"));
}

void MaterialCanvas::duplicateSelection() {
    if (selection().empty()) {
        return;
    }
    std::map<NodeId, NodeId> copies;
    m_document->change("Duplicate", [&](MaterialGraph& edited) {
        for (const NodeId id : selection()) {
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

void MaterialCanvas::editBegins() {
    m_document->begin();
}

void MaterialCanvas::editEnds(GraphEdit edit) {
    switch (edit) {
    case GraphEdit::Move:
        m_document->commit(selection().size() == 1 ? "Move node" : "Move nodes");
        break;
    case GraphEdit::Connect:
        m_document->commit("Connect");
        break;
    case GraphEdit::Disconnect:
        m_document->commit("Disconnect");
        break;
    }
}

void MaterialCanvas::moveNodes(std::span<const GraphMove> moves) {
    m_document->adjust([moves](MaterialGraph& edited) {
        for (const GraphMove& move : moves) {
            edited.move(move.node, move.position);
        }
    });
}

bool MaterialCanvas::canConnect(GraphPort outlet, GraphPort inlet) const {
    // Tried on a copy: the graph knows about types and loops.
    MaterialGraph trial = material();
    const Connection outcome = trial.connect(outlet.node, inlet.node, inlet.index);
    return outcome == Connection::Made || outcome == Connection::Replaced ||
           outcome == Connection::Exists;
}

void MaterialCanvas::connect(GraphPort outlet, GraphPort inlet) {
    m_document->adjust([outlet, inlet](MaterialGraph& edited) {
        static_cast<void>(edited.connect(outlet.node, inlet.node, inlet.index));
    });
    report(std::format("linked: {} -> {}", portName(material(), materialPort(outlet)),
                       portName(material(), materialPort(inlet))));
}

void MaterialCanvas::disconnect(GraphPort inlet) {
    m_document->adjust(
        [inlet](MaterialGraph& edited) { edited.disconnect(inlet.node, inlet.index); });
}

std::optional<ValueType> MaterialCanvas::typeOf(Port port) const {
    const Node* const node = material().find(port.node);
    if (node == nullptr) {
        return std::nullopt;
    }
    const NodeSpec spec = nodeSpec(node->kind);
    return port.inlet ? std::optional{specAt(spec.inlets, *port.inlet).type} : spec.outlet;
}

// ---- Asked for ----

bool MaterialCanvas::openMenu(coil::platform::WindowId window, Point at,
                              std::optional<NodeId> node) {
    if (node && m_requests.nodeMenu) {
        m_requests.nodeMenu(window, at);
    } else if (!node && m_requests.addNodeMenu) {
        m_requests.addNodeMenu(window, at, std::nullopt);
    }
    return true;
}

void MaterialCanvas::wireDropped(coil::platform::WindowId window, Point at, GraphPort port) {
    if (m_requests.addNodeMenu) {
        m_requests.addNodeMenu(window, at, materialPort(port));
    }
}

bool MaterialCanvas::filesDropped(const std::vector<std::string>& paths, Point at,
                                  std::optional<NodeId> node) {
    if (m_requests.dropFiles) {
        const Node* const under = node ? material().find(*node) : nullptr;
        const bool onImage = under != nullptr && under->kind == NodeKind::Image;
        m_requests.dropFiles(paths, at, onImage ? node : std::nullopt);
    }
    return true;
}

// ---- The settings and the preview ----

std::optional<std::size_t> MaterialCanvas::fieldAt(NodeId id, Point window) const {
    const Node* const node = material().find(id);
    if (node == nullptr) {
        return std::nullopt;
    }
    const Point at = view().toCanvas(window);
    for (std::size_t index = 0; index < fieldCount(node->kind); ++index) {
        if (contains(fieldRect(*node, index), at)) {
            return index;
        }
    }
    return std::nullopt;
}

MaterialCanvas::BodyPress MaterialCanvas::bodyPressed(NodeId id, Point at) {
    const std::optional<std::size_t> field = fieldAt(id, at);
    if (!field) {
        return BodyPress::Ignored;
    }
    select({id});
    if (const Node* const node = material().find(id);
        node != nullptr && node->kind == NodeKind::Image) {
        if (m_requests.chooseImage) {
            m_requests.chooseImage(id);
        }
        return BodyPress::Handled;
    }
    m_sliding = *field;
    m_document->begin();
    slide(id, at);
    return BodyPress::Dragged;
}

void MaterialCanvas::bodyDragged(NodeId id, Point at) {
    slide(id, at);
}

void MaterialCanvas::bodyReleased(NodeId id) {
    const Node* const node = material().find(id);
    const std::string_view name =
        node != nullptr ? specAt(nodeSpec(node->kind).params, m_sliding).name : "setting";
    m_document->commit(std::format("Set {}", name));
}

void MaterialCanvas::slide(NodeId id, Point window) {
    const Node* const node = material().find(id);
    if (node == nullptr) {
        return;
    }
    const ParamSpec& spec = specAt(nodeSpec(node->kind).params, m_sliding);
    const Rect track = view().toWindow(fieldRect(*node, m_sliding));
    const float along =
        std::clamp((window.x - track.left()) / std::max(track.size.width, 1.0F), 0.0F, 1.0F);
    const float value = std::lerp(spec.minimum, spec.maximum, along);
    m_document->adjust(
        [this, id, value](MaterialGraph& edited) { edited.setParam(id, m_sliding, value); });
}

std::optional<coil::platform::CursorShape> MaterialCanvas::bodyCursor(NodeId id, Point at) const {
    using coil::platform::CursorShape;
    const Node* const node = material().find(id);
    if (node == nullptr || !fieldAt(id, at)) {
        return std::nullopt;
    }
    return node->kind == NodeKind::Image ? CursorShape::PointingHand
                                         : CursorShape::ResizeHorizontal;
}

void MaterialCanvas::paintFields(coil::render::Painter& painter, const Node& node) const {
    const CornerRadii round = CornerRadii::all(4.0F * zoom());
    const auto inset = [this](Rect rect) {
        const float by = 6.0F * zoom();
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

void MaterialCanvas::paintBody(coil::render::Painter& painter, NodeId id, Rect /*body*/) const {
    const Node* const node = material().find(id);
    if (node == nullptr) {
        return;
    }
    paintFields(painter, *node);
    if (!m_showPreviews) {
        return;
    }
    const Rect preview = view().toWindow(previewRect(*node));
    painter.fillRect(preview, theme::kField);
    if (const std::optional<coil::render::SurfaceId> surface =
            m_previews ? m_previews(id) : std::nullopt) {
        painter.drawSurface(preview, *surface);
    }
}

coil::core::AutomationInfo MaterialCanvas::automationInfo() const {
    coil::core::AutomationInfo info = GraphCanvas::automationInfo();
    info.name = "Material graph";
    return info;
}

} // namespace material_editor
