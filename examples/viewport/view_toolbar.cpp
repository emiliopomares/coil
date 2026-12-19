#include "view_toolbar.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace viewport_demo {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;

constexpr Color kPill = Color::fromHex(0x1A1A20CCU); // 80 % opaque
constexpr Color kPillBorder = Color::fromHex(0x4A4A56FFU);
constexpr Color kHover = Color::fromHex(0x2E2E3AFFU);
constexpr Color kPressed = Color::fromHex(0x3A3A48FFU);
constexpr Color kIcon = Color::fromHex(0xD0D0D8FFU);
constexpr Color kAccent = Color::fromHex(0x4C9AFFFFU);
constexpr float kPillPadding = 4.0F;

[[nodiscard]] Point at(Point centre, float dx, float dy) noexcept {
    return Point{.x = centre.x + dx, .y = centre.y + dy};
}

[[nodiscard]] bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() &&
           point.x < rect.left() + rect.size.width && point.y < rect.top() + rect.size.height;
}

[[nodiscard]] std::size_t indexOf(ViewAction action) noexcept {
    return static_cast<std::size_t>(action);
}

} // namespace

std::string_view nameOf(ViewAction action) noexcept {
    switch (action) {
    case ViewAction::ZoomIn:
        return "Zoom in";
    case ViewAction::ZoomOut:
        return "Zoom out";
    case ViewAction::ResetView:
        return "Reset view";
    case ViewAction::ToggleIcons:
        return "Scene icons";
    }
    return "";
}

coil::render::Path actionShape(ViewAction action, Point centre) {
    coil::render::Path path;
    switch (action) {
    case ViewAction::ZoomIn:
        path.moveTo(at(centre, -6.0F, 0.0F)).lineTo(at(centre, 6.0F, 0.0F));
        path.moveTo(at(centre, 0.0F, -6.0F)).lineTo(at(centre, 0.0F, 6.0F));
        break;
    case ViewAction::ZoomOut:
        path.moveTo(at(centre, -6.0F, 0.0F)).lineTo(at(centre, 6.0F, 0.0F));
        break;
    case ViewAction::ResetView: // A house.
        path.moveTo(at(centre, -7.0F, -0.5F))
            .lineTo(at(centre, 0.0F, -7.0F))
            .lineTo(at(centre, 7.0F, -0.5F));
        path.moveTo(at(centre, -5.0F, -2.0F))
            .lineTo(at(centre, -5.0F, 6.0F))
            .lineTo(at(centre, 5.0F, 6.0F))
            .lineTo(at(centre, 5.0F, -2.0F));
        break;
    case ViewAction::ToggleIcons: // An eye.
        path.moveTo(at(centre, -7.5F, 0.0F))
            .quadTo(at(centre, 0.0F, -8.0F), at(centre, 7.5F, 0.0F))
            .quadTo(at(centre, 0.0F, 8.0F), at(centre, -7.5F, 0.0F))
            .close();
        path.addCircle(centre, 2.5F);
        break;
    }
    return path;
}

ViewToolbar::ViewToolbar(coil::core::UiContext& context)
    : Widget(context) {}

void ViewToolbar::setOnAction(std::function<void(ViewAction)> onAction) {
    m_onAction = std::move(onAction);
}

void ViewToolbar::setIconsShown(bool shown) {
    if (shown != m_iconsShown) {
        m_iconsShown = shown;
        invalidate();
    }
}

Rect ViewToolbar::pillBounds() const noexcept {
    const Rect area = contentBounds();
    const auto count = static_cast<float>(kViewActions.size());
    const float width = kButtonSize + (2.0F * kPillPadding);
    const float height = (count * kButtonSize) + ((count - 1.0F) * kGap) + (2.0F * kPillPadding);
    return Rect{
        .origin = {.x = area.left() + area.size.width - kMargin - width, .y = area.top() + kMargin},
        .size = {.width = width, .height = height}};
}

Rect ViewToolbar::buttonBounds(ViewAction action) const noexcept {
    const Rect pill = pillBounds();
    const auto index = static_cast<float>(indexOf(action));
    return Rect{.origin = {.x = pill.left() + kPillPadding,
                           .y = pill.top() + kPillPadding + (index * (kButtonSize + kGap))},
                .size = {.width = kButtonSize, .height = kButtonSize}};
}

