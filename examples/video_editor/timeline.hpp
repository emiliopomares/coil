#pragma once

#include "footage.hpp"

#include <coil/foundation/error.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace video_editor {

/// Frames per second of the timeline: timecodes count frames, and the playhead moves in frames.
inline constexpr int kFramesPerSecond = 30;

/// "MM:SS:FF" for `seconds` (frames rounded down); negative times count as 0.
[[nodiscard]] std::string timecode(double seconds);

/// `seconds` snapped to the nearest whole frame.
[[nodiscard]] double snapToFrame(double seconds) noexcept;

enum class TrackKind : std::uint8_t { Video, Audio };

struct ClipId {
    std::uint32_t value = 0;

    friend constexpr auto operator<=>(ClipId, ClipId) = default;
};

/// Identifies an imported picture in the editor's MediaBin; 0 is none.
struct StillId {
    std::uint32_t value = 0;

    friend constexpr auto operator<=>(StillId, StillId) = default;
};

/// A piece of footage placed on a track.
struct Clip {
    ClipId id;
    Footage footage = Footage::Sunset;
    StillId still;       ///< The picture shown, for Footage::Still.
    double start = 0.0;  ///< Seconds from the timeline's start.
    double length = 0.0; ///< Seconds, > 0.

    [[nodiscard]] double end() const noexcept { return start + length; }

    [[nodiscard]] bool covers(double time) const noexcept { return time >= start && time < end(); }

    friend bool operator==(const Clip&, const Clip&) = default;
};

/// A row of clips that never overlap, in start order.
struct Track {
    std::string name;
    TrackKind kind = TrackKind::Video;
    std::vector<Clip> clips;
};

/// What the preview shows at a time: a clip and how far into it.
struct Shot {
    Clip clip;
    double offset = 0.0; ///< Seconds into the clip.
};

/// Tracks of clips over a fixed duration. Tracks are kept in display order, top first; at any time
/// the first video track with a clip there is the one shown.
class Timeline {
public:
    /// An empty timeline of `duration` seconds (> 0).
    explicit Timeline(double duration);

    [[nodiscard]] double duration() const noexcept { return m_duration; }

    [[nodiscard]] const std::vector<Track>& tracks() const noexcept { return m_tracks; }

    /// Adds a track at the bottom; returns its index.
    std::size_t addTrack(std::string name, TrackKind kind);

    /// Places `footage` on track `track` from `start` for `length` seconds, showing `still` if it
    /// is Footage::Still. Fails with InvalidArgument if the track does not exist, the footage's
    /// kind (video or audio) is not the track's, the clip does not fit in [0, duration], or it
    /// overlaps another clip.
    [[nodiscard]] coil::foundation::Expected<ClipId>
    addClip(std::size_t track, Footage footage, double start, double length, StillId still = {});

    /// The clip with `id` and the index of its track, if any.
    [[nodiscard]] std::optional<std::pair<Clip, std::size_t>> find(ClipId id) const;

    /// Moves clip `id` to track `track` at `start`, clamped into [0, duration - length]. Fails with
    /// NotFound for an unknown clip, InvalidArgument for a track that does not exist or is of the
    /// other kind, or if the clip would overlap another; nothing changes on failure.
    [[nodiscard]] coil::foundation::Expected<void> move(ClipId id, std::size_t track, double start);

    /// What is shown at `time`: the first video track's clip there, if any.
    [[nodiscard]] std::optional<Shot> shotAt(double time) const;

private:
    [[nodiscard]] static bool fits(const Track& track, double start, double length,
                                   std::optional<ClipId> ignoring);

    double m_duration;
    std::vector<Track> m_tracks;
    std::uint32_t m_nextId = 1;
};

/// The demo's timeline: 24 seconds; tracks V2 and V1 (video) and A1 (audio) with a few clips.
[[nodiscard]] Timeline demoTimeline();

} // namespace video_editor
