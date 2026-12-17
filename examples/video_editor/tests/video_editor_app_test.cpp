// video_editor: the whole app on fakes, driven by pointer input.
#include "media.hpp"
#include "video_editor_app.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/render/text.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Expected;
using coil::foundation::Point;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::PointerPressed;
using coil::platform::PointerReleased;
using coil::platform::WindowId;
using coil::platform::testing::FakeClock;
using coil::platform::testing::FakeWindowSystem;
using coil::render::DrawCommand;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FontId;
using coil::render::RenderTargetId;
using coil::render::SurfaceId;
using coil::render::testing::FakeTextEngine;
using coil::render::testing::RecordingRenderBackend;

constexpr PointerId kMouse{.value = 1};
constexpr RenderTargetId kTarget{.value = 1};
/// The preview's surface: the first the app makes.
constexpr SurfaceId kPreview{.value = 1};
constexpr int kMaxWaits = 60;

/// Where the Play button is in the 1280 x 820 window. The vertical splitter gives the top
/// round(0.6 x (820 - 6)) = 488 DIPs, the horizontal one gives the preview panel
/// round(0.7 x (1280 - 6)) = 892. The panel's transport row is its last 40 DIPs inside a 10-DIP
/// padding (438 to 478), with the 36-DIP buttons centred in it, 12 apart, the middle one Play.
constexpr Point kPlay{.x = 10.0F + (872.0F / 2.0F), .y = 458.0F};

/// The newest frame's texts and where each starts (baseline origin).
struct Seen {
    std::vector<std::string> texts;
    std::vector<Point> origins;
    /// The meshes filled with a gradient: the histogram's luma area.
    std::vector<coil::render::Mesh> gradientMeshes;

    [[nodiscard]] bool shows(const std::string& text) const {
        return std::ranges::find(texts, text) != texts.end();
    }

    /// A point just above the start of `text`'s baseline, or far outside the window.
    [[nodiscard]] Point at(const std::string& text) const {
        const auto found = std::ranges::find(texts, text);
        if (found == texts.end()) {
            return Point{.x = -1000, .y = -1000};
        }
        const Point origin = origins.at(static_cast<std::size_t>(found - texts.begin()));
        return Point{.x = origin.x + 2.0F, .y = origin.y - 3.0F};
    }
};

Seen seenIn(const DrawList& frame) {
    Seen seen;
    for (const DrawCommand& command : frame.commands()) {
        if (const auto* run = std::get_if<DrawGlyphRun>(&command)) {
            std::string text;
            for (const auto& glyph : run->run.glyphs) {
                text.push_back(static_cast<char>(glyph.glyph.value));
            }
            seen.texts.push_back(std::move(text));
            seen.origins.push_back(run->origin);
        } else if (const auto* mesh = std::get_if<coil::render::FillMesh>(&command);
                   mesh != nullptr &&
                   std::holds_alternative<coil::render::LinearGradient>(mesh->paint)) {
            seen.gradientMeshes.push_back(mesh->mesh);
        }
    }
    return seen;
}

/// The picture the fake loader gives for every PNG it knows: red on the left, blue on the right.
coil::Image testPicture() {
    coil::Image picture{4, 2};
    std::size_t index = 0;
    for (coil::Pixel& pixel : picture.pixels()) {
        pixel = index++ % 4 < 2 ? coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 255}
                                : coil::Pixel{.r = 0, .g = 0, .b = 255, .a = 255};
    }
    return picture;
}

/// Loads "a.png" and "b.png" from any folder; anything else is not found.
Expected<coil::Image> loadTestPicture(const std::string& path) {
    const std::string_view name = video_editor::fileNameOf(path);
    if (name == "a.png" || name == "b.png") {
        return testPicture();
    }
    return coil::foundation::makeUnexpected(coil::foundation::ErrorCode::NotFound, path);
}

