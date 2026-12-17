#pragma once

#include "media.hpp"
#include "timeline.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/timeline_view.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace video_editor {

/// The editor's Timeline on a coil::widgets::TimelineView, which runs the gestures. Clips are
/// filled with their footage's colours; video clips carry film perforations, audio clips their
/// waveform. A clip only moves into lanes of its kind, where it overlaps no other. Files dropped on
/// it are reported with the lane and time under the drop.
///
/// Clips of imported pictures take their name and colours from `media`.
class ClipTimeline final : public coil::widgets::TimelineView {
public:
    /// Borrows everything, which must outlive it.
    ClipTimeline(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                 coil::render::FontId font, float fontSize, Timeline& timeline,
                 const MediaBin& media);

    /// Shows the timeline as it is now.
    void refresh();

    [[nodiscard]] std::optional<ClipId> selectedClip() const;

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

protected:
    [[nodiscard]] bool moveClip(coil::widgets::TimelineClipId id, std::size_t track,
                                double start) override;
    void clipMoved(coil::widgets::TimelineClipId id) override;
    void playheadMoved() override;
    void selectionChanged() override;
    [[nodiscard]] bool filesDropped(const std::vector<std::string>& paths,
                                    std::optional<std::size_t> track, double seconds) override;
    void paintClip(coil::render::Painter& painter, const coil::widgets::TimelineClip& clip,
                   coil::foundation::Rect rect) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    Timeline* m_timeline;
    const MediaBin* m_media;
    std::function<void(double)> m_onScrub;
    std::function<void(std::optional<ClipId>)> m_onSelect;
    std::function<void(ClipId)> m_onMoving;
    std::function<void(ClipId)> m_onMoved;
    DropHandler m_onDrop;
};

} // namespace video_editor