std::optional<ViewAction> ViewToolbar::actionAt(Point position) const {
    for (const ViewAction action : kViewActions) {
        if (contains(buttonBounds(action), position)) {
            return action;
        }
    }
    return std::nullopt;
}

bool ViewToolbar::hitTest(Point position) const {
    return contains(pillBounds(), position);
}

coil::core::Reply ViewToolbar::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        if (down->button != coil::platform::PointerButton::Primary ||
            !contains(pillBounds(), down->position)) {
            return coil::core::Reply::unhandled();
        }
        m_pressed = actionAt(down->position);
        invalidate();
        return coil::core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent)) {
        if (up->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        const std::optional<ViewAction> pressed = std::exchange(m_pressed, std::nullopt);
        invalidate();
        if (pressed && actionAt(up->position) == pressed && m_onAction) {
            m_onAction(*pressed);
        }
        return coil::core::Reply::handled().releasePointer();
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        const std::optional<ViewAction> hovered = actionAt(move->position);
        if (hovered != m_hovered) {
            m_hovered = hovered;
            invalidate();
        }
        return m_pressed ? coil::core::Reply::handled() : coil::core::Reply::unhandled();
    }
    if (std::holds_alternative<coil::core::PointerLeave>(intent) && m_hovered) {
        m_hovered.reset();
        invalidate();
    }
    return coil::core::Reply::unhandled();
}

std::optional<coil::platform::CursorShape> ViewToolbar::cursor(Point position) const {
    return actionAt(position) ? std::optional{coil::platform::CursorShape::PointingHand}
                              : std::nullopt;
}

void ViewToolbar::paint(coil::render::Painter& painter) const {
    const Rect pill = pillBounds();
    const coil::render::CornerRadii round = coil::render::CornerRadii::all(pill.size.width / 2.0F);
    painter.fillRoundedRect(pill, round, kPill);
    painter.strokeBorder(pill, round, 1.0F, kPillBorder);
    const coil::render::StrokeStyle line{
        .width = 1.75F, .cap = coil::render::LineCap::Round, .join = coil::render::LineJoin::Round};
    for (const ViewAction action : kViewActions) {
        const Rect button = buttonBounds(action);
        const coil::render::CornerRadii disc = coil::render::CornerRadii::all(kButtonSize / 2.0F);
        if (m_pressed == action) {
            painter.fillRoundedRect(button, disc, kPressed);
        } else if (m_hovered == action) {
            painter.fillRoundedRect(button, disc, kHover);
        }
        const Point centre{.x = button.left() + (kButtonSize / 2.0F),
                           .y = button.top() + (kButtonSize / 2.0F)};
        const bool lit = action == ViewAction::ToggleIcons && m_iconsShown;
        painter.strokePath(actionShape(action, centre), line, lit ? kAccent : kIcon);
    }
}

coil::core::AutomationInfo ViewToolbar::automationInfo() const {
    return coil::core::AutomationInfo{.role = coil::core::AutomationRole::Group,
                                      .name = "View controls",
                                      .state = {},
                                      .actions = {}};
}

std::vector<coil::core::AutomationPart> ViewToolbar::automationParts() const {
    std::vector<coil::core::AutomationPart> parts;
    parts.reserve(kViewActions.size());
    for (const ViewAction action : kViewActions) {
        const bool toggle = action == ViewAction::ToggleIcons;
        std::string segment{nameOf(action)};
        std::ranges::transform(segment, segment.begin(), [](char letter) {
            return letter == ' ' ? '-' : static_cast<char>(std::tolower(letter));
        });
        parts.push_back(
            coil::core::AutomationPart{.segment = std::move(segment),
                                       .info = {.role = coil::core::AutomationRole::Button,
                                                .name = std::string{nameOf(action)},
                                                .state = {.checked = toggle && m_iconsShown},
                                                .actions = {"press"}},
                                       .bounds = fromRoot(buttonBounds(action)),
                                       .children = {}});
    }
    return parts;
}

} // namespace viewport_demo
