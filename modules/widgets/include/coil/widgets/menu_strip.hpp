#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/text_cache.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace coil::widgets {

struct MenuStripStyle {
    TextStyle text;
    render::Color background = render::Color::fromRgba8(0x1E, 0x1E, 0x24);
    render::Color hovered = render::Color::fromRgba8(0x2E, 0x2E, 0x36);
    /// Behind the title whose menu is open.
    render::Color open = render::Color::fromRgba8(0x3A, 0x3A, 0x44);
    ContextMenuStyle menu;
    float height = 26.0F;
    float cornerRadius = 4.0F;
    /// Between a title's edges and its text.
    float padding = 9.0F;
    /// Around the titles.
    float margin = 3.0F;
};

/// A menu bar inside the window, for platforms without one of their own: "File", "Edit" and so on
/// in a row, each with a menu below it. It is a platform::MenuBar, so an application sets its menus
/// and asks what was chosen as with the platform's.
///
/// A press on a title opens its menu, and once one is open, the pointer opens the others by going
/// over their titles, as do Left and Right. A menu is chosen from as a ContextMenu. Automation:
/// role Menu, name = the title of the open menu, with the titles as parts (the items of the open
/// menu are parts of the popup). UI thread only. Borrows the shaper, which must
/// outlive it and its popup.
class MenuStrip final : public core::Widget, public platform::MenuBar {
public:
    MenuStrip(core::UiContext& context, const render::TextShaper& shaper, MenuStripStyle style);

    /// What draws the open menu, to place on top of the other widgets, e.g. as the last child of a
    /// stacking root that covers the window. Precondition: called once.
    [[nodiscard]] std::unique_ptr<ContextMenu> takePopup();

    /// A menu that is open stays as it is until it is opened again.
    void setMenus(std::vector<platform::Menu> menus) override;
    [[nodiscard]] std::vector<platform::MenuCommand> pollChosen() override;

    /// Gives the keyboard to a menu that opened, and back to who had it once it is closed. Call it
    /// after each batch of input, before pollChosen(). Outside event handling only.
    [[nodiscard]] Expected<void> follow(core::IntentRouter& router);

    /// Opens the menu of title `index`, e.g. for F10; one without entries stays closed.
    /// Preconditions: there is such a title, and the popup is in the tree.
    void openMenu(std::size_t index);
    void close();

    /// The title whose menu is open.
    [[nodiscard]] std::optional<std::size_t> openTitle() const;

    /// Where title `index` is (from the last layout). Precondition: there is such a title.
    [[nodiscard]] foundation::Rect titleBounds(std::size_t index) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;
    /// Its titles ("title#<index>", role MenuItem, offering "press"); the open one is expanded.
    [[nodiscard]] std::vector<core::AutomationPart> automationParts() const override;

private:
    class Popup;

    [[nodiscard]] ContextMenu* popup() const;
    [[nodiscard]] float titleWidth(std::size_t index) const;
    [[nodiscard]] std::optional<std::size_t> titleAt(foundation::Point position) const;
    /// Opens the menu beside the open one.
    void openNext(bool forward);
    void setHovered(std::optional<std::size_t> title);

    const render::TextShaper* m_shaper;
    MenuStripStyle m_style;
    TextCache m_texts;
    std::vector<platform::Menu> m_menus;
    /// Shared with the entries of the popup.
    std::shared_ptr<std::vector<platform::MenuCommand>> m_chosen;
    core::WidgetHandle m_popup;
    std::size_t m_lastOpened = 0;
    std::optional<std::size_t> m_hovered;
    core::WidgetHandle m_focusBefore;
    bool m_hasFocus = false; ///< The popup, since follow().
};

} // namespace coil::widgets
