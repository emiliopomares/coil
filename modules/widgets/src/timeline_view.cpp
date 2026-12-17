#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/timeline_view.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

using core::Reply;
using foundation::Point;
using foundation::Rect;
using foundation::Size;

constexpr float kTextInset = 8.0F;
/// Room after the end, in DIPs, so that the last clip can be reached.
constexpr float kTailRoom = 48.0F;
/// The ruler's labels are at least this far apart, in DIPs.
constexpr float kLabelRoom = 100.0F;
/// Ticks from one label to the next.
constexpr int kTicksPerLabel = 10;

[[nodiscard]] bool contains(Rect rect, Point at) noexcept {
    return at.x >= rect.left() && at.x < rect.right() && at.y >= rect.top() && at.y < rect.bottom();
}

/// "0:05", "1:20": minutes and seconds.
[[nodiscard]] std::string rulerLabel(int seconds) {
    return std::format("{}:{:02}", seconds / 60, seconds % 60);
}

/// How many seconds apart the ruler's labels are.
[[nodiscard]] int labelStep(float pixelsPerSecond) noexcept {
    constexpr std::array kSteps{1, 5, 10, 30, 60, 300, 600};
    const auto* const fits = std::ranges::find_if(kSteps, [pixelsPerSecond](int step) {
        return static_cast<float>(step) * pixelsPerSecond >= kLabelRoom;
    });
    return fits != kSteps.end() ? *fits : 3600;
}

} // namespace

TimelineView::TimelineView(core::UiContext& context, const render::TextShaper& shaper,
                           TimelineStyle style, double duration)
    : Widget(context)
    , m_style(style)
    , m_texts(shaper, style.text.font, style.text.size)
    , m_duration(duration) {
    COIL_EXPECTS(duration > 0.0);
    COIL_EXPECTS(style.pixelsPerSecond > 0.0F);
}

void TimelineView::setTracks(std::vector<TimelineTrack> tracks) {
    m_tracks = std::move(tracks);
    invalidate();
    if (m_selected && !find(*m_selected)) {
        m_selected.reset();
        selectionChanged();
    }
}

void TimelineView::setDuration(double seconds) {
    COIL_EXPECTS(seconds > 0.0);
    if (seconds != m_duration) {
        m_duration = seconds;
        setPlayhead(m_playhead);
        setScrollOffset(m_scroll);
        invalidate();
    }
}

void TimelineView::setFramesPerSecond(double rate) {
    COIL_EXPECTS(rate >= 0.0);
    m_framesPerSecond = rate;
    setPlayhead(m_playhead);
}

double TimelineView::onFrame(double seconds) const noexcept {
    return m_framesPerSecond > 0.0 ? std::round(seconds * m_framesPerSecond) / m_framesPerSecond
                                   : seconds;
}

void TimelineView::setPlayhead(double seconds) {
    const double placed = std::clamp(onFrame(seconds), 0.0, m_duration);
    if (placed != m_playhead) {
        m_playhead = placed;
        invalidate();
    }
}

void TimelineView::select(std::optional<TimelineClipId> clip) {
    if (clip && !find(*clip)) {
        clip.reset();
    }
    if (clip != m_selected) {
        m_selected = clip;
        invalidate();
    }
}

void TimelineView::choose(std::optional<TimelineClipId> clip) {
    if (clip != m_selected) {
        select(clip);
        selectionChanged();
    }
}

// ---- What is where ----

float TimelineView::scrollLimit() const noexcept {
    const float all = (static_cast<float>(m_duration) * m_style.pixelsPerSecond) + kTailRoom;
    return std::max(0.0F, all - rulerBounds().size.width);
}

void TimelineView::setScrollOffset(float offset) {
    const float placed = std::clamp(offset, 0.0F, scrollLimit());
    if (placed != m_scroll) {
        m_scroll = placed;
        invalidate();
    }
}

float TimelineView::xOf(double seconds) const noexcept {
    return contentBounds().left() + m_style.headerWidth +
           (static_cast<float>(seconds) * m_style.pixelsPerSecond) - m_scroll;
}

double TimelineView::secondsAt(float x) const noexcept {
    return static_cast<double>(x - contentBounds().left() - m_style.headerWidth + m_scroll) /
           static_cast<double>(m_style.pixelsPerSecond);
}

