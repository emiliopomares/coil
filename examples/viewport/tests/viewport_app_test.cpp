// The viewport demo (ADR-0020 slice 6) on fakes: the viewport's surface follows its size, the scene
// is redrawn when the camera moves or the surface changes, and the panels can be resized.
#include "orbit_camera.hpp"
#include "viewport_app.hpp"

#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/render/text.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::DirectPresentation;
using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::platform::Key;
using coil::platform::KeyPressed;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::PointerMoved;
using coil::platform::PointerPressed;
using coil::platform::PointerReleased;
using coil::platform::PointerScrolled;
using coil::platform::RawInputEvent;
using coil::platform::WindowId;
using coil::platform::WindowSize;
using coil::platform::testing::FakeClock;
using coil::platform::testing::FakeWindowSystem;
using coil::render::DrawCommand;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::DrawSurface;
using coil::render::FontId;
using coil::render::RenderBackend;
using coil::render::RenderTargetId;
using coil::render::SurfaceId;
using coil::render::SurfaceSize;
using coil::render::testing::FakeTextEngine;
using coil::render::testing::RecordingRenderBackend;
using viewport_demo::OrbitCamera;
using viewport_demo::Vec3;

constexpr PointerId kMouse{.value = 1};
/// The app's only render target and surface (the recording backend numbers both from 1).
constexpr RenderTargetId kTarget{.value = 1};
constexpr SurfaceId kSurface{.value = 1};
/// After this many waits the hook closes the window whatever happened, so a broken app still ends.
constexpr int kMaxWaits = 40;

/// One SceneRenderer::draw call.
struct SceneDraw {
    SurfaceId surface;
    float yaw = 0.0F;
    float distance = 0.0F;
    Vec3 target;
    Size view;
};

/// Records what it is asked to draw.
class RecordingScene final : public viewport_demo::SceneRenderer {
public:
    explicit RecordingScene(std::vector<SceneDraw>& draws)
        : m_draws{&draws} {}

    [[nodiscard]] Expected<void> draw(SurfaceId surface, const OrbitCamera& camera,
                                      Size view) override {
        m_draws->push_back(SceneDraw{.surface = surface,
                                     .yaw = camera.yaw(),
                                     .distance = camera.distance(),
                                     .target = camera.target(),
                                     .view = view});
        return {};
    }

private:
    std::vector<SceneDraw>* m_draws;
};

/// The recording backend, showing captures, and the recording scene.
class TestRendering final : public viewport_demo::WindowRendering {
public:
    TestRendering(RecordingRenderBackend& renderer, std::vector<SceneDraw>& draws)
        : m_renderer{&renderer}
        , m_scene{draws} {}

    [[nodiscard]] RenderBackend& renderer() override { return *m_renderer; }

    [[nodiscard]] std::optional<DirectPresentation> presentation() override { return std::nullopt; }

    [[nodiscard]] viewport_demo::SceneRenderer& scene() override { return m_scene; }

private:
    RecordingRenderBackend* m_renderer;
    RecordingScene m_scene;
};

/// What the app had shown and drawn by a wait.
struct Seen {
    int frames = 0;
    /// The newest frame's DrawSurface, and the texts of its glyph runs (the fake engine's glyph ids
    /// are code points).
    std::optional<DrawSurface> surface;
    std::vector<std::string> texts;
    std::optional<SurfaceSize> surfaceSize;
    std::vector<SceneDraw> draws;

    /// The centre of the viewport, in window DIPs.
    [[nodiscard]] Point viewCentre() const {
        const Rect rect = surface.value_or(DrawSurface{}).rect;
        return {.x = rect.left() + (rect.size.width / 2.0F),
                .y = rect.top() + (rect.size.height / 2.0F)};
    }

    [[nodiscard]] bool shows(const std::string& text) const {
        return std::ranges::find(texts, text) != texts.end();
    }
};

