#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/menu_strip.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

using core::Reply;
using foundation::Point;
using foundation::Rect;
using foundation::Size;

namespace {

[[nodiscard]] bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() && point.x < rect.right() &&
           point.y < rect.bottom();
}

} // namespace

/// The open menu. Leaves the strip's own place to the strip, and takes Left and Right there.
class MenuStrip::Popup final : public ContextMenu {
public:
    Popup(core::UiContext& context, const render::TextShaper& shaper, ContextMenuStyle style,
          core::WidgetHandle strip)
        : ContextMenu(ConstructionKey{}, context, shaper, style)
        , m_strip{strip} {}

    [[nodiscard]] Reply onIntent(const core::RoutedIntent& event) override {
        const auto* const navigate = std::get_if<core::Navigate>(&event.intent());
        MenuStrip* const strip = owner();
        if (navigate == nullptr || strip == nullptr || !isOpen()) {
            return ContextMenu::onIntent(event);
        }
        const std::size_t last = openLevels() - 1;
        const std::optional<std::size_t> on = highlighted(last);
        const bool isBack = navigate->direction == core::NavigationDirection::Left && last == 0;
        const bool isOn = navigate->direction == core::NavigationDirection::Right &&
                          (!on || item(*on, last).submenu.empty());
        if (!isBack && !isOn) {
            return ContextMenu::onIntent(event);
        }
        strip->openNext(isOn);
        return Reply::handled();
    }

protected:
    [[nodiscard]] bool hitTest(Point position) const override {
        const MenuStrip* const strip = owner();
        return ContextMenu::hitTest(position) &&
               (strip == nullptr || !contains(strip->contentBounds(), position));
    }

private:
    [[nodiscard]] MenuStrip* owner() const {
        return dynamic_cast<MenuStrip*>(context().resolve(m_strip));
    }

    core::WidgetHandle m_strip;
};

MenuStrip::MenuStrip(core::UiContext& context, const render::TextShaper& shaper,
                     MenuStripStyle style)
    : Widget(context)
    , m_shaper{&shaper}
    , m_style{style}
    , m_texts{shaper, style.text.font, style.text.size}
    , m_chosen{std::make_shared<std::vector<platform::MenuCommand>>()} {}

std::unique_ptr<ContextMenu> MenuStrip::takePopup() {
    COIL_EXPECTS(m_popup.isNull());
    auto made = std::make_unique<Popup>(context(), *m_shaper, m_style.menu, handle());
    m_popup = made->handle();
    return made;
}

ContextMenu* MenuStrip::popup() const {
    return dynamic_cast<ContextMenu*>(context().resolve(m_popup));
}

void MenuStrip::setMenus(std::vector<platform::Menu> menus) {
    if (menus == m_menus) {
        return;
    }
    if (menus.size() != m_menus.size()) {
        close(); // It may have no title any more.
        m_hovered.reset();
    }
    m_menus = std::move(menus);
    invalidate();
}

std::vector<platform::MenuCommand> MenuStrip::pollChosen() {
    return std::exchange(*m_chosen, {});
}

Expected<void> MenuStrip::follow(core::IntentRouter& router) {
    const bool isOpen = openTitle().has_value();
    if (isOpen == m_hasFocus) {
        return {};
    }
    m_hasFocus = isOpen;
    if (isOpen) {
        m_focusBefore = router.focused();
        return router.setFocus(m_popup);
    }
    const core::Widget* const before = context().resolve(std::exchange(m_focusBefore, {}));
    return before != nullptr && before->isFocusable() ? router.setFocus(before->handle())
                                                      : Expected<void>{};
}

void MenuStrip::openMenu(std::size_t index) {
    COIL_EXPECTS(index < m_menus.size());
    ContextMenu* const menu = popup();
    COIL_EXPECTS(menu != nullptr);
    const std::vector<platform::MenuEntry>& entries = m_menus.at(index).entries;
    const bool hasTicks = std::ranges::any_of(entries, &platform::MenuEntry::checked);
    std::vector<MenuItem> items;
    items.reserve(entries.size());
    for (const platform::MenuEntry& entry : entries) {
        items.push_back(
            MenuItem{.label = entry.label,
                     .onChoose = [chosen = m_chosen,
                                  command = entry.command] { chosen->push_back(command); },
                     .enabled = entry.enabled,
                     .separatorAbove = entry.separatorAbove,
                     .checked = hasTicks ? std::optional{entry.checked} : std::nullopt,
                     .shortcut = entry.shortcut ? shortcutText(*entry.shortcut) : std::string{},
                     .submenu = {}});
    }
    const Rect title = titleBounds(index);
    // Without entries, or with one that cannot be shown, there is no menu to open.
    if (items.empty() ||
        !menu->open(toRoot(Point{.x = title.left(), .y = contentBounds().bottom()}),
                    std::move(items))) {
        menu->close();
    }
    m_lastOpened = index;
    invalidate();
}