Rect TimelineView::rulerBounds() const noexcept {
    const Rect area = contentBounds();
    return Rect{.origin = {.x = area.left() + m_style.headerWidth, .y = area.top()},
                .size = {.width = std::max(0.0F, area.size.width - m_style.headerWidth),
                         .height = m_style.rulerHeight}};
}

Rect TimelineView::laneBounds(std::size_t track) const noexcept {
    const Rect ruler = rulerBounds();
    return Rect{.origin = {.x = ruler.left(),
                           .y = ruler.bottom() + (static_cast<float>(track) * m_style.laneHeight)},
                .size = {.width = ruler.size.width, .height = m_style.laneHeight}};
}

Rect TimelineView::rectOf(const TimelineClip& clip, std::size_t track) const noexcept {
    const Rect lane = laneBounds(track);
    const float left = xOf(clip.start);
    return Rect{.origin = {.x = left, .y = lane.top() + m_style.clipInset},
                .size = {.width = std::max(xOf(clip.end()) - left, 0.0F),
                         .height = lane.size.height - (2.0F * m_style.clipInset)}};
}

std::optional<TimelineView::Place> TimelineView::find(TimelineClipId id) const {
    for (std::size_t track = 0; track < m_tracks.size(); ++track) {
        const std::vector<TimelineClip>& clips = m_tracks.at(track).clips;
        const auto found = std::ranges::find(clips, id, &TimelineClip::id);
        if (found != clips.end()) {
            return Place{.clip = &*found, .track = track};
        }
    }
    return std::nullopt;
}

std::optional<Rect> TimelineView::clipBounds(TimelineClipId id) const {
    const std::optional<Place> place = find(id);
    return place ? std::optional{rectOf(*place->clip, place->track)} : std::nullopt;
}

std::optional<std::size_t> TimelineView::laneAt(float y) const noexcept {
    for (std::size_t track = 0; track < m_tracks.size(); ++track) {
        const Rect lane = laneBounds(track);
        if (y >= lane.top() && y < lane.bottom()) {
            return track;
        }
    }
    return std::nullopt;
}

// ---- Input ----

bool TimelineView::filesDropped(const std::vector<std::string>& /*paths*/,
                                std::optional<std::size_t> /*track*/, double /*seconds*/) {
    return false;
}

void TimelineView::scrubTo(float x) {
    const double before = m_playhead;
    setPlayhead(secondsAt(x));
    if (m_playhead != before) {
        playheadMoved();
    }
}

Reply TimelineView::onPress(Point at) {
    if (at.x < rulerBounds().left()) {
        return Reply::handled();
    }
    if (contains(rulerBounds(), at)) {
        m_gesture = Scrubbing{};
        scrubTo(at.x);
        return Reply::handled().capturePointer();
    }
    if (const std::optional<std::size_t> lane = laneAt(at.y)) {
        for (const TimelineClip& clip : std::views::reverse(m_tracks.at(*lane).clips)) {
            if (contains(rectOf(clip, *lane), at)) {
                const TimelineClipId id = clip.id;
                m_gesture = Dragging{.clip = id, .grab = secondsAt(at.x) - clip.start};
                choose(id);
                return Reply::handled().capturePointer();
            }
        }
    }
    choose(std::nullopt);
    return Reply::handled();
}

void TimelineView::dragClip(Dragging& drag, Point at) {
    const std::optional<Place> before = find(drag.clip);
    if (!before) {
        return; // Gone meanwhile.
    }
    const double wasAt = before->clip->start;
    const std::size_t own = before->track;
    const double start = onFrame(secondsAt(at.x) - drag.grab);
    const std::size_t lane = laneAt(at.y).value_or(own);
    if (lane == own && start == wasAt) {
        return;
    }
    if (!moveClip(drag.clip, lane, start) &&
        (lane == own || start == wasAt || !moveClip(drag.clip, own, start))) {
        return; // It may not go there: it stays.
    }
    const std::optional<Place> after = find(drag.clip);
    drag.hasMoved = drag.hasMoved || !after || after->track != own || after->clip->start != wasAt;
}

void TimelineView::onDrag(Point at) {
    if (std::holds_alternative<Scrubbing>(m_gesture)) {
        scrubTo(at.x);
    } else if (auto* drag = std::get_if<Dragging>(&m_gesture)) {
        dragClip(*drag, at);
    }
}

