#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/popup.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

namespace coil::widgets {

using foundation::Point;
using foundation::Rect;
using foundation::Size;
using layout::BoxConstraints;

namespace {

bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() && point.x < rect.right() &&
           point.y < rect.bottom();
}

} // namespace

Popup::Popup(core::UiContext& context, PopupStyle style)
    : Widget(context)
    , m_style{style} {}

void Popup::adopt(std::unique_ptr<core::Widget> content) {
    if (childCount() > 0) {
        removeChild(childAt(0));
    }
    content->setVisibility(isOpen() ? core::Visibility::Visible : core::Visibility::Collapsed);
    addChild(std::move(content));
}

void Popup::openAt(Rect anchor) {
    if (const auto now = frameTime(); now && !isOpen()) {
        m_shown.jumpTo(0.0F);
        m_shown.moveTo(1.0F, *now, m_style.fade);
    }
    m_anchor = anchor;
    if (childCount() > 0) {
        childAt(0).setVisibility(core::Visibility::Visible);
    }
    invalidate();
}

void Popup::close() {
    if (!std::exchange(m_anchor, std::nullopt)) {
        return;
    }
    requestPopupWindow(std::nullopt);
    if (childCount() > 0) {
        childAt(0).setVisibility(core::Visibility::Collapsed);
    }
    invalidate();
    if (m_onClose) {
        m_onClose();
    }
}

std::optional<Rect> Popup::boxBounds() const {
    return isOpen() ? std::optional{m_box} : std::nullopt;
}

core::Reply Popup::onIntent(const core::RoutedIntent& event) {
    if (!isOpen()) {
        return core::Reply::unhandled();
    }
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::Cancel>(intent)) {
        close();
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent);
        down != nullptr && !contains(m_box, down->position)) {
        close();
        return core::Reply::handled();
    }
    // What is under an open popup gets nothing from the pointer.
    const bool isPointer = std::holds_alternative<core::PointerDown>(intent) ||
                           std::holds_alternative<core::PointerUp>(intent) ||
                           std::holds_alternative<core::PointerMove>(intent) ||
                           std::holds_alternative<core::Scroll>(intent);
    return isPointer ? core::Reply::handled() : core::Reply::unhandled();
}

Size Popup::measureContent(const BoxConstraints& constraints) {
    return constraints.constrain(Size{});
}

void Popup::arrangeContent(Rect area) {
    const auto now = frameTime();
    setOpacity(now ? m_shown.at(*now) : m_shown.target());
    if (now && m_shown.isMoving(*now)) {
        requestNextFrame();
    }
    if (childCount() == 0 || !m_anchor) {
        return;
    }
    core::Widget& content = childAt(0);
    const Rect anchor = fromRoot(*m_anchor);
    const float around = 2.0F * m_style.padding;
    const Size room =
        content.measure(BoxConstraints::create(0.0F, std::max(area.size.width - around, 0.0F), 0.0F,
                                               std::max(area.size.height - around, 0.0F))
                            .value_or(BoxConstraints{}));
    const Size size{.width = room.width + around, .height = room.height + around};
    const float below = anchor.bottom() + m_style.gap;
    const float above = anchor.top() - m_style.gap - size.height;
    const bool fitsBelow = below + size.height <= area.bottom();
    const bool fitsAcross =
        anchor.left() >= area.left() && anchor.left() + size.width <= area.right();
    const bool crosses = (!fitsBelow && above < area.top()) || !fitsAcross;
    if (crosses && context().popupWindowsAvailable()) {
        // It would cross the window's edge: past it, in a popup window of its own.
        m_box = Rect{
            .origin = {.x = anchor.left(), .y = fitsBelow || above < area.top() ? below : above},
            .size = size};
        requestPopupWindow(core::PopupRequest{.kind = platform::PopupKind::Menu, .area = m_box});
        arrangeIn(content, room);
        return;
    }
    requestPopupWindow(std::nullopt);
    const bool isBelow =
        fitsBelow || area.bottom() - below >= anchor.top() - m_style.gap - area.top();
    const auto within = [](float at, float from, float to) {
        return std::max(std::min(at, to), from);
    };
    m_box = Rect{
        .origin = {.x = within(anchor.left(), area.left(), area.right() - size.width),
                   .y = within(isBelow ? below : above, area.top(), area.bottom() - size.height)},
        .size = size};
    arrangeIn(content, room);
}

void Popup::arrangeIn(core::Widget& content, Size room) const {
    content.arrange(
        Rect{.origin = {.x = m_box.left() + m_style.padding, .y = m_box.top() + m_style.padding},
             .size = room});
}

void Popup::paint(render::Painter& painter) const {
    if (!isOpen()) {
        return;
    }
    // A popup window is square, and the OS gives it its shadow.
    const bool own = isInPopupWindow();
    const render::CornerRadii radii = render::CornerRadii::all(own ? 0.0F : m_style.cornerRadius);
    if (!own) {
        painter.drawShadow(m_box, radii, m_style.shadow);
    }
    painter.fillRoundedRect(m_box, radii, m_style.background);
    painter.strokeBorder(m_box, radii, 1.0F, m_style.border);
}

bool Popup::hitTest(Point position) const {
    return isOpen() && (contains(contentBounds(), position) || contains(m_box, position));
}

} // namespace coil::widgets
