#include "timeline.hpp"

#include "footage.hpp"

#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace video_editor {

namespace {

using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::makeUnexpected;

TrackKind kindOf(Footage footage) {
    return isVideo(footage) ? TrackKind::Video : TrackKind::Audio;
}

} // namespace

std::string timecode(double seconds) {
    const auto frames =
        static_cast<long long>(std::floor((std::max(0.0, seconds) * kFramesPerSecond) + 1e-6));
    const long long totalSeconds = frames / kFramesPerSecond;
    return std::format("{:02}:{:02}:{:02}", totalSeconds / 60, totalSeconds % 60,
                       frames % kFramesPerSecond);
}

double snapToFrame(double seconds) noexcept {
    return std::round(seconds * kFramesPerSecond) / kFramesPerSecond;
}

Timeline::Timeline(double duration)
    : m_duration(duration) {}

std::size_t Timeline::addTrack(std::string name, TrackKind kind) {
    m_tracks.push_back(Track{.name = std::move(name), .kind = kind, .clips = {}});
    return m_tracks.size() - 1;
}

Expected<ClipId> Timeline::addClip(std::size_t track, Footage footage, double start, double length,
                                   StillId still) {
    if (track >= m_tracks.size() || m_tracks.at(track).kind != kindOf(footage)) {
        return makeUnexpected(
            ErrorCode::InvalidArgument,
            std::format("no {} track {}", isVideo(footage) ? "video" : "audio", track));
    }
    if (!(length > 0.0) || start < 0.0 || start + length > m_duration) {
        return makeUnexpected(ErrorCode::InvalidArgument, "the clip does not fit the timeline");
    }
    if (!fits(m_tracks.at(track), start, length, std::nullopt)) {
        return makeUnexpected(ErrorCode::InvalidArgument, "the clip overlaps another");
    }
    const ClipId id{.value = m_nextId++};
    std::vector<Clip>& clips = m_tracks.at(track).clips;
    clips.push_back(
        Clip{.id = id, .footage = footage, .still = still, .start = start, .length = length});
    std::ranges::sort(clips, {}, &Clip::start);
    return id;
}

std::optional<std::pair<Clip, std::size_t>> Timeline::find(ClipId id) const {
    for (std::size_t track = 0; track < m_tracks.size(); ++track) {
        for (const Clip& clip : m_tracks.at(track).clips) {
            if (clip.id == id) {
                return std::pair{clip, track};
            }
        }
    }
    return std::nullopt;
}

Expected<void> Timeline::move(ClipId id, std::size_t track, double start) {
    const std::optional<std::pair<Clip, std::size_t>> found = find(id);
    if (!found) {
        return makeUnexpected(ErrorCode::NotFound, std::format("no clip {}", id.value));
    }
    const auto& [clip, from] = *found;
    if (track >= m_tracks.size() || m_tracks.at(track).kind != m_tracks.at(from).kind) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("clip {} cannot go to track {}", id.value, track));
    }
    const double placed = std::clamp(start, 0.0, m_duration - clip.length);
    if (!fits(m_tracks.at(track), placed, clip.length, id)) {
        return makeUnexpected(ErrorCode::InvalidArgument, "the clip would overlap another");
    }
    std::erase_if(m_tracks.at(from).clips, [id](const Clip& each) { return each.id == id; });
    std::vector<Clip>& clips = m_tracks.at(track).clips;
    Clip moved = clip;
    moved.start = placed;
    clips.push_back(moved);
    std::ranges::sort(clips, {}, &Clip::start);
    return {};
}

std::optional<Shot> Timeline::shotAt(double time) const {
    for (const Track& track : m_tracks) {
        if (track.kind != TrackKind::Video) {
            continue;
        }
        for (const Clip& clip : track.clips) {
            if (clip.covers(time)) {
                return Shot{.clip = clip, .offset = time - clip.start};
            }
        }
    }
    return std::nullopt;
}

bool Timeline::fits(const Track& track, double start, double length,
                    std::optional<ClipId> ignoring) {
    return std::ranges::none_of(track.clips, [&](const Clip& other) {
        return other.id != ignoring && start < other.end() && other.start < start + length;
    });
}

Timeline demoTimeline() {
    Timeline timeline{24.0};
    const std::size_t v2 = timeline.addTrack("V2", TrackKind::Video);
    const std::size_t v1 = timeline.addTrack("V1", TrackKind::Video);
    const std::size_t a1 = timeline.addTrack("A1", TrackKind::Audio);
    const auto place = [&timeline](std::size_t track, Footage footage, double start,
                                   double length) {
        const Expected<ClipId> placed = timeline.addClip(track, footage, start, length);
        COIL_EXPECTS(placed.has_value()); // the demo's own layout always fits
    };
    place(v1, Footage::Sunset, 0.0, 7.0);
    place(v1, Footage::Ocean, 7.0, 6.0);
    place(v1, Footage::Forest, 13.0, 8.0);
    place(v2, Footage::Neon, 9.0, 3.0);
    place(a1, Footage::Music, 0.0, 14.0);
    place(a1, Footage::Voiceover, 15.0, 7.0);
    return timeline;
}

} // namespace video_editor
