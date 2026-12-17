#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/tree_view.hpp>
#include <coil/widgets/widget_inspector.hpp>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

using core::AutomationInfo;
using core::AutomationNode;
using core::WidgetHandle;
using foundation::Expected;
using foundation::Point;
using foundation::Rect;
using foundation::Size;
using layout::BoxConstraints;

namespace {

/// Longer names and values are cut, in bytes.
constexpr std::size_t kMostText = 60;

/// `text` in one line, cut if it is long.
[[nodiscard]] std::string oneLine(std::string_view text) {
    std::string line;
    for (const char character : text) {
        const bool continues = (static_cast<unsigned char>(character) & 0xC0U) == 0x80U;
        if (line.size() >= kMostText && !continues) {
            return line + "…";
        }
        line.push_back(static_cast<unsigned char>(character) < 0x20U ? ' ' : character);
    }
    return line;
}

/// "button "Save"", and the name that the application gave the widget, if it did.
[[nodiscard]] std::string labelOf(const AutomationNode& node) {
    const std::string_view role = core::toString(node.info.role);
    std::string label{role};
    const std::string& id = node.id.value();
    const std::string_view segment = std::string_view{id}.substr(id.rfind('/') + 1);
    if (!segment.starts_with(std::format("{}#", role))) {
        label += std::format(" {}", segment);
    }
    if (!node.info.name.empty()) {
        label += std::format(" \"{}\"", oneLine(node.info.name));
    }
    return label;
}

[[nodiscard]] std::string valueOf(const AutomationInfo& info) {
    if (const auto* text = std::get_if<std::string>(&info.value)) {
        return std::format("\"{}\"", oneLine(*text));
    }
    if (const auto* number = std::get_if<double>(&info.value)) {
        return std::format("{}", *number);
    }
    if (const auto* flag = std::get_if<bool>(&info.value)) {
        return *flag ? "true" : "false";
    }
    return "none";
}

[[nodiscard]] std::string stateOf(const core::AutomationState& state) {
    std::string words = state.enabled ? "enabled" : "disabled";
    const auto add = [&words](bool holds, std::string_view word) {
        if (holds) {
            words += std::format(", {}", word);
        }
    };
    add(state.focused, "focused");
    add(state.selected, "selected");
    add(state.expanded, "expanded");
    add(state.checked, "checked");
    add(state.busy, "busy");
    add(state.hidden, "hidden");
    add(state.sensitive, "sensitive");
    return words;
}

[[nodiscard]] std::string detailsOf(const AutomationNode& node) {
    std::string text = labelOf(node);
    if (!node.info.description.empty()) {
        text += std::format("\nDescription: {}", oneLine(node.info.description));
    }
    text += std::format("\nValue: {}\nState: {}", valueOf(node.info), stateOf(node.info.state));
    if (!node.info.actions.empty()) {
        text += "\nActions:";
        for (const std::string& action : node.info.actions) {
            text += std::format(" {}", action);
        }
    }
    text += std::format("\nPlace: {:.1f}, {:.1f}\nSize: {:.1f} x {:.1f}", node.bounds.left(),
                        node.bounds.top(), node.bounds.size.width, node.bounds.size.height);
    return text + std::format("\nId: {}", node.id.value());
}

[[nodiscard]] const AutomationNode* find(const AutomationNode& node, WidgetHandle widget) {
    if (node.widget == widget) {
        return &node;
    }
    for (const AutomationNode& child : node.children) {
        if (const AutomationNode* const found = find(child, widget)) {
            return found;
        }
    }
    return nullptr;
}

[[nodiscard]] TreeItem itemOf(const AutomationNode& node) {
    TreeItem item{.id = {.value = node.widget.key()},
                  .label = labelOf(node),
                  .swatch = std::nullopt,
                  .children = {}};
    item.children.reserve(node.children.size());
    for (const AutomationNode& child : node.children) {
        item.children.push_back(itemOf(child));
    }
    return item;
}

} // namespace

