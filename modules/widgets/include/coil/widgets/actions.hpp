#pragma once

#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/widgets/context_menu.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace coil::widgets {

/// Something the user can do, e.g. "Undo": said once, and offered by menus, tool bars and
/// shortcuts.
struct Action {
    /// Identifies it in its ActionSet; the application chooses the values.
    platform::MenuCommand id;
    std::string label;
    std::optional<platform::Shortcut> shortcut;
    /// More shortcuts that run it, which menus and tooltips do not show.
    std::vector<platform::Shortcut> alternates;
    std::function<void()> run;
    /// Whether it would do something now. Empty: always.
    std::function<bool()> isEnabled;
    /// Whether it is switched on, for actions that switch something. Empty: it switches nothing.
    std::function<bool()> isChecked;
};

/// One menu made of actions, in groups with a line between them.
struct ActionMenu {
    std::string title;
    std::vector<std::vector<platform::MenuCommand>> groups;
};

/// The actions of an application. Menus and menu items made from it say what its actions were like
/// then, so make them when they are needed: before a frame, or when a menu opens. UI thread only.
class ActionSet {
public:
    ActionSet() = default;
    ActionSet(const ActionSet&) = delete;
    ActionSet& operator=(const ActionSet&) = delete;
    ActionSet(ActionSet&&) = delete;
    ActionSet& operator=(ActionSet&&) = delete;
    ~ActionSet() = default;

    /// Preconditions: no other action has its id, and `action.run` is set.
    void add(Action action);

    /// The action with `id`, or nullptr.
    [[nodiscard]] const Action* find(platform::MenuCommand id) const;

    /// Below: an unknown `id` is neither enabled nor checked, and does nothing.
    [[nodiscard]] bool isEnabled(platform::MenuCommand id) const;
    [[nodiscard]] bool isChecked(platform::MenuCommand id) const;

    /// Runs it if it is enabled; returns whether it did. It must not change this set.
    [[nodiscard]] bool run(platform::MenuCommand id) const;
    /// Runs the first enabled action with a shortcut that is exactly the key and modifiers of
    /// `press`. Offer a key to the focused widget first (core::UiWindow::offerInput).
    [[nodiscard]] bool run(const platform::KeyPressed& press) const;

    /// `menus` for a platform::MenuBar. Unknown ids are left out.
    [[nodiscard]] std::vector<platform::Menu> menus(const std::vector<ActionMenu>& menus) const;
    /// `groups` for a ContextMenu, which must not outlive this set. Unknown ids are left out.
    [[nodiscard]] std::vector<MenuItem>
    items(const std::vector<std::vector<platform::MenuCommand>>& groups) const;

    /// The action's label with its shortcut, if any: "Undo (⌘Z)". Empty for an unknown id.
    [[nodiscard]] std::string hint(platform::MenuCommand id) const;

    /// The ids of the actions, in the order they were added.
    [[nodiscard]] std::vector<platform::MenuCommand> ids() const;

private:
    std::vector<Action> m_actions;
};

/// The command id of an action labelled `label`: its words in lower case joined by '-', e.g.
/// "save-as" for "Save As...".
[[nodiscard]] std::string commandIdOf(std::string_view label);

} // namespace coil::widgets
