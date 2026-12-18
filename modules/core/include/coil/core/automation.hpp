#pragma once

#include <coil/core/widget_handle.hpp>
#include <coil/foundation/geometry.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::core {

class Widget;

/// What a widget is (ADR-0015): a closed core set. Its text form is used in derived ids.
enum class AutomationRole : std::uint8_t {
    Group,
    Panel,
    Window,
    Label,
    Button,
    CheckBox,
    TextField,
    Slider,
    List,
    ListItem,
    Tree,
    TreeItem,
    Tab,
    Menu,
    MenuItem,
    Viewport,
    Image
};

/// "group", "panel", "window", "label", "button", "checkbox", "textfield", "slider", "list",
/// "listitem", "tree", "treeitem", "tab", "menu", "menuitem", "viewport", "image".
[[nodiscard]] std::string_view toString(AutomationRole role) noexcept;

/// A widget's value: none, text, a number or a boolean.
using AutomationValue = std::variant<std::monostate, std::string, double, bool>;

/// State flags (ADR-0015).
struct AutomationState {
    bool enabled = true;
    bool focused = false;
    bool selected = false;
    bool expanded = false;
    bool checked = false;
    bool busy = false;
    bool hidden = false;
    /// Its value is never exposed in a snapshot (SPEC-0039 rule 7).
    bool sensitive = false;

    friend bool operator==(const AutomationState&, const AutomationState&) = default;
};

/// What a widget says about itself (Widget::automationInfo, SPEC-0039).
struct AutomationInfo {
    AutomationRole role = AutomationRole::Group;
    std::string name;
    std::string description;
    AutomationValue value;
    AutomationState state;
    /// Action ids such as "press", in the order offered.
    std::vector<std::string> actions;

    friend bool operator==(const AutomationInfo&, const AutomationInfo&) = default;
};

/// A path of segments joined by '/', one per widget from the snapshot's root (SPEC-0039 rule 3).
/// Only snapshots create non-empty ids.
class AutomationId {
public:
    AutomationId() = default;

    [[nodiscard]] const std::string& value() const noexcept { return m_value; }

    friend bool operator==(const AutomationId&, const AutomationId&) = default;

private:
    friend class Widget;

    explicit AutomationId(std::string value)
        : m_value{std::move(value)} {}

    std::string m_value;
};

/// Something a widget draws itself and that has no widget of its own, e.g. a menu item
/// (Widget::automationParts).
struct AutomationPart {
    /// Its id segment, unique among its siblings, e.g. "item#2".
    std::string segment;
    AutomationInfo info;
    /// Where it is drawn, in the widget's own coordinates (those of Widget::bounds).
    foundation::Rect bounds;
    /// The parts inside it, e.g. the items of a submenu open beside a menu item.
    std::vector<AutomationPart> children;

    friend bool operator==(const AutomationPart&, const AutomationPart&) = default;
};

/// One widget in a snapshot. Plain data: copyable, comparable, safe to keep.
struct AutomationNode {
    AutomationId id;
    AutomationInfo info;
    /// The widget's bounds from the last layout (root coordinates, DIPs).
    Rect bounds;
    /// The widget, for routing actions to it later (EPIC-014). May be stale by the time it's used.
    /// For a part, the widget that draws it.
    WidgetHandle widget;
    /// Whether it is a part its widget draws (AutomationPart) rather than the widget itself.
    bool part = false;
    /// Its children's nodes, in child order.
    std::vector<AutomationNode> children;

    friend bool operator==(const AutomationNode&, const AutomationNode&) = default;
};

} // namespace coil::core