/// Runs the editor on fakes. Before each wait, `script` gets the wait's number (from 1) and what
/// the newest frame showed, and may inject input; the window is closed once `done` holds (or
/// after kMaxWaits waits).
struct AppRun {
    using Script = std::function<void(int wait, AppRun&, WindowId, const Seen&)>;
    using Done = std::function<bool(const AppRun&, const Seen&)>;

    AppRun(Script script, Done done)
        : onWait(std::move(script))
        , finished(std::move(done))
        , result(run()) {}

    /// Installs the wait hook and runs the editor to its end; returns its exit code.
    int run() {
        windows.setWaitHook([this] {
            ++waits;
            const std::vector<WindowId> ids = windows.windows();
            if (ids.empty()) {
                return;
            }
            const Expected<std::vector<DrawList>> frames = renderer.frames(kTarget);
            seen = frames && !frames->empty() ? seenIn(frames->back()) : Seen{};
            preview = renderer.surfacePixels(kPreview).value_or(std::nullopt);
            if (finished(*this, seen) || waits >= kMaxWaits) {
                EXPECT_TRUE(windows.requestClose(ids.front()).has_value());
                return;
            }
            onWait(waits, *this, ids.front(), seen);
        });
        return video_editor::runVideoEditor(windows, windows, renderer, engine, font, clock, log,
                                            loadTestPicture);
    }

    void click(WindowId window, Point at) { drag(window, at, at); }

    void drag(WindowId window, Point from, Point to) {
        EXPECT_TRUE(windows
                        .injectInput(PointerPressed{.window = window,
                                                    .pointer = kMouse,
                                                    .button = PointerButton::Primary,
                                                    .position = from})
                        .has_value());
        EXPECT_TRUE(windows
                        .injectInput(PointerReleased{.window = window,
                                                     .pointer = kMouse,
                                                     .button = PointerButton::Primary,
                                                     .position = to})
                        .has_value());
    }

    [[nodiscard]] bool logged(const std::string& line) const {
        return log.str().contains(line + "\n");
    }

    Script onWait;
    Done finished;
    FakeClock clock;
    FakeWindowSystem windows{clock};
    RecordingRenderBackend renderer;
    FakeTextEngine engine;
    FontId font = engine.addFont({});
    std::ostringstream log;
    int waits = 0;
    Seen seen;
    std::optional<coil::Image> preview;
    int result;
};

/// `image`'s width, or 0 when there is none.
std::uint32_t widthOf(const std::optional<coil::Image>& image) {
    return image.has_value() ? image->width() : 0;
}

/// Whether both images exist and hold the same pixels.
bool samePixels(const std::optional<coil::Image>& a, const std::optional<coil::Image>& b) {
    return a.has_value() && b.has_value() && std::ranges::equal(a->pixels(), b->pixels());
}

TEST(VideoEditor, TheFirstFrameShowsThePanelsTheTimelineAndTheGradedPreview) {
    const AppRun run{[](int, AppRun&, WindowId, const Seen&) {},
                     [](const AppRun&, const Seen& seen) { return !seen.texts.empty(); }};
    EXPECT_EQ(run.result, 0);
    for (const char* text : {"Program", "Color", "Compound", "RGB", "Hue", "Saturation",
                             "Lightness", "Reset grade", "V1", "V2", "A1", "Sunset", "00:00:00"}) {
        EXPECT_TRUE(run.seen.shows(text)) << text;
    }
    EXPECT_EQ(widthOf(run.preview), video_editor::kPreviewSize.width);
    EXPECT_EQ(run.log.str(), "");
}

/// The timecode of the first "paused at" line, or "".
std::string pausedAt(const std::string& log) {
    const std::string marker = "paused at ";
    const std::size_t at = log.find(marker);
    return at == std::string::npos ? std::string{} : log.substr(at + marker.size(), 8);
}