Reply TimelineView::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    const bool isIdle = std::holds_alternative<std::monostate>(m_gesture);
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        if (down->button != platform::PointerButton::Primary) {
            return Reply::unhandled();
        }
        return onPress(down->position);
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent); move != nullptr && !isIdle) {
        onDrag(move->position);
        return Reply::handled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && !isIdle && up->button == platform::PointerButton::Primary) {
        onDrag(up->position);
        const auto gesture = std::exchange(m_gesture, std::monostate{});
        if (const auto* drag = std::get_if<Dragging>(&gesture); drag != nullptr && drag->hasMoved) {
            clipMoved(drag->clip);
        }
        return Reply::handled().releasePointer();
    }
    if (const auto* drop = std::get_if<core::DropFiles>(&intent)) {
        const double seconds = std::clamp(secondsAt(drop->position.x), 0.0, m_duration);
        return filesDropped(drop->paths, laneAt(drop->position.y), seconds) ? Reply::handled()
                                                                            : Reply::unhandled();
    }
    if (const auto* scroll = std::get_if<core::Scroll>(&intent)) {
        setScrollOffset(m_scroll + ((scroll->deltaX - scroll->deltaY) * m_style.scrollStep));
        return Reply::handled();
    }
    return Reply::unhandled();
}

// ---- Layout and painting ----

Size TimelineView::measureContent(const layout::BoxConstraints& constraints) {
    const float lanes =
        m_style.rulerHeight + (static_cast<float>(m_tracks.size()) * m_style.laneHeight);
    return constraints.constrain(
        Size{.width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 800.0F,
             .height = constraints.hasBoundedHeight() ? std::max(lanes, constraints.maxHeight())
                                                      : lanes});
}

void TimelineView::arrangeContent(Rect contentBounds) {
    Widget::arrangeContent(contentBounds);
    m_scroll = std::clamp(m_scroll, 0.0F, scrollLimit()); // It may be wider now.
}

void TimelineView::paintLabel(render::Painter& painter, std::string_view text, Rect rect,
                              render::Color color) const {
    const render::MeasuredText* const line = m_texts.fitted(text, rect.size.width);
    if (line != nullptr) {
        painter.drawGlyphRun(Point{.x = rect.left(), .y = rect.top() + line->baseline}, line->run,
                             color);
    }
}

void TimelineView::paintRuler(render::Painter& painter) const {
    const Rect ruler = rulerBounds();
    painter.fillRect(ruler, m_style.header);
    painter.pushClip(ruler);
    const int seconds = labelStep(m_style.pixelsPerSecond);
    const double tick = static_cast<double>(seconds) / kTicksPerLabel;
    // Only those in view, with the label of one that is just out of it.
    const int first =
        std::max(static_cast<int>(secondsAt(ruler.left()) / tick) - kTicksPerLabel, 0);
    const int last = static_cast<int>(std::min(secondsAt(ruler.right()), m_duration) / tick);
    render::Path ticks;
    for (int i = first; i <= last; ++i) {
        const float x = xOf(static_cast<double>(i) * tick);
        const bool isLabelled = i % kTicksPerLabel == 0;
        float length = i % 2 == 0 ? 7.0F : 4.0F;
        if (isLabelled) {
            length = 12.0F;
            const Rect room{.origin = {.x = x + 4.0F, .y = ruler.top() + 2.0F},
                            .size = {.width = kLabelRoom, .height = ruler.size.height}};
            paintLabel(painter, rulerLabel(i / kTicksPerLabel * seconds), room, m_style.dimText);
        }
        ticks.moveTo({.x = x, .y = ruler.bottom()}).lineTo({.x = x, .y = ruler.bottom() - length});
    }
    painter.strokePath(ticks, render::StrokeStyle{.width = 1.0F}, m_style.dimText);
    painter.popClip();
}

void TimelineView::paintClip(render::Painter& painter, const TimelineClip& clip, Rect rect) const {
    painter.fillRoundedRect(rect, render::CornerRadii::all(m_style.clipRadius), clip.color);
    paintLabel(painter, clip.label,
               Rect{.origin = {.x = rect.left() + kTextInset, .y = rect.top() + 5.0F},
                    .size = {.width = std::max(rect.size.width - (2.0F * kTextInset), 0.0F),
                             .height = rect.size.height}},
               m_style.text.color);
}

