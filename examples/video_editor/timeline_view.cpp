#include "timeline_view.hpp"

#include "footage.hpp"
#include "media.hpp"
#include "theme.hpp"
#include "timeline.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace video_editor {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;

constexpr float kClipInset = 3.0F;
constexpr float kClipRadius = 5.0F;
constexpr float kTextInset = 8.0F;
constexpr float kPerforation = 3.0F;
constexpr float kPerforationStep = 9.0F;
/// Room left after the timeline's end, in DIPs, so its last clip can be reached.
constexpr float kTailRoom = 48.0F;
/// DIPs between waveform samples.
constexpr float kWaveformStep = 3.0F;

Color withAlpha(Color color, float alpha) {
    color.a = alpha;
    return color;
}

bool contains(Rect rect, Point at) {
    return at.x >= rect.left() && at.x < rect.right() && at.y >= rect.top() && at.y < rect.bottom();
}

Rect inset(Rect rect, float by) {
    return Rect{.origin = {.x = rect.left() + by, .y = rect.top() + by},
                .size = {.width = std::max(0.0F, rect.size.width - (2.0F * by)),
                         .height = std::max(0.0F, rect.size.height - (2.0F * by))}};
}

/// "0:05", "1:20": minutes and seconds, for the ruler.
std::string rulerLabel(int seconds) {
    return std::format("{}:{:02}", seconds / 60, seconds % 60);
}

} // namespace

TimelineView::TimelineView(coil::core::UiContext& context, const TextCache& text,
                           Timeline& timeline, const MediaBin& media)
    : Widget(context)
    , m_text(&text)
    , m_timeline(&timeline)
    , m_media(&media) {}

void TimelineView::setPlayhead(double seconds) {
    const double placed = std::clamp(snapToFrame(seconds), 0.0, m_timeline->duration());
    if (placed != m_playhead) {
        m_playhead = placed;
        invalidate();
    }
}

void TimelineView::select(std::optional<ClipId> clip) {
    if (clip != m_selected) {
        m_selected = clip;
        invalidate();
    }
}

void TimelineView::setOnScrub(std::function<void(double)> onScrub) {
    m_onScrub = std::move(onScrub);
}

void TimelineView::setOnFilesDropped(DropHandler onDrop) {
    m_onDrop = std::move(onDrop);
}

void TimelineView::setOnSelect(std::function<void(std::optional<ClipId>)> onSelect) {
    m_onSelect = std::move(onSelect);
}

void TimelineView::setOnClipMoving(std::function<void(ClipId)> onMoving) {
    m_onMoving = std::move(onMoving);
}

void TimelineView::setOnClipMoved(std::function<void(ClipId)> onMoved) {
    m_onMoved = std::move(onMoved);
}

float TimelineView::xOf(double seconds) const noexcept {
    return contentBounds().left() + kHeaderWidth +
           (static_cast<float>(seconds) * kPixelsPerSecond) - m_scroll;
}

double TimelineView::secondsAt(float x) const noexcept {
    return static_cast<double>(x - contentBounds().left() - kHeaderWidth + m_scroll) /
           static_cast<double>(kPixelsPerSecond);
}

Rect TimelineView::rulerBounds() const noexcept {
    const Rect area = contentBounds();
    return Rect{
        .origin = {.x = area.left() + kHeaderWidth, .y = area.top()},
        .size = {.width = std::max(0.0F, area.size.width - kHeaderWidth), .height = kRulerHeight}};
}

Rect TimelineView::laneBounds(std::size_t track) const noexcept {
    const Rect area = contentBounds();
    return Rect{
        .origin = {.x = area.left() + kHeaderWidth,
                   .y = area.top() + kRulerHeight + (static_cast<float>(track) * kLaneHeight)},
        .size = {.width = std::max(0.0F, area.size.width - kHeaderWidth), .height = kLaneHeight}};
}

Rect TimelineView::clipRect(const Clip& clip, std::size_t track) const noexcept {
    const Rect lane = laneBounds(track);
    const float left = xOf(clip.start);
    return Rect{.origin = {.x = left, .y = lane.top() + kClipInset},
                .size = {.width = xOf(clip.end()) - left,
                         .height = lane.size.height - (2.0F * kClipInset)}};
}

std::optional<Rect> TimelineView::clipBounds(ClipId id) const {
    const auto found = m_timeline->find(id);
    if (!found) {
        return std::nullopt;
    }
    return clipRect(found->first, found->second);
}

