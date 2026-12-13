#pragma once

#include "media.hpp"
#include "theme.hpp"
#include "timeline.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace video_editor {

/// The timeline: a ruler of seconds above one lane per track, each headed by its name, with its
/// clips as rounded bars filled with their footage's colours. Video clips carry film perforations;
/// audio clips their waveform. The selected clip has a dashed outline. The playhead is a red line
/// with a head on the ruler.
///
/// - A primary press on the ruler moves the playhead there and scrubs while dragged.
/// - A primary press on a clip selects it and drags it: along its lane, snapped to whole frames,
///   and into another lane of the same kind under the pointer. The timeline changes live.
/// - A primary press on an empty lane clears the selection.
/// - The wheel scrolls horizontally.
/// - Files dropped on it are reported with the lane and time under the drop.
///
/// Clips of imported pictures take their name and colours from `media`.
class TimelineView final : public coil::core::Widget {
public:
    static constexpr float kHeaderWidth = 56.0F;
    static constexpr float kRulerHeight = 26.0F;
    static constexpr float kLaneHeight = 46.0F;
    static constexpr float kPixelsPerSecond = 48.0F;
    /// DIPs scrolled per wheel step.
    static constexpr float kScrollStep = 40.0F;

    TimelineView(coil::core::UiContext& context, const TextCache& text, Timeline& timeline,
                 const MediaBin& media);

    [[nodiscard]] const Timeline& timeline() const noexcept { return *m_timeline; }

    [[nodiscard]] double playhead() const noexcept { return m_playhead; }

    /// Moves the playhead to `seconds` snapped to a frame and clamped into the timeline;
    /// invalidates on change. Does not call onScrub.
    void setPlayhead(double seconds);

    [[nodiscard]] std::optional<ClipId> selected() const noexcept { return m_selected; }

    /// Selects `clip` (nullopt: none); invalidates on change. Does not call onSelect.
    void select(std::optional<ClipId> clip);

    [[nodiscard]] float scrollOffset() const noexcept { return m_scroll; }

    /// The user moved the playhead (to the given seconds).
    void setOnScrub(std::function<void(double)> onScrub);
    /// Files were dropped on the timeline: their paths, the lane under the drop (none on the ruler
    /// or below the last lane) and the time under it, in seconds (clamped into the timeline).
    using DropHandler = std::function<void(const std::vector<std::string>& paths,
                                           std::optional<std::size_t> lane, double seconds)>;
    void setOnFilesDropped(DropHandler onDrop);
    /// The user selected a clip, or cleared the selection.
    void setOnSelect(std::function<void(std::optional<ClipId>)> onSelect);
    /// A drag moved a clip (called on every move that changed the timeline).
    void setOnClipMoving(std::function<void(ClipId)> onMoving);
    /// A drag that moved a clip ended.
    void setOnClipMoved(std::function<void(ClipId)> onMoved);

    /// The x of `seconds` (root coordinates), with the current scroll.
    [[nodiscard]] float xOf(double seconds) const noexcept;
    /// The seconds at `x`, unclamped.
    [[nodiscard]] double secondsAt(float x) const noexcept;
    /// The ruler's rectangle from the last layout (right of the headers).
    [[nodiscard]] coil::foundation::Rect rulerBounds() const noexcept;
    /// Lane `track`'s rectangle from the last layout (right of the headers).
    [[nodiscard]] coil::foundation::Rect laneBounds(std::size_t track) const noexcept;
    /// Where clip `id` is drawn, if it exists.
    [[nodiscard]] std::optional<coil::foundation::Rect> clipBounds(ClipId id) const;

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

protected:
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    struct Scrubbing {};

    struct Dragging {
        ClipId clip;
        double grabOffset = 0.0; ///< Seconds from the clip's start to where it was grabbed.
        bool moved = false;
    };

    [[nodiscard]] coil::core::Reply onPress(coil::foundation::Point at);
    void onDrag(coil::foundation::Point at);
    void scrubTo(float x);
    [[nodiscard]] std::optional<std::size_t> laneAt(float y) const noexcept;
    void setScroll(float offset);
    [[nodiscard]] coil::foundation::Rect clipRect(const Clip& clip,
                                                  std::size_t track) const noexcept;

    void paintRuler(coil::render::Painter& painter) const;
    void paintLanes(coil::render::Painter& painter) const;
    void paintClip(coil::render::Painter& painter, const Clip& clip, std::size_t track) const;
    void paintPlayhead(coil::render::Painter& painter) const;

    const TextCache* m_text;
    Timeline* m_timeline;
    const MediaBin* m_media;
    double m_playhead = 0.0;
    float m_scroll = 0.0F;
    std::optional<ClipId> m_selected;
    std::variant<std::monostate, Scrubbing, Dragging> m_gesture;
    std::function<void(double)> m_onScrub;
    std::function<void(std::optional<ClipId>)> m_onSelect;
    std::function<void(ClipId)> m_onMoving;
    std::function<void(ClipId)> m_onMoved;
    DropHandler m_onDrop;
};

} // namespace video_editor