Expected<std::unique_ptr<WidgetInspector>>
WidgetInspector::create(core::UiContext& context, const render::TextShaper& shaper,
                        const WidgetInspectorStyle& style) {
    auto inspector =
        std::make_unique<WidgetInspector>(ConstructionKey{}, context, style.mark, style.width);
    WidgetInspector& made = *inspector;
    const float gap = style.spacing;
    auto pane = std::make_unique<Panel>(context, style.panel);
    auto rows =
        makeColumn(context, {.spacing = gap, .crossAxis = layout::CrossAxisAlignment::Stretch});
    Expected<void> placed = rows->setModifiers(layout::ModifierChain{}.then(
        layout::padding({.left = gap, .top = gap, .right = gap, .bottom = gap})));
    auto& buttons = rows->addChild(makeRow(context, {.spacing = gap}));
    const auto addButton = [&](const char* text, const char* hint, std::function<void()> run) {
        Expected<std::unique_ptr<Button>> button =
            Button::create(context, shaper, style.button, text);
        if (!button) {
            placed = std::unexpected{button.error()};
            return;
        }
        (*button)->setOnClick(std::move(run));
        (*button)->setTooltip(hint);
        buttons.addChild(std::move(*button));
    };
    addButton("Pick", "Select the next widget that is pressed", [&made] { made.startPicking(); });
    addButton("Move", "Put this pane at the other side", [&made] {
        made.m_isOnLeft = !made.m_isOnLeft;
        made.invalidate();
    });
    addButton("Close", "Close the inspector", [&made] { made.setOpen(false); });
    made.m_tree = &rows->addChild(TreeView::create(context, shaper, style.tree));
    made.m_tree->setOnSelect([&made](std::optional<TreeItemId> id) {
        const auto row = std::ranges::find_if(
            made.m_rows, [id](const Row& each) { return id && each.widget.key() == id->value; });
        made.select(row != made.m_rows.end() ? row->widget : WidgetHandle{});
    });
    if (const Expected<void> filled =
            made.m_tree->setModifiers(layout::ModifierChain{}.then(layout::weight(1.0F)));
        !filled) {
        placed = filled;
    }
    Expected<std::unique_ptr<Label>> details = Label::create(context, shaper, style.details, "");
    if (!placed || !details) {
        return std::unexpected{placed ? details.error() : placed.error()};
    }
    (*details)->setFlow(render::TextFlow::Wrap);
    made.m_details = &rows->addChild(std::move(*details));
    pane->addChild(std::move(rows));
    pane->setVisibility(core::Visibility::Collapsed);
    made.m_pane = &made.addChild(std::move(pane));
    return inspector;
}

WidgetInspector::WidgetInspector(ConstructionKey /*key*/, core::UiContext& context,
                                 render::Color mark, float width)
    : Widget(context)
    , m_mark{mark}
    , m_width{width} {}

void WidgetInspector::setOpen(bool open) {
    if (open == m_isOpen) {
        return;
    }
    m_isOpen = open;
    m_isPicking = false;
    m_pane->setVisibility(open ? core::Visibility::Visible : core::Visibility::Collapsed);
    invalidate();
}

void WidgetInspector::select(WidgetHandle widget) {
    if (widget != m_selected) {
        m_selected = widget;
        invalidate();
    }
}

void WidgetInspector::startPicking() {
    setOpen(true);
    m_isPicking = true;
    m_pointed = {};
    invalidate();
}

void WidgetInspector::addRows(const AutomationNode& node, std::size_t depth,
                              std::vector<Row>& rows) {
    rows.push_back({.widget = node.widget, .depth = depth, .label = labelOf(node)});
    for (const AutomationNode& child : node.children) {
        addRows(child, depth + 1, rows);
    }
}