/// Presses Play at wait 2, lets the clock run five half-second steps, and presses Pause at wait 8.
void playThenPause(int wait, AppRun& app, WindowId window, const Seen& /*seen*/) {
    if (wait == 2 || wait == 8) {
        app.click(window, kPlay);
    } else if (wait > 2 && wait < 8) {
        EXPECT_TRUE(app.clock.advance(std::chrono::milliseconds{500}).has_value());
    }
}

/// Whether the editor has paused and the frame shows the time it paused at.
bool pausedOnScreen(const AppRun& app, const Seen& seen) {
    const std::string paused = pausedAt(app.log.str());
    return !paused.empty() && seen.shows(paused);
}

TEST(VideoEditor, PlayAdvancesThePlayheadWithTheClockAndPauseStopsIt) {
    // Five half-second steps while playing; the fake's own waits add a little more.
    const AppRun run{playThenPause, pausedOnScreen};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.logged("playing")) << run.log.str();
    const std::string paused = pausedAt(run.log.str());
    EXPECT_GE(paused, "00:02:15") << run.log.str();
    EXPECT_LT(paused, "00:03:00") << run.log.str();
    EXPECT_TRUE(run.seen.shows(paused)) << "the preview shows where it paused";
}

/// What the grade test saw before grading and once graded.
struct GradeSnapshots {
    std::optional<coil::Image> before;
    std::optional<coil::Image> graded;
    Seen beforeSeen;
    Seen gradedSeen;
};

/// Drags Hue to -180° at wait 2 and presses Reset grade at wait 4, keeping what each frame showed.
void gradeThenReset(GradeSnapshots& snapshots, int wait, AppRun& app, WindowId window,
                    const Seen& seen) {
    if (wait == 2) {
        snapshots.before = app.preview;
        snapshots.beforeSeen = seen;
        app.click(window, seen.at("Hue")); // the far left of its track: -180°
    } else if (wait == 4) {
        snapshots.graded = app.preview;
        snapshots.gradedSeen = seen;
        app.click(window, seen.at("Reset grade"));
    }
}

/// The histogram's luma area follows the grade: it changes when graded and comes back on reset.
void expectHistogramFollowsTheGrade(const GradeSnapshots& snapshots, const Seen& last) {
    EXPECT_FALSE(snapshots.beforeSeen.gradientMeshes.empty()) << "the luma area";
    EXPECT_NE(snapshots.beforeSeen.gradientMeshes, snapshots.gradedSeen.gradientMeshes)
        << "the histogram measures the graded frame";
    EXPECT_EQ(snapshots.beforeSeen.gradientMeshes, last.gradientMeshes);
}

TEST(VideoEditor, GradeSlidersRegradeThePreviewAndResetUndoesIt) {
    GradeSnapshots snapshots;
    const AppRun run{
        [&snapshots](int wait, AppRun& app, WindowId window, const Seen& seen) {
            gradeThenReset(snapshots, wait, app, window, seen);
        },
        [](const AppRun& app, const Seen& /*seen*/) { return app.logged("grade reset"); }};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.logged("hue: -180°")) << run.log.str();
    ASSERT_TRUE(snapshots.before.has_value() && snapshots.graded.has_value());
    EXPECT_FALSE(samePixels(snapshots.before, snapshots.graded)) << "regraded";
    EXPECT_TRUE(samePixels(snapshots.before, run.preview)) << "reset";
    expectHistogramFollowsTheGrade(snapshots, run.seen);
}

/// The middle of the histogram, from its luma area: where the neutral tone curve passes.
Point middleOfTheHistogram(const Seen& seen) {
    if (seen.gradientMeshes.empty()) {
        return Point{.x = -1000, .y = -1000};
    }
    const auto& vertices = seen.gradientMeshes.front().vertices;
    Point least = vertices.front().position;
    Point most = least;
    for (const coil::render::MeshVertex& vertex : vertices) {
        least = {.x = std::min(least.x, vertex.position.x),
                 .y = std::min(least.y, vertex.position.y)};
        most = {.x = std::max(most.x, vertex.position.x), .y = std::max(most.y, vertex.position.y)};
    }
    return Point{.x = (least.x + most.x) / 2.0F, .y = (least.y + most.y) / 2.0F};
}

