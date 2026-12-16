#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/scroll_view.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>
#include <variant>

namespace coil::widgets {

namespace {

using foundation::Point;
using foundation::Rect;
using foundation::Size;
using layout::Axis;
using layout::BoxConstraints;

/// Holds the content of a scroll view. Its parent places the content; it only cuts it off.
class Clip final : public core::Widget {
public:
    explicit Clip(core::UiContext& context)
        : Widget(context) {}

protected:
    void arrangeContent(Rect /*contentBounds*/) override {}

    [[nodiscard]] bool hitTest(Point /*position*/) const override { return false; }
};

/// The smallest change of `offset` that brings [from, to) into a view of `view` starting at
/// `offset`.
float revealed(float offset, float view, float from, float to) {
    if (from < offset || to - from > view) {
        return from;
    }
    return std::max(offset, to - view);
}

} // namespace

ScrollBar::ScrollBar(core::UiContext& context, Axis axis, ScrollBarStyle style)
    : Widget(context)
    , m_axis(axis)
    , m_style(style) {}

void ScrollBar::setRange(float content, float view, float offset) {
    m_content = content;
    m_view = view;
    m_offset = offset;
}

void ScrollBar::setOnScroll(std::function<void(float)> onScroll) {
    m_onScroll = std::move(onScroll);
}

float ScrollBar::range() const {
    return std::max(m_content - m_view, 0.0F);
}

float ScrollBar::trackLength() const {
    const Size size = contentBounds().size;
    return m_axis == Axis::Horizontal ? size.width : size.height;
}

float ScrollBar::along(Point position) const {
    const Point origin = contentBounds().origin;
    return m_axis == Axis::Horizontal ? position.x - origin.x : position.y - origin.y;
}

float ScrollBar::thumbLength() const {
    const float track = trackLength();
    return std::min(std::max(track * m_view / m_content, m_style.minThumb), track);
}

Rect ScrollBar::thumbBounds() const {
    const Rect bar = contentBounds();
    if (range() <= 0.0F) {
        return Rect{.origin = bar.origin, .size = {}};
    }
    const float length = thumbLength();
    const float start = (trackLength() - length) * std::clamp(m_offset / range(), 0.0F, 1.0F);
    const float across = std::max(m_style.thickness - (2.0F * m_style.thumbInset), 0.0F);
    if (m_axis == Axis::Horizontal) {
        return Rect{.origin = {.x = bar.left() + start, .y = bar.top() + m_style.thumbInset},
                    .size = {.width = length, .height = across}};
    }
    return Rect{.origin = {.x = bar.left() + m_style.thumbInset, .y = bar.top() + start},
                .size = {.width = across, .height = length}};
}

void ScrollBar::request(float offset) const {
    if (m_onScroll) {
        m_onScroll(std::clamp(offset, 0.0F, range()));
    }
}

core::Reply ScrollBar::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::PointerEnter>(intent) ||
        std::holds_alternative<core::PointerLeave>(intent)) {
        m_hovered = std::holds_alternative<core::PointerEnter>(intent);
        invalidate();
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        if (down->button != platform::PointerButton::Primary || range() <= 0.0F) {
            return core::Reply::unhandled();
        }
        const float at = along(down->position);
        const Rect thumb = thumbBounds();
        const float start = along(thumb.origin);
        if (at >= start && at < start + thumbLength()) {
            m_grip = at - start;
        } else {
            request(m_offset + (at < start ? -m_view : m_view));
        }
        return core::Reply::handled().capturePointer();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent); move != nullptr && m_grip) {
        if (const float free = trackLength() - thumbLength(); free > 0.0F) {
            request((along(move->position) - *m_grip) / free * range());
        }
        return core::Reply::handled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && up->button == platform::PointerButton::Primary) {
        m_grip.reset();
        invalidate();
        return core::Reply::handled().releasePointer();
    }
    return core::Reply::unhandled();
}

Size ScrollBar::measureContent(const BoxConstraints& constraints) {
    return constraints.constrain(
        m_axis == Axis::Horizontal ? Size{.width = m_style.minThumb, .height = m_style.thickness}
                                   : Size{.width = m_style.thickness, .height = m_style.minThumb});
}

void ScrollBar::paint(render::Painter& painter) const {
    painter.fillRect(contentBounds(), m_style.track);
    const Rect thumb = thumbBounds();
    painter.fillRoundedRect(
        thumb, render::CornerRadii::all(std::min(thumb.size.width, thumb.size.height) / 2.0F),
        m_hovered || m_grip ? m_style.hoveredThumb : m_style.thumb);
}

core::AutomationInfo ScrollBar::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Slider,
                                .value = static_cast<double>(m_offset),
                                .state = {},
                                .actions = {}};
}

ScrollView::ScrollView(core::UiContext& context, ScrollViewStyle style)
    : Widget(context)
    , m_style(style)
    , m_clip(&addChild(std::make_unique<Clip>(context)))
    , m_verticalBar(&addChild(std::make_unique<ScrollBar>(context, Axis::Vertical, style.bar)))
    , m_horizontalBar(
          &addChild(std::make_unique<ScrollBar>(context, Axis::Horizontal, style.bar))) {
    m_verticalBar->setOnScroll([this](float y) { scrollTo({.x = m_offset.x, .y = y}); });
    m_horizontalBar->setOnScroll([this](float x) { scrollTo({.x = x, .y = m_offset.y}); });
}

