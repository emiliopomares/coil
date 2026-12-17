#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/notification_layer.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>

namespace coil::widgets {

using foundation::Expected;
using foundation::Point;
using foundation::Rect;
using foundation::Size;

namespace {

/// The strip that tells the kind, and the room for the cross.
constexpr float kStrip = 4.0F;
constexpr float kCloseRoom = 26.0F;
/// Between the text and the action under it.
constexpr float kActionGap = 6.0F;

bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() && point.x < rect.right() &&
           point.y < rect.bottom();
}

} // namespace

NotificationLayer::NotificationLayer(core::UiContext& context, const render::TextShaper& shaper,
                                     const platform::Clock& clock, NotificationStyle style)
    : Widget(context)
    , m_shaper{&shaper}
    , m_clock{&clock}
    , m_style{style} {
    COIL_EXPECTS(style.most > 0);
}

Expected<void> NotificationLayer::notify(Notification notification) {
    const TextStyle& style = m_style.text;
    const float room = m_style.width - kStrip - m_style.padding - kCloseRoom;
    auto lines =
        render::layoutText(*m_shaper, style.font, style.size, notification.text,
                           {.flow = render::TextFlow::Wrap, .maxWidth = std::max(room, 1.0F)});
    auto action = render::measureText(*m_shaper, style.font, style.size, notification.action);
    if (!lines || !action) {
        return std::unexpected{lines ? action.error() : lines.error()};
    }
    if (m_shown.size() == m_style.most) {
        m_shown.erase(m_shown.begin());
    }
    m_shown.push_back({.what = std::move(notification),
                       .lines = std::move(*lines),
                       .action = std::move(*action),
                       .since = m_clock->now(),
                       .until = m_clock->now() + m_style.duration,
                       .box = {}});
    waitForNext();
    invalidate();
    return {};
}

const std::string& NotificationLayer::text(std::size_t index) const {
    return m_shown.at(index).what.text;
}

void NotificationLayer::dismiss(std::size_t index) {
    COIL_EXPECTS(index < m_shown.size());
    m_shown.erase(std::next(m_shown.begin(), static_cast<std::ptrdiff_t>(index)));
    invalidate();
}

float NotificationLayer::heightOf(const Shown& shown) const {
    const float action = shown.what.action.empty() ? 0.0F : shown.action.size.height + kActionGap;
    return shown.lines.size.height + action + (2.0F * m_style.padding);
}

Rect NotificationLayer::boxBounds(std::size_t index) const {
    return m_shown.at(index).box;
}

Rect NotificationLayer::closeBounds(std::size_t index) const {
    const Rect box = m_shown.at(index).box;
    return {.origin = {.x = box.right() - kCloseRoom, .y = box.top()},
            .size = {.width = kCloseRoom, .height = kCloseRoom}};
}

std::optional<Rect> NotificationLayer::actionBounds(std::size_t index) const {
    const Shown& shown = m_shown.at(index);
    if (shown.what.action.empty()) {
        return std::nullopt;
    }
    return Rect{.origin = {.x = shown.box.left() + kStrip + m_style.padding,
                           .y = shown.box.bottom() - m_style.padding - shown.action.size.height},
                .size = shown.action.size};
}

std::optional<std::size_t> NotificationLayer::indexAt(Point position) const {
    const auto found = std::ranges::find_if(
        m_shown, [position](const Shown& shown) { return contains(shown.box, position); });
    if (found == m_shown.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(std::distance(m_shown.begin(), found));
}

void NotificationLayer::waitForNext() const {
    platform::FrameScheduler* const frames = context().frameScheduler();
    if (frames == nullptr || m_hovered) {
        return;
    }
    const auto now = m_clock->now();
    std::optional<platform::Clock::TimePoint> next;
    for (const Shown& shown : m_shown) {
        if (shown.what.stays) {
            continue;
        }
        const auto fades = shown.until - m_style.fade;
        const auto at = fades > now ? fades : shown.until;
        next = next ? std::min(*next, at) : at;
    }
    if (next) {
        frames->requestFrameAfter(
            std::max(*next - m_clock->now(), platform::Clock::Duration::zero()));
    }
}

float NotificationLayer::opacityOf(const Shown& shown) const {
    if (!frameTime() || m_style.fade <= platform::Clock::Duration::zero()) {
        return 1.0F; // Without frames it would stay half there.
    }
    const auto now = m_clock->now();
    auto left = now - shown.since;
    if (!shown.what.stays && !m_hovered) {
        left = std::min(left, shown.until - now);
    }
    return std::clamp(std::chrono::duration<float>(left) /
                          std::chrono::duration<float>(m_style.fade),
                      0.0F, 1.0F);
}

void NotificationLayer::setHovered(bool hovered) {
    if (hovered == m_hovered) {
        return;
    }
    m_hovered = hovered;
    if (!hovered) { // They may have been read just now: each gets its whole time again.
        for (Shown& shown : m_shown) {
            shown.until = m_clock->now() + m_style.duration;
        }
        waitForNext();
    }
}

void NotificationLayer::press(Point position) {
    const std::optional<std::size_t> index = indexAt(position);
    if (!index) {
        return;
    }
    if (contains(closeBounds(*index), position)) {
        dismiss(*index);
        return;
    }
    if (const std::optional<Rect> action = actionBounds(*index);
        action && contains(*action, position)) {
        const std::function<void()> act = std::move(m_shown.at(*index).what.onAction);
        dismiss(*index);
        if (act) {
            act();
        }
    }
}

core::Reply NotificationLayer::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::PointerEnter>(intent) ||
        std::holds_alternative<core::PointerLeave>(intent)) {
        setHovered(std::holds_alternative<core::PointerEnter>(intent));
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent);
        down != nullptr && down->button == platform::PointerButton::Primary) {
        press(down->position);
        return core::Reply::handled();
    }
    return std::holds_alternative<core::PointerUp>(intent) ? core::Reply::handled()
                                                           : core::Reply::unhandled();
}