TEST(VideoEditor, TheToneCurveOverTheHistogramRegradesThePreviewAndResetUndoesIt) {
    std::optional<coil::Image> before;
    std::optional<coil::Image> graded;
    const AppRun run{
        [&](int wait, AppRun& app, WindowId window, const Seen& seen) {
            if (wait == 2) {
                before = app.preview;
                const Point from = middleOfTheHistogram(seen);
                app.drag(window, from, {.x = from.x, .y = from.y - 40.0F});
            } else if (wait == 4) {
                graded = app.preview;
                app.click(window, seen.at("Reset grade"));
            }
        },
        [](const AppRun& app, const Seen& /*seen*/) { return app.logged("grade reset"); }};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.logged("tone curve: 3 points")) << run.log.str();
    EXPECT_TRUE(before.has_value() && graded.has_value());
    EXPECT_FALSE(samePixels(before, graded)) << "regraded";
    EXPECT_TRUE(samePixels(before, run.preview)) << "reset";
}

/// Drops `paths` on the window at `at`.
void dropFiles(AppRun& app, WindowId window, Point at, std::vector<std::string> paths) {
    EXPECT_TRUE(app.windows
                    .injectInput(coil::platform::FilesDropped{
                        .window = window, .position = at, .paths = std::move(paths)})
                    .has_value());
}

/// Drops a file on the audio track at wait 2, and four on V2's header (time 0) at wait 3.
void dropPictures(int wait, AppRun& app, WindowId window, const Seen& seen) {
    if (wait == 2) {
        dropFiles(app, window, seen.at("A1"), {"/pics/a.png"});
    } else if (wait == 3) {
        dropFiles(app, window, seen.at("V2"),
                  {"/pics/a.png", "/pics/b.png", "/pics/c.jpg", "/pics/missing.png"});
    }
}

/// What dropPictures' drops should have logged, file by file.
void expectImportsLogged(const AppRun& run) {
    EXPECT_TRUE(run.logged("not imported: drop pictures on a video track")) << run.log.str();
    EXPECT_TRUE(run.logged("imported: a.png at 00:00:00 on V2")) << run.log.str();
    EXPECT_TRUE(run.logged("not imported: no room for b.png at 00:05:00 on V2"))
        << "Neon is at 9 s to 12 s: " << run.log.str();
    EXPECT_TRUE(run.logged("not imported: c.jpg is not a PNG picture")) << run.log.str();
    EXPECT_TRUE(run.log.str().contains("not imported: missing.png: ")) << run.log.str();
}

TEST(VideoEditor, PngsDroppedOnAVideoTrackBecomeStillClipsShownInThePreview) {
    const AppRun run{dropPictures, [](const AppRun& app, const Seen& seen) {
                         return app.logged("not imported: c.jpg is not a PNG picture") &&
                                seen.shows("a.png");
                     }};
    EXPECT_EQ(run.result, 0);
    expectImportsLogged(run);
    // V2 is above V1: the playhead at 0 shows the picture, fitted and ungraded.
    EXPECT_TRUE(samePixels(run.preview,
                           video_editor::fitted(testPicture(), video_editor::kPreviewSize.width,
                                                video_editor::kPreviewSize.height)));
}

TEST(VideoEditor, TheHistogramSwitchesToRgbAndPressingAClipSelectsIt) {
    const AppRun run{
        [](int wait, AppRun& app, WindowId window, const Seen& seen) {
            if (wait == 2) {
                app.click(window, seen.at("RGB"));
            } else if (wait == 3) {
                app.click(window, seen.at("Ocean"));
            }
        },
        [](const AppRun& app, const Seen& /*seen*/) { return app.logged("selected: Ocean"); }};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.logged("histogram: RGB")) << run.log.str();
    EXPECT_TRUE(run.logged("selected: Ocean")) << run.log.str();
}

} // namespace