void ScrollView::adopt(std::unique_ptr<core::Widget> content) {
    while (m_clip->childCount() > 0) {
        m_clip->removeChild(m_clip->childAt(0));
    }
    m_clip->addChild(std::move(content));
    m_offset = {};
}

bool ScrollView::scrolls(Axis axis) const noexcept {
    return m_style.axes == ScrollAxes::Both ||
           (m_style.axes == ScrollAxes::Horizontal) == (axis == Axis::Horizontal);
}

Point ScrollView::clamped(Point offset) const {
    return Point{.x = std::clamp(offset.x, 0.0F, m_maxOffset.x),
                 .y = std::clamp(offset.y, 0.0F, m_maxOffset.y)};
}

void ScrollView::scrollTo(Point offset) {
    const Point to = clamped(offset);
    if (to != m_offset) {
        m_offset = to;
        invalidate();
    }
}

Rect ScrollView::viewBounds() const {
    return m_clip->bounds();
}

void ScrollView::reveal(Rect area) {
    const Rect view = viewBounds();
    // In the content's own coordinates.
    const float left = area.left() - view.left() + m_offset.x;
    const float top = area.top() - view.top() + m_offset.y;
    scrollTo({.x = revealed(m_offset.x, view.size.width, left, left + area.size.width),
              .y = revealed(m_offset.y, view.size.height, top, top + area.size.height)});
}

Size ScrollView::measureIn(Size view) {
    if (m_clip->childCount() == 0) {
        return view;
    }
    const BoxConstraints constraints =
        BoxConstraints::create(
            view.width, scrolls(Axis::Horizontal) ? layout::kUnbounded : view.width, view.height,
            scrolls(Axis::Vertical) ? layout::kUnbounded : view.height)
            .value_or(BoxConstraints{});
    return m_clip->childAt(0).measure(constraints);
}

Size ScrollView::measureContent(const BoxConstraints& constraints) {
    if (m_clip->childCount() == 0) {
        return constraints.constrain({});
    }
    // As large as the content, as far as that is allowed.
    const BoxConstraints natural =
        BoxConstraints::create(
            0.0F, scrolls(Axis::Horizontal) ? layout::kUnbounded : constraints.maxWidth(), 0.0F,
            scrolls(Axis::Vertical) ? layout::kUnbounded : constraints.maxHeight())
            .value_or(BoxConstraints{});
    return constraints.constrain(m_clip->childAt(0).measure(natural));
}

void ScrollView::arrangeContent(Rect contentBounds) {
    // A bar takes room from the view, which may make the other one necessary: two rounds settle it.
    const float bar = m_style.bar.thickness;
    bool vertical = false;
    bool horizontal = false;
    Size view;
    Size content;
    for (int round = 0; round < 3; ++round) {
        view =
            Size{.width = std::max(contentBounds.size.width - (vertical ? bar : 0.0F), 0.0F),
                 .height = std::max(contentBounds.size.height - (horizontal ? bar : 0.0F), 0.0F)};
        content = measureIn(view);
        vertical = vertical || content.height > view.height;
        horizontal = horizontal || content.width > view.width;
    }
    m_maxOffset = Point{.x = std::max(content.width - view.width, 0.0F),
                        .y = std::max(content.height - view.height, 0.0F)};
    m_offset = clamped(m_offset);
    m_clip->arrange(Rect{.origin = contentBounds.origin, .size = view});
    if (m_clip->childCount() > 0) {
        m_clip->childAt(0).arrange(Rect{.origin = {.x = contentBounds.left() - m_offset.x,
                                                   .y = contentBounds.top() - m_offset.y},
                                        .size = content});
    }
    m_verticalBar->setRange(content.height, view.height, m_offset.y);
    m_verticalBar->arrange(
        Rect{.origin = {.x = contentBounds.left() + view.width, .y = contentBounds.top()},
             .size = {.width = vertical ? bar : 0.0F, .height = view.height}});
    m_horizontalBar->setRange(content.width, view.width, m_offset.x);
    m_horizontalBar->arrange(
        Rect{.origin = {.x = contentBounds.left(), .y = contentBounds.top() + view.height},
             .size = {.width = view.width, .height = horizontal ? bar : 0.0F}});
}

core::Reply ScrollView::onIntent(const core::RoutedIntent& event) {
    const auto* scroll = std::get_if<core::Scroll>(&event.intent());
    if (scroll == nullptr) {
        return core::Reply::unhandled();
    }
    const Point before = m_offset;
    scrollTo({.x = m_offset.x + (scroll->deltaX * m_style.step),
              .y = m_offset.y - (scroll->deltaY * m_style.step)});
    return m_offset != before ? core::Reply::handled() : core::Reply::unhandled();
}

} // namespace coil::widgets