Size NotificationLayer::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(Size{});
}

void NotificationLayer::arrangeContent(Rect contentBounds) {
    if (!m_hovered) {
        const auto now = m_clock->now();
        std::erase_if(
            m_shown, [now](const Shown& shown) { return !shown.what.stays && shown.until <= now; });
        waitForNext();
    }
    if (std::ranges::any_of(m_shown,
                            [this](const Shown& shown) { return opacityOf(shown) < 1.0F; })) {
        requestNextFrame();
    }
    const float width = std::min(
        m_style.width, std::max(contentBounds.size.width - (2.0F * m_style.spacing), 0.0F));
    float bottom = contentBounds.bottom() - m_style.spacing;
    for (Shown& shown : std::views::reverse(m_shown)) {
        const float height = heightOf(shown);
        shown.box = {
            .origin = {.x = contentBounds.right() - m_style.spacing - width, .y = bottom - height},
            .size = {.width = width, .height = height}};
        bottom -= height + m_style.spacing;
    }
}

render::Color NotificationLayer::colorOf(NotificationKind kind) const {
    switch (kind) {
    case NotificationKind::Info:
        return m_style.info;
    case NotificationKind::Success:
        return m_style.success;
    case NotificationKind::Warning:
        return m_style.warning;
    case NotificationKind::Error:
        return m_style.error;
    }
    return m_style.info;
}

void NotificationLayer::paint(render::Painter& painter) const {
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    for (std::size_t index = 0; index < m_shown.size(); ++index) {
        const Shown& shown = m_shown.at(index);
        const Rect box = shown.box;
        painter.pushOpacity(opacityOf(shown));
        painter.drawShadow(box, radii, m_style.shadow);
        painter.fillRoundedRect(box, radii, m_style.background);
        painter.fillRoundedRect(
            Rect{.origin = box.origin, .size = {.width = kStrip, .height = box.size.height}},
            {.topLeft = m_style.cornerRadius, .bottomLeft = m_style.cornerRadius},
            colorOf(shown.what.kind));
        painter.strokeBorder(box, radii, 1.0F, m_style.border);
        render::drawText(painter,
                         Rect{.origin = {.x = box.left() + kStrip + m_style.padding,
                                         .y = box.top() + m_style.padding},
                              .size = shown.lines.size},
                         shown.lines, m_style.text.color);
        if (const std::optional<Rect> action = actionBounds(index)) {
            painter.drawGlyphRun({.x = action->left(), .y = action->top() + shown.action.baseline},
                                 shown.action.run, m_style.action);
        }
        const Rect close = closeBounds(index);
        const Point at{.x = close.left() + (close.size.width / 2.0F),
                       .y = close.top() + (close.size.height / 2.0F)};
        constexpr float kHalf = 3.5F;
        render::Path cross;
        cross.moveTo({.x = at.x - kHalf, .y = at.y - kHalf})
            .lineTo({.x = at.x + kHalf, .y = at.y + kHalf})
            .moveTo({.x = at.x + kHalf, .y = at.y - kHalf})
            .lineTo({.x = at.x - kHalf, .y = at.y + kHalf});
        painter.strokePath(cross, {.width = 1.5F}, m_style.close);
        painter.popOpacity();
    }
}

bool NotificationLayer::hitTest(Point position) const {
    return indexAt(position).has_value();
}

core::AutomationInfo NotificationLayer::automationInfo() const {
    std::string texts;
    for (const Shown& shown : m_shown) {
        texts += (texts.empty() ? "" : "\n") + shown.what.text;
    }
    return core::AutomationInfo{.role = core::AutomationRole::List,
                                .name = std::move(texts),
                                .state = {.enabled = isEnabled()},
                                .actions = {}};
}

} // namespace coil::widgets
