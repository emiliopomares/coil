#include <coil/foundation/assert.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/widgets/actions.hpp>
#include <coil/widgets/context_menu.hpp>

#include <algorithm>
#include <cctype>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::widgets {

using platform::MenuCommand;

void ActionSet::add(Action action) {
    COIL_EXPECTS(find(action.id) == nullptr);
    COIL_EXPECTS(static_cast<bool>(action.run));
    m_actions.push_back(std::move(action));
}

const Action* ActionSet::find(MenuCommand id) const {
    const auto found = std::ranges::find(m_actions, id, &Action::id);
    return found != m_actions.end() ? &*found : nullptr;
}

bool ActionSet::isEnabled(MenuCommand id) const {
    const Action* const action = find(id);
    return action != nullptr && (!action->isEnabled || action->isEnabled());
}

bool ActionSet::isChecked(MenuCommand id) const {
    const Action* const action = find(id);
    return action != nullptr && action->isChecked && action->isChecked();
}

bool ActionSet::run(MenuCommand id) const {
    if (!isEnabled(id)) {
        return false;
    }
    find(id)->run();
    return true;
}

bool ActionSet::run(const platform::KeyPressed& press) const {
    const platform::Shortcut pressed{.key = press.key, .modifiers = press.modifiers};
    const auto found = std::ranges::find_if(m_actions, [this, &pressed](const Action& action) {
        return (action.shortcut == pressed || std::ranges::contains(action.alternates, pressed)) &&
               isEnabled(action.id);
    });
    return found != m_actions.end() && run(found->id);
}

std::vector<platform::Menu> ActionSet::menus(const std::vector<ActionMenu>& menus) const {
    std::vector<platform::Menu> made;
    made.reserve(menus.size());
    for (const ActionMenu& menu : menus) {
        platform::Menu& next =
            made.emplace_back(platform::Menu{.title = menu.title, .entries = {}});
        for (const std::vector<MenuCommand>& group : menu.groups) {
            bool first = !next.entries.empty();
            for (const MenuCommand id : group) {
                if (const Action* const action = find(id)) {
                    next.entries.push_back({.command = id,
                                            .label = action->label,
                                            .shortcut = action->shortcut,
                                            .enabled = isEnabled(id),
                                            .checked = isChecked(id),
                                            .separatorAbove = std::exchange(first, false)});
                }
            }
        }
    }
    return made;
}

std::vector<MenuItem> ActionSet::items(const std::vector<std::vector<MenuCommand>>& groups) const {
    std::vector<MenuItem> items;
    for (const std::vector<MenuCommand>& group : groups) {
        bool first = !items.empty();
        for (const MenuCommand id : group) {
            const Action* const action = find(id);
            if (action == nullptr) {
                continue;
            }
            items.push_back(MenuItem{
                .label = action->label,
                .onChoose = [this, id] { static_cast<void>(run(id)); },
                .enabled = isEnabled(id),
                .separatorAbove = std::exchange(first, false),
                .checked = action->isChecked ? std::optional{action->isChecked()} : std::nullopt,
                .shortcut = action->shortcut ? shortcutText(*action->shortcut) : std::string{},
                .submenu = {}});
        }
    }
    return items;
}

std::string ActionSet::hint(MenuCommand id) const {
    const Action* const action = find(id);
    if (action == nullptr) {
        return {};
    }
    return action->shortcut ? std::format("{} ({})", action->label, shortcutText(*action->shortcut))
                            : action->label;
}

std::vector<platform::MenuCommand> ActionSet::ids() const {
    std::vector<platform::MenuCommand> all;
    all.reserve(m_actions.size());
    for (const Action& action : m_actions) {
        all.push_back(action.id);
    }
    return all;
}

std::string commandIdOf(std::string_view label) {
    std::string id;
    bool gap = false;
    for (const char letter : label) {
        if (std::isalnum(static_cast<unsigned char>(letter)) != 0) {
            if (gap && !id.empty()) {
                id.push_back('-');
            }
            id.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(letter))));
            gap = false;
        } else {
            gap = true;
        }
    }
    return id;
}

} // namespace coil::widgets