void MenuStrip::close() {
    if (ContextMenu* const menu = popup()) {
        menu->close();
    }
}

std::optional<std::size_t> MenuStrip::openTitle() const {
    const ContextMenu* const menu = popup();
    return menu != nullptr && menu->isOpen() ? std::optional{m_lastOpened} : std::nullopt;
}

void MenuStrip::openNext(bool forward) {
    const std::size_t count = m_menus.size();
    const std::size_t step = forward ? 1 : count - 1;
    std::size_t next = (m_lastOpened + step) % count;
    while (m_menus.at(next).entries.empty() && next != m_lastOpened) {
        next = (next + step) % count;
    }
    openMenu(next);
}

// ---- What is where ----

float MenuStrip::titleWidth(std::size_t index) const {
    const render::MeasuredText* const text = m_texts.text(m_menus.at(index).title);
    return (text != nullptr ? text->size.width : 0.0F) + (2.0F * m_style.padding);
}

Rect MenuStrip::titleBounds(std::size_t index) const {
    COIL_EXPECTS(index < m_menus.size());
    const Rect all = contentBounds();
    float left = all.left() + m_style.margin;
    for (std::size_t before = 0; before < index; ++before) {
        left += titleWidth(before);
    }
    return Rect{.origin = {.x = left, .y = all.top() + m_style.margin},
                .size = {.width = titleWidth(index),
                         .height = std::max(all.size.height - (2.0F * m_style.margin), 0.0F)}};
}

std::optional<std::size_t> MenuStrip::titleAt(Point position) const {
    for (std::size_t index = 0; index < m_menus.size(); ++index) {
        if (contains(titleBounds(index), position)) {
            return index;
        }
    }
    return std::nullopt;
}

// ---- Input ----

void MenuStrip::setHovered(std::optional<std::size_t> title) {
    if (title != m_hovered) {
        m_hovered = title;
        invalidate();
    }
}

Reply MenuStrip::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::PointerLeave>(intent)) {
        setHovered(std::nullopt);
        return Reply::handled();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        setHovered(titleAt(move->position));
        if (m_hovered && openTitle() && openTitle() != m_hovered) {
            openMenu(*m_hovered);
        }
        return Reply::handled();
    }
    const auto* const down = std::get_if<core::PointerDown>(&intent);
    if (down == nullptr || down->button != platform::PointerButton::Primary) {
        return Reply::unhandled();
    }
    const std::optional<std::size_t> title = titleAt(down->position);
    if (!title || title == openTitle()) {
        close();
    } else {
        openMenu(*title);
    }
    return Reply::handled();
}

// ---- Layout and painting ----

Size MenuStrip::measureContent(const layout::BoxConstraints& constraints) {
    float width = 2.0F * m_style.margin;
    for (std::size_t index = 0; index < m_menus.size(); ++index) {
        width += titleWidth(index);
    }
    return constraints.constrain(Size{.width = width, .height = m_style.height});
}

void MenuStrip::paint(render::Painter& painter) const {
    painter.fillRect(contentBounds(), m_style.background);
    const std::optional<std::size_t> open = openTitle();
    for (std::size_t index = 0; index < m_menus.size(); ++index) {
        const Rect title = titleBounds(index);
        if (open == index || m_hovered == index) {
            painter.fillRoundedRect(title, render::CornerRadii::all(m_style.cornerRadius),
                                    open == index ? m_style.open : m_style.hovered);
        }
        if (const render::MeasuredText* const text = m_texts.text(m_menus.at(index).title)) {
            painter.drawGlyphRun(Point{.x = title.left() + m_style.padding,
                                       .y = title.top() +
                                            ((title.size.height - text->size.height) / 2.0F) +
                                            text->baseline},
                                 text->run, m_style.text.color);
        }
    }
}

core::AutomationInfo MenuStrip::automationInfo() const {
    const std::optional<std::size_t> open = openTitle();
    return core::AutomationInfo{.role = core::AutomationRole::Menu,
                                .name = open ? m_menus.at(*open).title : std::string{},
                                .state = core::AutomationState{.expanded = open.has_value()},
                                .actions = {}};
}

std::vector<core::AutomationPart> MenuStrip::automationParts() const {
    const std::optional<std::size_t> open = openTitle();
    std::vector<core::AutomationPart> parts;
    parts.reserve(m_menus.size());
    for (std::size_t index = 0; index < m_menus.size(); ++index) {
        parts.push_back(core::AutomationPart{.segment = std::format("title#{}", index),
                                             .info = {.role = core::AutomationRole::MenuItem,
                                                      .name = m_menus.at(index).title,
                                                      .state = {.expanded = open == index},
                                                      .actions = {"press"}},
                                             .bounds = titleBounds(index),
                                             .children = {}});
    }
    return parts;
}

} // namespace coil::widgets