void record(const DrawList& frame, Seen& seen) {
    seen.surface.reset();
    seen.texts.clear();
    for (const DrawCommand& command : frame.commands()) {
        if (const auto* shown = std::get_if<DrawSurface>(&command)) {
            seen.surface = *shown;
        } else if (const auto* run = std::get_if<DrawGlyphRun>(&command)) {
            std::string text;
            for (const auto& glyph : run->run.glyphs) {
                text.push_back(static_cast<char>(glyph.glyph.value));
            }
            seen.texts.push_back(std::move(text));
        }
    }
}

/// Runs the app on fakes. Before each wait, `script` gets the wait's number (from 1), the window
/// and what was seen so far, and may inject input; the window is closed once `done` holds (or
/// after kMaxWaits waits).
struct AppRun {
    using Script = std::function<void(int wait, FakeWindowSystem&, WindowId, const Seen&)>;
    using Done = std::function<bool(const Seen&)>;

    AppRun(const Script& script, const Done& done)
        : result{launch(script, done)} {}

    int launch(const Script& script, const Done& done) {
        windows.setWaitHook([this, script, done] {
            ++waits;
            const std::vector<WindowId> ids = windows.windows();
            if (ids.empty()) {
                return;
            }
            // Frames and surfaces must be read during the run: they go when the app ends.
            const Expected<std::vector<DrawList>> recorded = renderer.frames(kTarget);
            seen.frames = recorded ? static_cast<int>(recorded->size()) : 0;
            if (recorded && !recorded->empty()) {
                record(recorded->back(), seen);
            }
            const Expected<SurfaceSize> size = renderer.surfaceSize(kSurface);
            seen.surfaceSize = size ? std::optional{*size} : std::nullopt;
            if (done(seen) || waits >= kMaxWaits) {
                EXPECT_TRUE(windows.requestClose(ids.front()).has_value());
                return;
            }
            script(waits, windows, ids.front(), seen);
        });
        const viewport_demo::RenderingFactory factory =
            [this](
                WindowId /*window*/) -> Expected<std::unique_ptr<viewport_demo::WindowRendering>> {
            return std::make_unique<TestRendering>(renderer, seen.draws);
        };
        return viewport_demo::runViewportDemo(windows, windows, factory, engine, font, clock);
    }

    FakeClock clock;
    FakeWindowSystem windows{clock};
    RecordingRenderBackend renderer;
    FakeTextEngine engine;
    FontId font = engine.addFont({});
    int waits = 0;
    Seen seen;
    int result;
};

void inject(FakeWindowSystem& windows, const RawInputEvent& event) {
    EXPECT_TRUE(windows.injectInput(event).has_value()) << "injectInput failed";
}

/// A press of `button` at `from`, a move to `to` and the release there.
void drag(FakeWindowSystem& windows, WindowId window, PointerButton button, Point from, Point to) {
    inject(windows,
           PointerPressed{.window = window, .pointer = kMouse, .button = button, .position = from});
    inject(windows, PointerMoved{.window = window, .pointer = kMouse, .position = to});
    inject(windows,
           PointerReleased{.window = window, .pointer = kMouse, .button = button, .position = to});
}

/// The surface size covering `rect` at `scale`.
SurfaceSize coveringSize(Rect rect, float scale) {
    return {.width = static_cast<std::uint32_t>(std::ceil(rect.size.width * scale)),
            .height = static_cast<std::uint32_t>(std::ceil(rect.size.height * scale))};
}

/// A run closed as soon as the first frame is drawn.
std::unique_ptr<AppRun> runToFirstFrame() {
    return std::make_unique<AppRun>(
        [](int /*wait*/, FakeWindowSystem& /*w*/, WindowId /*id*/, const Seen& /*seen*/) {},
        [](const Seen& seen) { return seen.frames > 0; });
}

TEST(ViewportDemo, FirstFrameShowsTheSceneInASurfaceTheViewportsSize) {
    const std::unique_ptr<AppRun> run = runToFirstFrame();
    EXPECT_EQ(run->result, 0);
    ASSERT_TRUE(run->seen.surface.has_value());
    const DrawSurface shown = run->seen.surface.value_or(DrawSurface{});
    EXPECT_EQ(shown.surface, kSurface);
    EXPECT_EQ(run->seen.surfaceSize, std::optional{coveringSize(shown.rect, 1.0F)});
    ASSERT_EQ(run->seen.draws.size(), 1U);
    EXPECT_EQ(run->seen.draws.front().surface, kSurface);
    EXPECT_EQ(run->seen.draws.front().view, shown.rect.size);
    EXPECT_FLOAT_EQ(run->seen.draws.front().yaw, viewport_demo::homeCamera().yaw());
}

