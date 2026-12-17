#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/text_cache.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace coil::widgets {

using TimelineClipId = std::uint32_t;

/// Something that lasts from `start` for `length` seconds.
struct TimelineClip {
    TimelineClipId id = 0;
    double start = 0.0;
    double length = 0.0;
    std::string label;
    render::Color color = render::Color::fromRgba8(0x15, 0x65, 0xC0);

    [[nodiscard]] double end() const noexcept { return start + length; }

    friend bool operator==(const TimelineClip&, const TimelineClip&) = default;
};

/// A lane of clips, the later ones on top.
struct TimelineTrack {
    std::string name;
    std::vector<TimelineClip> clips;
    bool isDimmed = false; ///< Its name is.

    friend bool operator==(const TimelineTrack&, const TimelineTrack&) = default;
};

struct TimelineStyle {
    TextStyle text;                                                     ///< Of names and clips.
    render::Color dimText = render::Color::fromRgba8(0x9A, 0x9A, 0xA6); ///< The ruler's too.
    render::Color lane = render::Color::fromRgba8(0x15, 0x15, 0x1A);
    render::Color otherLane = render::Color::fromRgba8(0x1B, 0x1B, 0x21); ///< Every other one.
    render::Color header = render::Color::fromRgba8(0x2A, 0x2A, 0x33);    ///< And the ruler.
    render::Color border = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    render::Color playhead = render::Color::fromRgba8(0xF2, 0xC2, 0x30);
    render::Color selected = render::Color::fromRgba8(0xFF, 0xFF, 0xFF);
    float headerWidth = 56.0F;
    float rulerHeight = 26.0F;
    float laneHeight = 46.0F;
    float clipInset = 3.0F; ///< Above and below a clip.
    float clipRadius = 5.0F;
    float pixelsPerSecond = 48.0F;
    float scrollStep = 40.0F; ///< DIPs per wheel step.
};

/// Clips on lanes over time, under a ruler of seconds, with a playhead: for editors of video,
/// animation and sound. The view draws a copy of the tracks and runs the gestures; the application
/// keeps them, and derives from this class to be told of every edit. After each change it calls
/// setTracks again.
///
/// A press on the ruler moves the playhead there, and scrubs while dragged. A press on a clip
/// selects it, and drags it along its lane and into others, as far as the application lets it; one
/// on an empty lane selects nothing. The wheel scrolls along the time. The selected clip has a
/// dashed outline.
///
/// Times are in seconds. Hooks run inside event handling: they must not destroy the view (defer
/// that). Automation: role Group, value = the playhead's time. UI thread only. Borrows the shaper,
/// which must outlive it.
class TimelineView : public core::Widget {
public:
    /// Shows `tracks` from now on, the first on top. A selected clip that is gone is not selected
    /// any more. Precondition: ids are unique.
    void setTracks(std::vector<TimelineTrack> tracks);

    [[nodiscard]] const std::vector<TimelineTrack>& tracks() const noexcept { return m_tracks; }

    [[nodiscard]] double duration() const noexcept { return m_duration; }

    /// What the ruler spans, and the playhead may reach. Precondition: > 0.
    void setDuration(double seconds);

    /// The playhead and dragged clips stay on whole frames of this many a second; 0 (the default):
    /// anywhere. Precondition: not negative.
    void setFramesPerSecond(double rate);

    [[nodiscard]] double playhead() const noexcept { return m_playhead; }

    /// Moves the playhead to a frame within the duration. Does not call playheadMoved.
    void setPlayhead(double seconds);

    [[nodiscard]] std::optional<TimelineClipId> selected() const noexcept { return m_selected; }

    /// Selects a clip that exists, or none. Does not call selectionChanged.
    void select(std::optional<TimelineClipId> clip);

    [[nodiscard]] float scrollOffset() const noexcept { return m_scroll; }

    /// Scrolls along the time, within the duration.
    void setScrollOffset(float offset);

    /// The x of `seconds` (window DIPs) as scrolled now, and the seconds at `x`, which may be out
    /// of the duration.
    [[nodiscard]] float xOf(double seconds) const noexcept;
    [[nodiscard]] double secondsAt(float x) const noexcept;

    /// From the last layout, right of the names: the ruler, lane `track`, and where clip `id` is.
    [[nodiscard]] foundation::Rect rulerBounds() const noexcept;
    [[nodiscard]] foundation::Rect laneBounds(std::size_t track) const noexcept;
    [[nodiscard]] std::optional<foundation::Rect> clipBounds(TimelineClipId id) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    TimelineView(core::UiContext& context, const render::TextShaper& shaper, TimelineStyle style,
                 double duration);

    [[nodiscard]] const TimelineStyle& style() const noexcept { return m_style; }

    /// Writes `text` at the top left of `rect`, cut to it with an ellipsis.
    void paintLabel(render::Painter& painter, std::string_view text, foundation::Rect rect,
                    render::Color color) const;

    /// The user drags clip `id` to `start` on `track`. Moves it if it may go there, and calls
    /// setTracks; else returns false, and the view asks for the same time on the clip's own track.
    [[nodiscard]] virtual bool moveClip(TimelineClipId id, std::size_t track, double start) = 0;

    /// A drag that moved clip `id` is over.
    virtual void clipMoved(TimelineClipId /*id*/) {}

    /// The user moved the playhead, or selected another clip or none.
    virtual void playheadMoved() {}

    virtual void selectionChanged() {}

    /// Files were dropped at `seconds`, within the duration, on lane `track` if on one. False: not
    /// taken.
    [[nodiscard]] virtual bool filesDropped(const std::vector<std::string>& paths,
                                            std::optional<std::size_t> track, double seconds);
    /// Draws a clip, at `rect`; by default a bar in its colour, with its label. What is outside
    /// `rect` is cut off.
    virtual void paintClip(render::Painter& painter, const TimelineClip& clip,
                           foundation::Rect rect) const;

    /// All the width there is, and at least the height of its lanes.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    struct Scrubbing {};

    struct Dragging {
        TimelineClipId clip = 0;
        double grab = 0.0; ///< Seconds from the clip's start to where it was grabbed.
        bool hasMoved = false;
    };

    struct Place {
        const TimelineClip* clip = nullptr;
        std::size_t track = 0;
    };

    [[nodiscard]] std::optional<Place> find(TimelineClipId id) const;
    [[nodiscard]] foundation::Rect rectOf(const TimelineClip& clip,
                                          std::size_t track) const noexcept;
    [[nodiscard]] std::optional<std::size_t> laneAt(float y) const noexcept;
    [[nodiscard]] double onFrame(double seconds) const noexcept;
    [[nodiscard]] float scrollLimit() const noexcept;

    [[nodiscard]] core::Reply onPress(foundation::Point at);
    void onDrag(foundation::Point at);
    void dragClip(Dragging& drag, foundation::Point at);
    void scrubTo(float x);
    /// For the user: selects, and tells if that is a change.
    void choose(std::optional<TimelineClipId> clip);

    void paintRuler(render::Painter& painter) const;
    void paintLanes(render::Painter& painter) const;
    void paintNames(render::Painter& painter) const;
    void paintPlayhead(render::Painter& painter) const;

    TimelineStyle m_style;
    TextCache m_texts;
    std::vector<TimelineTrack> m_tracks;
    double m_duration;
    double m_framesPerSecond = 0.0;
    double m_playhead = 0.0;
    float m_scroll = 0.0F;
    std::optional<TimelineClipId> m_selected;
    std::variant<std::monostate, Scrubbing, Dragging> m_gesture;
};

} // namespace coil::widgets
