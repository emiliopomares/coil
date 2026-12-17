#include "timeline_view.hpp"

#include "footage.hpp"
#include "media.hpp"
#include "theme.hpp"
#include "timeline.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/timeline_view.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace video_editor {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;
using coil::widgets::TimelineClip;
using coil::widgets::TimelineClipId;
using coil::widgets::TimelineTrack;

constexpr float kTextInset = 8.0F;
constexpr float kPerforation = 3.0F;
constexpr float kPerforationStep = 9.0F;
/// DIPs between waveform samples.
constexpr float kWaveformStep = 3.0F;

Color withAlpha(Color color, float alpha) {
    color.a = alpha;
    return color;
}

void paintPerforations(coil::render::Painter& painter, Rect rect) {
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
}

void paintWaveform(coil::render::Painter& painter, const Clip& clip, Rect rect) {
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

coil::widgets::TimelineStyle timelineStyle(coil::render::FontId font, float fontSize) {
    coil::widgets::TimelineStyle style;
    style.text = {.font = font, .size = fontSize, .color = theme::kText};
    style.dimText = theme::kDimText;
    style.lane = theme::kCanvas;
    style.otherLane = theme::kLane;
    style.header = theme::kPanelRaised;
    style.border = theme::kBorder;
    style.playhead = theme::kPlayhead;
    style.selected = theme::kWhite;
    return style;
}

} // namespace

ClipTimeline::ClipTimeline(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                           coil::render::FontId font, float fontSize, Timeline& timeline,
                           const MediaBin& media)
    : TimelineView(context, shaper, timelineStyle(font, fontSize), timeline.duration())
    , m_timeline(&timeline)
    , m_media(&media) {
    setFramesPerSecond(kFramesPerSecond);
    refresh();
}

void ClipTimeline::refresh() {
    std::vector<TimelineTrack> tracks;
    tracks.reserve(m_timeline->tracks().size());
    for (const Track& track : m_timeline->tracks()) {
        TimelineTrack& made = tracks.emplace_back(TimelineTrack{
            .name = track.name, .clips = {}, .isDimmed = track.kind == TrackKind::Audio});
        made.clips.reserve(track.clips.size());
        for (const Clip& clip : track.clips) {
            made.clips.push_back({.id = clip.id.value,
                                  .start = clip.start,
                                  .length = clip.length,
                                  .label = std::string{titleOf(clip, *m_media)}});
        }
    }
    setTracks(std::move(tracks));
}

std::optional<ClipId> ClipTimeline::selectedClip() const {
    const std::optional<TimelineClipId> id = selected();
    return id ? std::optional{ClipId{.value = *id}} : std::nullopt;
}

void ClipTimeline::setOnScrub(std::function<void(double)> onScrub) {
    m_onScrub = std::move(onScrub);
}

void ClipTimeline::setOnFilesDropped(DropHandler onDrop) {
    m_onDrop = std::move(onDrop);
}

void ClipTimeline::setOnSelect(std::function<void(std::optional<ClipId>)> onSelect) {
    m_onSelect = std::move(onSelect);
}

void ClipTimeline::setOnClipMoving(std::function<void(ClipId)> onMoving) {
    m_onMoving = std::move(onMoving);
}

void ClipTimeline::setOnClipMoved(std::function<void(ClipId)> onMoved) {
    m_onMoved = std::move(onMoved);
}

bool ClipTimeline::moveClip(TimelineClipId id, std::size_t track, double start) {
    const ClipId clip{.value = id};
    const auto before = m_timeline->find(clip);
    if (!m_timeline->move(clip, track, start)) {
        return false;
    }
    refresh();
    if (m_timeline->find(clip) != before && m_onMoving) {
        m_onMoving(clip);
    }
    return true;
}

void ClipTimeline::clipMoved(TimelineClipId id) {
    if (m_onMoved) {
        m_onMoved(ClipId{.value = id});
    }
}

void ClipTimeline::playheadMoved() {
    if (m_onScrub) {
        m_onScrub(playhead());
    }
}

void ClipTimeline::selectionChanged() {
    if (m_onSelect) {
        m_onSelect(selectedClip());
    }
}

bool ClipTimeline::filesDropped(const std::vector<std::string>& paths,
                                std::optional<std::size_t> track, double seconds) {
    if (m_onDrop) {
        m_onDrop(paths, track, seconds);
    }
    return true;
}

void ClipTimeline::paintClip(coil::render::Painter& painter, const TimelineClip& clip,
                             Rect rect) const {
    const auto found = m_timeline->find(ClipId{.value = clip.id});
    if (!found) {
        return;
    }
    const Clip& placed = found->first;
    const std::array<Color, 2> palette = paletteOf(placed, *m_media);
    painter.fillRoundedRect(
        rect, coil::render::CornerRadii::all(style().clipRadius),
        coil::render::LinearGradient{.start = {.x = rect.left(), .y = rect.top()},
                                     .end = {.x = rect.right(), .y = rect.top()},
                                     .stops = {{.offset = 0.0F, .color = palette.at(0)},
                                               {.offset = 1.0F, .color = palette.at(1)}}});
    if (isVideo(placed.footage)) {
        paintPerforations(painter, rect);
    } else {
        paintWaveform(painter, placed, rect);
    }
    paintLabel(painter, clip.label,
               Rect{.origin = {.x = rect.left() + kTextInset, .y = rect.top() + 5.0F},
                    .size = {.width = std::max(rect.size.width - (2.0F * kTextInset), 0.0F),
                             .height = rect.size.height}},
               theme::kWhite);
}

coil::core::AutomationInfo ClipTimeline::automationInfo() const {
    coil::core::AutomationInfo info = TimelineView::automationInfo();
    info.value = timecode(playhead());
    return info;
}

} // namespace video_editor