std::optional<std::size_t> TimelineView::laneAt(float y) const noexcept {
    for (std::size_t track = 0; track < m_timeline->tracks().size(); ++track) {
        const Rect lane = laneBounds(track);
        if (y >= lane.top() && y < lane.bottom()) {
            return track;
        }
    }
    return std::nullopt;
}

void TimelineView::setScroll(float offset) {
    const float content =
        (static_cast<float>(m_timeline->duration()) * kPixelsPerSecond) + kTailRoom;
    const float limit = std::max(0.0F, content - rulerBounds().size.width);
    const float placed = std::clamp(offset, 0.0F, limit);
    if (placed != m_scroll) {
        m_scroll = placed;
        invalidate();
    }
}

void TimelineView::scrubTo(float x) {
    const double before = m_playhead;
    setPlayhead(secondsAt(x));
    if (m_playhead != before && m_onScrub) {
        m_onScrub(m_playhead);
    }
}

coil::core::Reply TimelineView::onPress(Point at) {
    if (at.x < contentBounds().left() + kHeaderWidth) {
        return coil::core::Reply::handled();
    }
    if (contains(rulerBounds(), at)) {
        m_gesture = Scrubbing{};
        scrubTo(at.x);
        return coil::core::Reply::handled().capturePointer();
    }
    const std::optional<std::size_t> lane = laneAt(at.y);
    if (lane) {
        for (const Clip& clip : m_timeline->tracks().at(*lane).clips) {
            if (contains(clipRect(clip, *lane), at)) {
                select(clip.id);
                if (m_onSelect) {
                    m_onSelect(clip.id);
                }
                m_gesture = Dragging{.clip = clip.id, .grabOffset = secondsAt(at.x) - clip.start};
                return coil::core::Reply::handled().capturePointer();
            }
        }
    }
    if (m_selected) {
        select(std::nullopt);
        if (m_onSelect) {
            m_onSelect(std::nullopt);
        }
    }
    return coil::core::Reply::handled();
}

void TimelineView::onDrag(Point at) {
    if (std::holds_alternative<Scrubbing>(m_gesture)) {
        scrubTo(at.x);
        return;
    }
    auto* drag = std::get_if<Dragging>(&m_gesture);
    if (drag == nullptr) {
        return;
    }
    const auto before = m_timeline->find(drag->clip);
    if (!before) {
        return;
    }
    const double start = snapToFrame(secondsAt(at.x) - drag->grabOffset);
    std::size_t track = before->second;
    if (const std::optional<std::size_t> lane = laneAt(at.y);
        lane && m_timeline->tracks().at(*lane).kind == m_timeline->tracks().at(track).kind) {
        track = *lane;
    }
    if (!m_timeline->move(drag->clip, track, start) &&
        !m_timeline->move(drag->clip, before->second, start)) {
        return; // it would overlap a clip wherever it goes: it stays
    }
    const auto after = m_timeline->find(drag->clip);
    if (after && (after->first.start != before->first.start || after->second != before->second)) {
        drag->moved = true;
        invalidate();
        if (m_onMoving) {
            m_onMoving(drag->clip);
        }
    }
}

coil::core::Reply TimelineView::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        if (down->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        return onPress(down->position);
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        if (std::holds_alternative<std::monostate>(m_gesture)) {
            return coil::core::Reply::unhandled();
        }
        onDrag(move->position);
        return coil::core::Reply::handled();
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent)) {
        if (std::holds_alternative<std::monostate>(m_gesture) ||
            up->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        onDrag(up->position);
        if (const auto* drag = std::get_if<Dragging>(&m_gesture); drag != nullptr && drag->moved) {
            const ClipId moved = drag->clip;
            m_gesture = std::monostate{};
            if (m_onMoved) {
                m_onMoved(moved);
            }
        }
        m_gesture = std::monostate{};
        return coil::core::Reply::handled().releasePointer();
    }
    if (const auto* drop = std::get_if<coil::core::DropFiles>(&intent)) {
        if (m_onDrop) {
            const double seconds =
                std::clamp(secondsAt(drop->position.x), 0.0, m_timeline->duration());
            m_onDrop(drop->paths, laneAt(drop->position.y), seconds);
        }
        return coil::core::Reply::handled();
    }
    if (const auto* scroll = std::get_if<coil::core::Scroll>(&intent)) {
        setScroll(m_scroll + ((scroll->deltaX - scroll->deltaY) * kScrollStep));
        return coil::core::Reply::handled();
    }
    return coil::core::Reply::unhandled();
}