TEST(ViewportDemo, FirstFrameShowsTheOutlinerAndTheCameraStatus) {
    const std::unique_ptr<AppRun> run = runToFirstFrame();
    EXPECT_TRUE(run->seen.shows("Scene"));
    EXPECT_TRUE(run->seen.shows("Reset view"));
    EXPECT_TRUE(run->seen.shows(viewport_demo::cameraText(viewport_demo::homeCamera())));
}

TEST(ViewportDemo, DraggingInTheViewOrbitsRedrawsAndUpdatesTheStatusBar) {
    OrbitCamera expected = viewport_demo::homeCamera();
    expected.orbit(40.0F, 0.0F);
    const std::string status = viewport_demo::cameraText(expected);
    const AppRun run{[](int wait, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
                         if (wait == 1) {
                             const Point from = seen.viewCentre();
                             drag(windows, window, PointerButton::Primary, from,
                                  Point{.x = from.x + 40.0F, .y = from.y});
                         }
                     },
                     [&status](const Seen& seen) { return seen.shows(status); }};
    EXPECT_EQ(run.result, 0);
    ASSERT_EQ(run.seen.draws.size(), 2U);
    EXPECT_FLOAT_EQ(run.seen.draws.back().yaw, expected.yaw());
    EXPECT_TRUE(run.seen.shows(status));
}

TEST(ViewportDemo, ScrollingZoomsTheScene) {
    const AppRun run{[](int wait, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
                         if (wait == 1) {
                             inject(windows, PointerScrolled{.window = window,
                                                             .pointer = kMouse,
                                                             .position = seen.viewCentre(),
                                                             .deltaY = 1.0F});
                         }
                     },
                     [](const Seen& seen) { return seen.draws.size() >= 2; }};
    EXPECT_EQ(run.result, 0);
    ASSERT_EQ(run.seen.draws.size(), 2U);
    EXPECT_NEAR(run.seen.draws.back().distance,
                viewport_demo::homeCamera().distance() * viewport_demo::kZoomPerStep, 1e-4F);
}

/// Resizes the window to 900 x 600 on the first wait.
void resizeAtFirstWait(int wait, FakeWindowSystem& windows, WindowId window, const Seen& /*s*/) {
    if (wait == 1) {
        EXPECT_TRUE(
            windows.userResize(window, WindowSize{.width = 900, .height = 600}).has_value());
    }
}

TEST(ViewportDemo, ResizingTheWindowResizesTheSurfaceAndRedraws) {
    const AppRun run{resizeAtFirstWait, [](const Seen& seen) { return seen.draws.size() >= 2; }};
    EXPECT_EQ(run.result, 0);
    const Rect rect = run.seen.surface.value_or(DrawSurface{}).rect;
    EXPECT_LT(rect.size.width, 900.0F);
    EXPECT_EQ(run.seen.surfaceSize, std::optional{coveringSize(rect, 1.0F)});
    ASSERT_EQ(run.seen.draws.size(), 2U);
    EXPECT_EQ(run.seen.draws.back().view, rect.size);
}

TEST(ViewportDemo, DraggingTheOutlinerDividerNarrowsTheView) {
    float widthBefore = 0.0F;
    const AppRun run{
        [&widthBefore](int wait, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            if (wait == 1) {
                const Rect rect = seen.surface.value_or(DrawSurface{}).rect;
                widthBefore = rect.size.width;
                // The divider is the 6 DIPs just left of the view.
                const Point from{.x = rect.left() - 3.0F, .y = seen.viewCentre().y};
                drag(windows, window, PointerButton::Primary, from,
                     Point{.x = from.x + 100.0F, .y = from.y});
            }
        },
        [](const Seen& seen) { return seen.draws.size() >= 2; }};
    EXPECT_EQ(run.result, 0);
    const Rect rect = run.seen.surface.value_or(DrawSurface{}).rect;
    EXPECT_NEAR(rect.size.width, widthBefore - 100.0F, 1.0F);
    EXPECT_EQ(run.seen.surfaceSize, std::optional{coveringSize(rect, 1.0F)});
    // Moving the divider only resized the view; the camera is where it was.
    EXPECT_FLOAT_EQ(run.seen.draws.back().yaw, viewport_demo::homeCamera().yaw());
}