Expected<void> WidgetInspector::follow() {
    if (!m_isOpen || parent() == nullptr) {
        return {};
    }
    AutomationNode all = parent()->automationSnapshot();
    std::erase_if(all.children,
                  [this](const AutomationNode& child) { return child.widget == handle(); });

    std::vector<Row> rows;
    addRows(all, 0, rows);
    if (rows != m_rows) {
        const bool isFirst = m_rows.empty();
        if (const Expected<void> shown = m_tree->setItems({itemOf(all)}); !shown) {
            return shown;
        }
        m_rows = std::move(rows);
        if (isFirst) {
            m_tree->setExpanded({.value = all.widget.key()}, true);
        }
    }
    // Also clears it when its widget is gone.
    const AutomationNode* const node = find(all, m_selected);
    select(node != nullptr ? node->widget : WidgetHandle{});
    const std::optional<TreeItemId> row =
        node != nullptr ? std::optional{TreeItemId{.value = node->widget.key()}} : std::nullopt;
    if (m_tree->selected() != row) {
        m_tree->select(row);
    }
    m_saidBounds = node != nullptr ? node->bounds : Rect{};
    std::string text = node != nullptr ? detailsOf(*node) : std::string{};
    return text != m_details->text() ? m_details->setText(std::move(text)) : Expected<void>{};
}

WidgetHandle WidgetInspector::widgetAt(Point position) const {
    for (std::size_t left = parent() != nullptr ? parent()->childCount() : 0; left > 0; --left) {
        core::Widget& child = parent()->childAt(left - 1);
        if (&child == this) {
            continue;
        }
        if (const core::Widget* const hit = child.findWidgetAt(position)) {
            return hit->handle();
        }
    }
    return {};
}

WidgetHandle WidgetInspector::marked() const noexcept {
    return m_isPicking ? m_pointed : m_selected;
}

core::Reply WidgetInspector::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (!m_isPicking) {
        return core::Reply::unhandled();
    }
    if (std::holds_alternative<core::Cancel>(intent)) {
        m_isPicking = false;
        invalidate();
        return core::Reply::handled();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        // The inspector's own pane is not for picking.
        const WidgetHandle at =
            event.target() == handle() ? widgetAt(move->position) : WidgetHandle{};
        if (at != m_pointed) {
            m_pointed = at;
            invalidate();
        }
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        if (event.target() == handle()) {
            select(widgetAt(down->position));
            m_isPicking = false;
            invalidate();
        }
        return core::Reply::handled();
    }
    return std::holds_alternative<core::Scroll>(intent) ? core::Reply::handled()
                                                        : core::Reply::unhandled();
}

std::optional<platform::CursorShape> WidgetInspector::cursor(Point /*position*/) const {
    return m_isPicking ? std::optional{platform::CursorShape::PointingHand} : std::nullopt;
}

Size WidgetInspector::measureContent(const BoxConstraints& constraints) {
    return constraints.constrain(Size{});
}

void WidgetInspector::arrangeContent(Rect area) {
    if (!m_isOpen) {
        return;
    }
    const Size size{.width = std::min(m_width, area.size.width), .height = area.size.height};
    static_cast<void>(m_pane->measure(BoxConstraints::tight(size).value_or(BoxConstraints{})));
    m_pane->arrange(
        Rect{.origin = {.x = m_isOnLeft ? area.left() : area.right() - size.width, .y = area.top()},
             .size = size});
    if (const core::Widget* const widget = context().resolve(m_selected);
        widget != nullptr && widget->toRoot(widget->bounds()) != m_saidBounds) {
        requestNextFrame(); // This layout moved it: follow() says where before that.
    }
}

void WidgetInspector::paint(render::Painter& painter) const {
    const core::Widget* const widget = m_isOpen ? context().resolve(marked()) : nullptr;
    if (widget == nullptr || !widget->isVisible()) {
        return;
    }
    render::Color inside = m_mark;
    inside.a *= 0.2F;
    const Rect place = fromRoot(widget->toRoot(widget->bounds()));
    painter.fillRect(place, inside);
    painter.strokeBorder(place, render::CornerRadii{}, 1.0F, m_mark);
}

bool WidgetInspector::hitTest(Point /*position*/) const {
    return m_isPicking;
}

} // namespace coil::widgets
