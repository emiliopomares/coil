#include <coil/core/automation.hpp>

#include <string_view>

namespace coil::core {

std::string_view toString(AutomationRole role) noexcept {
    switch (role) {
    case AutomationRole::Group:
        return "group";
    case AutomationRole::Panel:
        return "panel";
    case AutomationRole::Window:
        return "window";
    case AutomationRole::Label:
        return "label";
    case AutomationRole::Button:
        return "button";
    case AutomationRole::CheckBox:
        return "checkbox";
    case AutomationRole::TextField:
        return "textfield";
    case AutomationRole::Slider:
        return "slider";
    case AutomationRole::List:
        return "list";
    case AutomationRole::ListItem:
        return "listitem";
    case AutomationRole::Tree:
        return "tree";
    case AutomationRole::TreeItem:
        return "treeitem";
    case AutomationRole::Tab:
        return "tab";
    case AutomationRole::Menu:
        return "menu";
    case AutomationRole::MenuItem:
        return "menuitem";
    case AutomationRole::Viewport:
        return "viewport";
    case AutomationRole::Image:
        return "image";
    }
    return "group";
}

} // namespace coil::core