void TimelineView::paintLanes(render::Painter& painter) const {
    for (std::size_t track = 0; track < m_tracks.size(); ++track) {
        painter.fillRect(laneBounds(track), track % 2 == 0 ? m_style.lane : m_style.otherLane);
    }
    const Rect area = contentBounds();
    const Rect ruler = rulerBounds();
    painter.pushClip(Rect{.origin = ruler.origin,
                          .size = {.width = ruler.size.width, .height = area.size.height}});
    for (std::size_t track = 0; track < m_tracks.size(); ++track) {
        for (const TimelineClip& clip : m_tracks.at(track).clips) {
            const Rect rect = rectOf(clip, track);
            if (rect.right() <= ruler.left() || rect.left() >= ruler.right()) {
                continue;
            }
            painter.pushClip(rect);
            paintClip(painter, clip, rect);
            painter.popClip();
            if (clip.id == m_selected) {
                render::Path outline;
                outline.addRoundedRect(
                    Rect{.origin = {.x = rect.left() + 1.0F, .y = rect.top() + 1.0F},
                         .size = {.width = std::max(rect.size.width - 2.0F, 0.0F),
                                  .height = std::max(rect.size.height - 2.0F, 0.0F)}},
                    render::CornerRadii::all(m_style.clipRadius));
                render::StrokeStyle dashed{.width = 2.0F};
                dashed.dashes = {6.0F, 4.0F};
                painter.strokePath(outline, dashed, m_style.selected);
            }
        }
    }
    painter.popClip();
}

void TimelineView::paintNames(render::Painter& painter) const {
    const Rect area = contentBounds();
    painter.fillRect(Rect{.origin = area.origin,
                          .size = {.width = m_style.headerWidth, .height = m_style.rulerHeight}},
                     m_style.header);
    for (std::size_t track = 0; track < m_tracks.size(); ++track) {
        const Rect lane = laneBounds(track);
        const Rect header{.origin = {.x = area.left(), .y = lane.top()},
                          .size = {.width = m_style.headerWidth, .height = lane.size.height}};
        painter.fillRect(header, m_style.header);
        painter.fillRect(Rect{.origin = {.x = header.right() - 1.0F, .y = header.top()},
                              .size = {.width = 1.0F, .height = header.size.height}},
                         m_style.border);
        const TimelineTrack& shown = m_tracks.at(track);
        const float width = std::max(header.size.width - (2.0F * kTextInset), 0.0F);
        if (const render::MeasuredText* const name = m_texts.fitted(shown.name, width)) {
            painter.drawGlyphRun(Point{.x = header.left() + kTextInset,
                                       .y = header.top() +
                                            ((header.size.height - name->size.height) / 2.0F) +
                                            name->baseline},
                                 name->run, shown.isDimmed ? m_style.dimText : m_style.text.color);
        }
    }
}

void TimelineView::paintPlayhead(render::Painter& painter) const {
    const Rect ruler = rulerBounds();
    const float bottom = contentBounds().bottom();
    const float x = xOf(m_playhead);
    painter.pushClip(Rect{.origin = ruler.origin,
                          .size = {.width = ruler.size.width, .height = bottom - ruler.top()}});
    render::Path line;
    line.moveTo({.x = x, .y = ruler.top() + 12.0F}).lineTo({.x = x, .y = bottom});
    painter.strokePath(line, render::StrokeStyle{.width = 1.5F}, m_style.playhead);
    render::Path head;
    head.moveTo({.x = x - 6.0F, .y = ruler.top() + 3.0F})
        .lineTo({.x = x + 6.0F, .y = ruler.top() + 3.0F})
        .lineTo({.x = x + 6.0F, .y = ruler.top() + 12.0F})
        .lineTo({.x = x, .y = ruler.top() + 19.0F})
        .lineTo({.x = x - 6.0F, .y = ruler.top() + 12.0F})
        .close();
    painter.fillPath(head, m_style.playhead);
    painter.popClip();
}

void TimelineView::paint(render::Painter& painter) const {
    painter.fillRect(contentBounds(), m_style.lane);
    paintRuler(painter);
    paintLanes(painter);
    paintNames(painter);
    paintPlayhead(painter);
}

core::AutomationInfo TimelineView::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Group,
                                .name = "Timeline",
                                .value = std::format("{:.2f}", m_playhead),
                                .state = {},
                                .actions = {}};
}

} // namespace coil::widgets
