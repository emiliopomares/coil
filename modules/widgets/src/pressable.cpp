#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/widgets/pressable.hpp>

#include <variant>

namespace coil::widgets {

namespace {

/// Whether `point` is inside `rect` (left and top edges included, right and bottom excluded).
bool contains(foundation::Rect rect, foundation::Point point) {
    return point.x >= rect.left() && point.y >= rect.top() &&
           point.x < rect.left() + rect.size.width && point.y < rect.top() + rect.size.height;
}

} // namespace

Pressable::Pressable(core::UiContext& context)
    : Widget(context) {
    setFocusable(true);
}

void Pressable::enabledChanged() {
    m_pressed = m_pressed && isEnabled();
}

core::Reply Pressable::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::PointerEnter>(intent)) {
        update(m_hovered, true);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::PointerLeave>(intent)) {
        update(m_hovered, false);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusGained>(intent)) {
        update(m_focused, true);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusLost>(intent)) {
        update(m_focused, false);
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        if (down->button != platform::PointerButton::Primary) {
            return core::Reply::unhandled();
        }
        update(m_pressed, true);
        return core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent)) {
        if (up->button != platform::PointerButton::Primary || !m_pressed) {
            return core::Reply::unhandled();
        }
        update(m_pressed, false);
        if (contains(contentBounds(), up->position)) {
            clicked();
        }
        return core::Reply::handled().releasePointer();
    }
    if (std::holds_alternative<core::Activate>(intent)) {
        clicked();
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::Cancel>(intent) && m_pressed) {
        update(m_pressed, false);
        return core::Reply::handled();
    }
    return core::Reply::unhandled();
}

void Pressable::update(bool& flag, bool value) {
    if (flag != value) {
        flag = value;
        invalidate();
    }
}

} // namespace coil::widgets