coil::foundation::Size
TimelineView::measureContent(const coil::layout::BoxConstraints& constraints) {
    const float lanes =
        kRulerHeight + (static_cast<float>(m_timeline->tracks().size()) * kLaneHeight);
    return constraints.constrain(coil::foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 800.0F,
        .height =
            constraints.hasBoundedHeight() ? std::max(lanes, constraints.maxHeight()) : lanes});
}

void TimelineView::paintRuler(coil::render::Painter& painter) const {
    const Rect ruler = rulerBounds();
    painter.fillRect(ruler, theme::kPanelRaised);
    painter.pushClip(ruler);
    coil::render::Path ticks;
    const auto halves = static_cast<int>(m_timeline->duration() * 2.0);
    for (int half = 0; half <= halves; ++half) {
        const float x = xOf(static_cast<double>(half) / 2.0);
        const bool whole = half % 2 == 0;
        const bool major = half % 10 == 0;
        float length = whole ? 7.0F : 4.0F;
        if (major) {
            length = 12.0F;
        }
        ticks.moveTo({.x = x, .y = ruler.bottom()}).lineTo({.x = x, .y = ruler.bottom() - length});
        if (major) {
            if (const coil::render::MeasuredText* label = m_text->text(rulerLabel(half / 2))) {
                painter.drawGlyphRun(
                    Point{.x = x + 4.0F, .y = ruler.top() + 2.0F + label->baseline}, label->run,
                    theme::kDimText);
            }
        }
    }
    painter.strokePath(ticks, coil::render::StrokeStyle{.width = 1.0F}, theme::kDimText);
    painter.popClip();
}

void TimelineView::paintClip(coil::render::Painter& painter, const Clip& clip,
                             std::size_t track) const {
    const Rect rect = clipRect(clip, track);
    const auto radii = coil::render::CornerRadii::all(kClipRadius);
    const std::array<Color, 2> palette = paletteOf(clip, *m_media);
    painter.fillRoundedRect(
        rect, radii,
        coil::render::LinearGradient{.start = {.x = rect.left(), .y = rect.top()},
                                     .end = {.x = rect.right(), .y = rect.top()},
                                     .stops = {{.offset = 0.0F, .color = palette.at(0)},
                                               {.offset = 1.0F, .color = palette.at(1)}}});
    painter.pushClip(rect);
    if (isVideo(clip.footage)) {
        // Film perforations along both edges.
        coil::render::Path holes;
        // Holes start 4 DIPs in and stop before one would cross the right edge.
        const auto count = static_cast<int>(
            std::ceil(std::max(0.0F, (rect.size.width - 4.0F - kPerforation) / kPerforationStep)));
        for (int hole = 0; hole < count; ++hole) {
            const float x = rect.left() + 4.0F + (static_cast<float>(hole) * kPerforationStep);
            for (const float y : {rect.top() + 3.0F, rect.bottom() - 3.0F - kPerforation}) {
                holes.addRoundedRect(Rect{.origin = {.x = x, .y = y},
                                          .size = {.width = kPerforation, .height = kPerforation}},
                                     coil::render::CornerRadii::all(1.0F));
            }
        }
        painter.fillPath(holes, withAlpha(theme::kBlack, 0.35F));
    } else {
        // The waveform, mirrored about the clip's middle.
        const auto samples =
            static_cast<std::size_t>(std::max(2.0F, std::floor(rect.size.width / kWaveformStep)));
        const std::vector<float> levels = loudness(clip.footage, clip.length, samples);
        const float middle = rect.top() + (rect.size.height / 2.0F);
        const float reach = (rect.size.height / 2.0F) - 4.0F;
        coil::render::Path wave;
        for (std::size_t i = 0; i < levels.size(); ++i) {
            const float x = rect.left() + (rect.size.width * static_cast<float>(i) /
                                           static_cast<float>(levels.size() - 1));
            const Point point{.x = x, .y = middle - (levels.at(i) * reach)};
            if (i == 0) {
                wave.moveTo(point);
            } else {
                wave.lineTo(point);
            }
        }
        for (std::size_t i = levels.size(); i-- > 0;) {
            const float x = rect.left() + (rect.size.width * static_cast<float>(i) /
                                           static_cast<float>(levels.size() - 1));
            wave.lineTo({.x = x, .y = middle + (levels.at(i) * reach)});
        }
        painter.fillPath(wave.close(), withAlpha(theme::kWhite, 0.55F));
    }
    if (const coil::render::MeasuredText* title = m_text->text(titleOf(clip, *m_media))) {
        painter.drawGlyphRun(
            Point{.x = rect.left() + kTextInset, .y = rect.top() + 5.0F + title->baseline},
            title->run, theme::kWhite);
    }
    painter.popClip();
    if (clip.id == m_selected) {
        coil::render::Path outline;
        outline.addRoundedRect(inset(rect, 1.0F), radii);
        coil::render::StrokeStyle dashed{.width = 2.0F};
        dashed.dashes = {6.0F, 4.0F};
        painter.strokePath(outline, dashed, theme::kWhite);
    }
}