TEST(ViewportDemo, AHigherDisplayScaleGivesASurfaceWithMorePixels) {
    const AppRun run{[](int wait, FakeWindowSystem& windows, WindowId window, const Seen& /*s*/) {
                         if (wait == 1) {
                             EXPECT_TRUE(windows.changeDisplayScale(window, 2.0F).has_value());
                         }
                     },
                     [](const Seen& seen) { return seen.draws.size() >= 2; }};
    EXPECT_EQ(run.result, 0);
    const Rect rect = run.seen.surface.value_or(DrawSurface{}).rect;
    EXPECT_EQ(run.seen.surfaceSize, std::optional{coveringSize(rect, 2.0F)});
    EXPECT_EQ(run.seen.draws.back().view, rect.size);
}

TEST(ViewportDemo, ResetViewRestoresTheHomeCamera) {
    const std::string home = viewport_demo::cameraText(viewport_demo::homeCamera());
    const AppRun run{
        [](int wait, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            if (wait == 1) {
                const Point from = seen.viewCentre();
                drag(windows, window, PointerButton::Secondary, from,
                     Point{.x = from.x + 70.0F, .y = from.y - 30.0F});
            } else if (wait == 3) {
                // "Reset view" is the only focusable widget.
                inject(windows, KeyPressed{.window = window, .key = Key::Tab});
                inject(windows, KeyPressed{.window = window, .key = Key::Enter});
            }
        },
        [&home](const Seen& seen) { return seen.draws.size() >= 3 && seen.shows(home); }};
    EXPECT_EQ(run.result, 0);
    ASSERT_EQ(run.seen.draws.size(), 3U);
    EXPECT_NE(run.seen.draws.at(1).target, Vec3{});  // The pan moved the target...
    EXPECT_EQ(run.seen.draws.back().target, Vec3{}); // ...and the reset brought it back.
    EXPECT_TRUE(run.seen.shows(home));
}

TEST(ViewportDemo, IdleDrawsTheSceneOnce) {
    const AppRun run{[](int /*wait*/, FakeWindowSystem& /*w*/, WindowId /*id*/, const Seen&) {},
                     [](const Seen& /*seen*/) { return false; }};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.waits, kMaxWaits);
    EXPECT_EQ(run.seen.frames, 1);
    EXPECT_EQ(run.seen.draws.size(), 1U);
}

TEST(ViewportDemo, TheSurfaceIsDestroyedWhenTheAppEnds) {
    const std::unique_ptr<AppRun> run = runToFirstFrame();
    EXPECT_TRUE(run->seen.surfaceSize.has_value()); // It existed while the app ran...
    const Expected<SurfaceSize> after = run->renderer.surfaceSize(kSurface);
    ASSERT_FALSE(after.has_value()); // ...and is gone now.
    EXPECT_EQ(after.error().code(), ErrorCode::NotFound);
}

TEST(ViewportDemo, ARenderingThatCannotBeMadeEndsTheAppAndClosesTheWindow) {
    FakeClock clock;
    FakeWindowSystem windows{clock};
    FakeTextEngine engine;
    const FontId font = engine.addFont({});
    const viewport_demo::RenderingFactory factory =
        [](WindowId /*window*/) -> Expected<std::unique_ptr<viewport_demo::WindowRendering>> {
        return std::unexpected{coil::Error{ErrorCode::Unavailable, "no GL"}};
    };
    EXPECT_EQ(viewport_demo::runViewportDemo(windows, windows, factory, engine, font, clock), 1);
    EXPECT_TRUE(windows.windows().empty());
}

} // namespace