void TimelineView::paintLanes(coil::render::Painter& painter) const {
    const std::vector<Track>& tracks = m_timeline->tracks();
    for (std::size_t track = 0; track < tracks.size(); ++track) {
        painter.fillRect(laneBounds(track), track % 2 == 0 ? theme::kCanvas : theme::kLane);
    }
    const Rect area = contentBounds();
    painter.pushClip(Rect{.origin = {.x = area.left() + kHeaderWidth, .y = area.top()},
                          .size = {.width = std::max(0.0F, area.size.width - kHeaderWidth),
                                   .height = area.size.height}});
    for (std::size_t track = 0; track < tracks.size(); ++track) {
        for (const Clip& clip : tracks.at(track).clips) {
            paintClip(painter, clip, track);
        }
    }
    painter.popClip();
    for (std::size_t track = 0; track < tracks.size(); ++track) {
        const Rect lane = laneBounds(track);
        const Rect header{.origin = {.x = area.left(), .y = lane.top()},
                          .size = {.width = kHeaderWidth, .height = lane.size.height}};
        painter.fillRect(header, theme::kPanelRaised);
        painter.fillRect(Rect{.origin = {.x = header.right() - 1.0F, .y = header.top()},
                              .size = {.width = 1.0F, .height = header.size.height}},
                         theme::kBorder);
        if (const coil::render::MeasuredText* name = m_text->text(tracks.at(track).name)) {
            painter.drawGlyphRun(
                Point{.x = header.left() + kTextInset,
                      .y = header.top() + ((header.size.height - name->size.height) / 2.0F) +
                           name->baseline},
                name->run,
                tracks.at(track).kind == TrackKind::Video ? theme::kText : theme::kDimText);
        }
    }
}

void TimelineView::paintPlayhead(coil::render::Painter& painter) const {
    const Rect area = contentBounds();
    const Rect ruler = rulerBounds();
    const float x = xOf(m_playhead);
    painter.pushClip(Rect{.origin = {.x = ruler.left(), .y = area.top()},
                          .size = {.width = ruler.size.width, .height = area.size.height}});
    coil::render::Path line;
    line.moveTo({.x = x, .y = ruler.top() + 12.0F}).lineTo({.x = x, .y = area.bottom()});
    painter.strokePath(line, coil::render::StrokeStyle{.width = 1.5F}, theme::kPlayhead);
    coil::render::Path head;
    head.moveTo({.x = x - 6.0F, .y = ruler.top() + 3.0F})
        .lineTo({.x = x + 6.0F, .y = ruler.top() + 3.0F})
        .lineTo({.x = x + 6.0F, .y = ruler.top() + 12.0F})
        .lineTo({.x = x, .y = ruler.top() + 19.0F})
        .lineTo({.x = x - 6.0F, .y = ruler.top() + 12.0F})
        .close();
    painter.fillPath(head, theme::kPlayhead);
    painter.popClip();
}

void TimelineView::paint(coil::render::Painter& painter) const {
    const Rect area = contentBounds();
    painter.fillRect(area, theme::kCanvas);
    painter.fillRect(
        Rect{.origin = area.origin, .size = {.width = kHeaderWidth, .height = kRulerHeight}},
        theme::kPanelRaised);
    paintRuler(painter);
    paintLanes(painter);
    paintPlayhead(painter);
}

coil::core::AutomationInfo TimelineView::automationInfo() const {
    coil::core::AutomationInfo info;
    info.role = coil::core::AutomationRole::Group;
    info.name = "Timeline";
    info.value = timecode(m_playhead);
    return info;
}

} // namespace video_editor
