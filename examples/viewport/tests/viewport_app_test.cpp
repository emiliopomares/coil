// The viewport demo (ADR-0020 slice 6) on fakes: the viewport's surface follows its size, the scene
// is redrawn when the camera moves or the surface changes, and the panels can be resized.
#include "content_browser.hpp"
#include "node_graph.hpp"
#include "orbit_camera.hpp"
#include "scene_outline.hpp"
#include "viewport_app.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/automation.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/render/text.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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
using coil::render::Color;
using coil::render::DrawCommand;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::DrawSurface;
using coil::render::FillRoundedRect;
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
/// The app's only render target, and its scene surface: the recording backend numbers both from 1,
/// and the scene's surface is made before the card icons'.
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
    /// Where each of those texts starts (baseline origin), in the same order.
    std::vector<Point> origins;
    /// The colours of the newest frame's rounded rectangles (card bodies and headers, buttons).
    std::vector<Color> roundedFills;
    /// The solid colours of the newest frame's meshes (paths: wires, scene icons, arrows).
    std::vector<Color> meshColors;
    std::optional<SurfaceSize> surfaceSize;
    std::vector<SceneDraw> draws;

    /// The newest torn-off window, drawn by a renderer of its own, if one was opened.
    struct Torn {
        WindowId window;
        int frames = 0;
        std::vector<std::string> texts;
        std::vector<Point> origins;
        bool showsScene = false;    ///< Its newest frame shows the viewport's surface.
        bool surfaceAlive = false;  ///< Its renderer still has surface 1.
        std::size_t sceneDraws = 0; ///< Scene draws into its renderer's surfaces.
        /// The surfaces its newest frame draws (icons, the viewport).
        std::vector<SurfaceId> surfacesDrawn;
        /// Every one of them is a surface of its own renderer.
        bool drawsOwnSurfaces = true;

        /// A point just inside the start of `text`, or far outside the window.
        [[nodiscard]] Point at(const std::string& text) const {
            const auto found = std::ranges::find(texts, text);
            if (found == texts.end()) {
                return {.x = -100.0F, .y = -100.0F};
            }
            const Point origin = origins.at(static_cast<std::size_t>(found - texts.begin()));
            return {.x = origin.x + 2.0F, .y = origin.y - 3.0F};
        }
    };

    std::optional<Torn> torn;
    std::size_t windowCount = 0;

    /// The centre of the viewport, in window DIPs.
    [[nodiscard]] Point viewCentre() const {
        const Rect rect = surface.value_or(DrawSurface{}).rect;
        return {.x = rect.left() + (rect.size.width / 2.0F),
                .y = rect.top() + (rect.size.height / 2.0F)};
    }

    [[nodiscard]] bool shows(const std::string& text) const {
        return std::ranges::find(texts, text) != texts.end();
    }

    /// A point just inside the start of `text` (first match), or far outside the window.
    [[nodiscard]] Point at(const std::string& text) const {
        const auto found = std::ranges::find(texts, text);
        if (found == texts.end()) {
            return {.x = -100.0F, .y = -100.0F};
        }
        const Point origin = origins.at(static_cast<std::size_t>(found - texts.begin()));
        return {.x = origin.x + 2.0F, .y = origin.y - 3.0F};
    }

    [[nodiscard]] bool fills(Color color) const {
        return std::ranges::find(roundedFills, color) != roundedFills.end();
    }
};

void record(const DrawList& frame, Seen& seen) {
    seen.surface.reset();
    seen.texts.clear();
    seen.origins.clear();
    seen.roundedFills.clear();
    seen.meshColors.clear();
    for (const DrawCommand& command : frame.commands()) {
        if (const auto* shown = std::get_if<DrawSurface>(&command);
            shown != nullptr && shown->surface == kSurface) {
            seen.surface = *shown;
        } else if (const auto* run = std::get_if<DrawGlyphRun>(&command)) {
            std::string text;
            for (const auto& glyph : run->run.glyphs) {
                text.push_back(static_cast<char>(glyph.glyph.value));
            }
            seen.texts.push_back(std::move(text));
            seen.origins.push_back(run->origin);
        } else if (const auto* fill = std::get_if<FillRoundedRect>(&command)) {
            if (const auto* color = std::get_if<Color>(&fill->paint)) {
                seen.roundedFills.push_back(*color);
            }
        } else if (const auto* mesh = std::get_if<coil::render::FillMesh>(&command)) {
            if (const auto* color = std::get_if<Color>(&mesh->paint)) {
                seen.meshColors.push_back(*color);
            }
        }
    }
}

/// What a torn-off window's renderer drew: the texts and the viewport surface of its newest frame.
void recordTorn(const DrawList& frame, Seen::Torn& torn) {
    torn.texts.clear();
    torn.origins.clear();
    torn.showsScene = false;
    torn.surfacesDrawn.clear();
    for (const DrawCommand& command : frame.commands()) {
        if (const auto* shown = std::get_if<DrawSurface>(&command)) {
            torn.surfacesDrawn.push_back(shown->surface);
            torn.showsScene = torn.showsScene || shown->surface == kSurface;
        } else if (const auto* run = std::get_if<DrawGlyphRun>(&command)) {
            std::string text;
            for (const auto& glyph : run->run.glyphs) {
                text.push_back(static_cast<char>(glyph.glyph.value));
            }
            torn.texts.push_back(std::move(text));
            torn.origins.push_back(run->origin);
        }
    }
}

/// The sample content shipped with the example, with 2 x 2 icons (red for textures, blue for FBX).
viewport_demo::ContentSetup sampleContent() {
    coil::Image texture(2, 2);
    coil::Image fbx(2, 2);
    for (coil::Pixel& pixel : texture.pixels()) {
        pixel = coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 255};
    }
    for (coil::Pixel& pixel : fbx.pixels()) {
        pixel = coil::Pixel{.r = 0, .g = 0, .b = 255, .a = 255};
    }
    return {.root = COIL_VIEWPORT_CONTENT_DIR, .textureIcon = texture, .fbxIcon = fbx};
}

/// Runs the app on fakes. Before each wait, `script` gets the wait's number (from 1), the window
/// and what was seen so far, and may inject input; the window is closed once `done` holds (or
/// after kMaxWaits waits).
struct AppRun {
    using Script = std::function<void(int wait, FakeWindowSystem&, WindowId, const Seen&)>;
    using Done = std::function<bool(const Seen&)>;

    /// How often the script runs. OncePerFrame: only when a new frame was drawn since its last run,
    /// for scripts reacting to what is shown (input injected while the frame it reacted to is still
    /// the newest would keep waking the loop before the next frame is due).
    enum class Pace : std::uint8_t { EveryWait, OncePerFrame };

    /// With `automation`, the app shows its main window to it.
    AppRun(const Script& script, const Done& done, Pace pace = Pace::EveryWait,
           coil::automation::AutomationService* automation = nullptr)
        : result{launch(script, done, pace, automation)} {}

    /// Records what the newest torn-off window's renderer has, if one was opened.
    void seeTornWindow() {
        if (tornRenderings.empty()) {
            return;
        }
        const TornRendering& last = *tornRenderings.back();
        Seen::Torn torn{.window = last.window};
        const Expected<std::vector<DrawList>> tornFrames = last.renderer.frames(kTarget);
        torn.frames = tornFrames ? static_cast<int>(tornFrames->size()) : 0;
        if (tornFrames && !tornFrames->empty()) {
            recordTorn(tornFrames->back(), torn);
        }
        torn.surfaceAlive = last.renderer.surfaceSize(kSurface).has_value();
        torn.drawsOwnSurfaces = std::ranges::all_of(torn.surfacesDrawn, [&last](SurfaceId id) {
            return last.renderer.surfaceSize(id).has_value();
        });
        torn.sceneDraws = last.draws.size();
        seen.torn = std::move(torn);
    }

    int launch(const Script& script, const Done& done, Pace pace,
               coil::automation::AutomationService* automation) {
        // The hook runs only while the app runs, inside this call, so the script can be borrowed.
        windows.setWaitHook([this, &script, &done, pace] {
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
            seen.windowCount = ids.size();
            seeTornWindow();
            if (done(seen) || waits >= kMaxWaits) {
                EXPECT_TRUE(windows.requestClose(ids.front()).has_value());
                return;
            }
            if (pace == Pace::EveryWait || seen.frames > scriptedFrame) {
                scriptedFrame = seen.frames;
                script(waits, windows, ids.front(), seen);
            }
        });
        // The main window draws with `renderer`; each torn-off window with a renderer of its own,
        // so a surface used in the wrong window fails to draw.
        const viewport_demo::RenderingFactory factory =
            [this](WindowId window) -> Expected<std::unique_ptr<viewport_demo::WindowRendering>> {
            if (!mainRendered) {
                mainRendered = true;
                return std::make_unique<TestRendering>(renderer, seen.draws);
            }
            tornRenderings.push_back(std::make_unique<TornRendering>());
            tornRenderings.back()->window = window;
            return std::make_unique<TestRendering>(tornRenderings.back()->renderer,
                                                   tornRenderings.back()->draws);
        };
        return viewport_demo::runViewportDemo(
            windows, windows, factory, engine, font, clock, content,
            [this](std::string_view line) { echoed.emplace_back(line); }, automation);
    }

    /// A torn-off window's renderer and the scene draws into it.
    struct TornRendering {
        WindowId window;
        RecordingRenderBackend renderer;
        std::vector<SceneDraw> draws;
    };

    FakeClock clock;
    FakeWindowSystem windows{clock};
    RecordingRenderBackend renderer;
    bool mainRendered = false;
    std::vector<std::unique_ptr<TornRendering>> tornRenderings;
    FakeTextEngine engine;
    FontId font = engine.addFont({});
    viewport_demo::ContentSetup content = sampleContent();
    int waits = 0;
    int scriptedFrame = 0;
    Seen seen;
    /// Every line the app's event log echoed.
    std::vector<std::string> echoed;
    int result;
};

/// Whether any of `texts` contains `fragment`.
bool anyContains(const std::vector<std::string>& texts, std::string_view fragment) {
    return std::ranges::any_of(
        texts, [fragment](const std::string& text) { return text.contains(fragment); });
}

/// The `fragments` that none of `texts` contains.
std::vector<std::string> missing(const std::vector<std::string>& texts,
                                 const std::vector<std::string>& fragments) {
    std::vector<std::string> absent;
    std::ranges::copy_if(
        fragments, std::back_inserter(absent),
        [&texts](const std::string& fragment) { return !anyContains(texts, fragment); });
    return absent;
}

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
    EXPECT_TRUE(run->seen.shows("Outliner"));
    EXPECT_TRUE(run->seen.shows("Scene"));
    EXPECT_TRUE(run->seen.shows("Lights")) << "the scene starts unfolded";
    EXPECT_FALSE(run->seen.shows("Sun")) << "its groups start folded";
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

/// A primary click at `at`.
void click(FakeWindowSystem& windows, WindowId window, Point at) {
    drag(windows, window, PointerButton::Primary, at, at);
}

/// Where the outliner's fold arrow for a row is: half an indent left of where the label starts.
Point arrowOf(const Seen& seen, const std::string& label) {
    const Point text = seen.at(label);
    return {.x = text.x - 2.0F - 8.0F, .y = text.y};
}

/// In the outliner, one step per frame: unfolds Lights, selects Sun, activates it with Enter, then
/// waits a frame.
void unfoldSelectAndActivate(int& step, FakeWindowSystem& windows, WindowId window,
                             const Seen& seen) {
    if (step == 0 && seen.shows("Lights")) {
        click(windows, window, arrowOf(seen, "Lights"));
        step = 1;
    } else if (step == 1 && seen.shows("Sun")) {
        click(windows, window, seen.at("Sun"));
        step = 2;
    } else if (step == 2) {
        inject(windows, KeyPressed{.window = window, .key = Key::Enter});
        step = 3;
    } else if (step == 3) {
        step = 4; // A frame after Enter.
    }
}

TEST(ViewportDemo, TheOutlinerUnfoldsSelectsAndActivatesSceneObjects) {
    int step = 0;
    const AppRun run{
        [&step](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            unfoldSelectAndActivate(step, windows, window, seen);
        },
        [&step](const Seen& /*seen*/) { return step == 4; }, AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.seen.shows("Fill light")) << "Lights stays unfolded";
    EXPECT_EQ(missing(run.echoed, {"outliner: unfolded Lights", "outliner: selected Sun (light)",
                                   "outliner: activated Sun (light)"}),
              std::vector<std::string>{});
}

/// In the outliner, one step per frame: double clicks on Lights, types "Lamps" over it and presses
/// Enter, then waits a frame.
void renameLights(int& step, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
    if (step == 0 && seen.shows("Lights")) {
        inject(windows, PointerPressed{.window = window,
                                       .pointer = kMouse,
                                       .button = PointerButton::Primary,
                                       .position = seen.at("Lights"),
                                       .clicks = 2});
        step = 1;
    } else if (step == 1) {
        inject(windows, coil::platform::TextEntered{.window = window, .text = "Lamps"});
        inject(windows, KeyPressed{.window = window, .key = Key::Enter});
        step = 2;
    } else if (step == 2) {
        step = 3; // A frame after Enter.
    }
}

TEST(ViewportDemo, ADoubleClickInTheOutlinerRenamesAnObject) {
    int step = 0;
    const AppRun run{[&step](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                             const Seen& seen) { renameLights(step, windows, window, seen); },
                     [&step](const Seen& /*seen*/) { return step == 3; },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.seen.shows("Lamps"));
    EXPECT_FALSE(run.seen.shows("Lights"));
    EXPECT_EQ(missing(run.echoed, {"outliner: renamed Lights to Lamps"}),
              std::vector<std::string>{});
}

/// Renames Lights to Lamps (renameLights), then one step per frame: undoes it, noting whether
/// Lights shows again, then redoes it, then waits a frame.
void renameUndoAndRedo(int& step, bool& undone, FakeWindowSystem& windows, WindowId window,
                       const Seen& seen) {
    if (step < 3) {
        renameLights(step, windows, window, seen);
        return;
    }
    coil::platform::KeyModifiers command = coil::platform::commandModifier();
    if (step == 3) {
        inject(windows, KeyPressed{.window = window, .key = Key::Z, .modifiers = command});
        step = 4;
    } else if (step == 4) {
        undone = seen.shows("Lights") && !seen.shows("Lamps");
        command.shift = true;
        inject(windows, KeyPressed{.window = window, .key = Key::Z, .modifiers = command});
        step = 5;
    } else if (step == 5) {
        step = 6; // A frame after the redo.
    }
}

TEST(ViewportDemo, ARenameIsUndoneAndRedone) {
    int step = 0;
    bool undone = false;
    const AppRun run{
        [&](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            renameUndoAndRedo(step, undone, windows, window, seen);
        },
        [&step](const Seen& /*seen*/) { return step == 6; }, AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(undone);
    EXPECT_TRUE(run.seen.shows("Lamps"));
    EXPECT_EQ(
        missing(run.echoed, {"outliner: renamed Lights to Lamps", "undo: Rename", "redo: Rename"}),
        std::vector<std::string>{});
}

/// In the outliner, one step per frame: drags the main camera onto Lights, noting whether its name
/// is shown at the pointer too on the way, beside its row and its details; then waits a frame.
void dragCameraIntoLights(int& step, bool& showedLabel, FakeWindowSystem& windows, WindowId window,
                          const Seen& seen) {
    const std::string camera = "Main camera";
    if (step == 0 && seen.shows("Lights")) {
        const Point from = seen.at(camera);
        inject(windows, PointerPressed{.window = window, .pointer = kMouse, .position = from});
        inject(windows,
               PointerMoved{.window = window, .pointer = kMouse, .position = seen.at("Lights")});
        step = 1;
    } else if (step == 1) {
        showedLabel = std::ranges::count(seen.texts, camera) == 3;
        inject(windows,
               PointerReleased{.window = window, .pointer = kMouse, .position = seen.at("Lights")});
        step = 2;
    } else if (step == 2) {
        step = 3; // A frame after the release.
    }
}

TEST(ViewportDemo, AnObjectIsDraggedIntoAGroupInTheOutliner) {
    int step = 0;
    bool showedLabel = false;
    const AppRun run{
        [&](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            dragCameraIntoLights(step, showedLabel, windows, window, seen);
        },
        [&step](const Seen& /*seen*/) { return step == 3; }, AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(showedLabel);
    EXPECT_TRUE(run.seen.shows("Sun")) << "Lights unfolded to show it";
    EXPECT_EQ(missing(run.echoed, {"outliner: moved Main camera into Lights"}),
              std::vector<std::string>{});
}

/// One step per frame: searches for "light", noting what the outliner shows, then empties the box.
void search(int& step, std::vector<std::string>& found, FakeWindowSystem& windows, WindowId window,
            const Seen& seen) {
    if (step == 0 && seen.shows("Search")) {
        click(windows, window, seen.at("Search"));
        inject(windows, coil::platform::TextEntered{.window = window, .text = "light"});
        step = 1;
    } else if (step == 1) {
        for (const char* const name : {"Scene", "Lights", "Sun", "Rim light", "Props"}) {
            if (seen.shows(name)) {
                found.emplace_back(name);
            }
        }
        inject(windows, KeyPressed{.window = window, .key = Key::Escape});
        step = 2;
    } else if (step == 2) {
        step = 3; // A frame after Escape.
    }
}

TEST(ViewportDemo, TheOutlinerIsSearched) {
    int step = 0;
    std::vector<std::string> found;
    const AppRun run{[&](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                         const Seen& seen) { search(step, found, windows, window, seen); },
                     [&step](const Seen& /*seen*/) { return step == 3; },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(found, (std::vector<std::string>{"Scene", "Lights", "Rim light"}));
    EXPECT_TRUE(run.seen.shows("Props"));
    EXPECT_FALSE(run.seen.shows("Rim light")) << "folded again, as it was";
}

/// One step per frame: selects the main camera in the outliner, drags the X of its position 50 DIPs
/// to the right, types another name over the one in the details, then waits a frame.
void editTheCamera(int& step, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
    if (step == 0 && seen.shows("Main camera")) {
        click(windows, window, seen.at("Main camera"));
        step = 1;
    } else if (step == 1 && seen.shows("-5.00")) {
        const Point x = seen.at("-5.00");
        drag(windows, window, PointerButton::Primary, x, {.x = x.x + 50.0F, .y = x.y});
        step = 2;
    } else if (step == 2) {
        const Point kind = seen.at("camera"); // The name's field is a row above it.
        inject(windows, PointerPressed{.window = window,
                                       .pointer = kMouse,
                                       .button = PointerButton::Primary,
                                       .position = {.x = kind.x + 10.0F, .y = kind.y - 28.0F},
                                       .clicks = 3});
        step = 3;
    } else if (step == 3) {
        inject(windows, coil::platform::TextEntered{.window = window, .text = "Eye"});
        inject(windows, KeyPressed{.window = window, .key = Key::Enter});
        step = 4;
    } else if (step == 4) {
        step = 5; // A frame after Enter.
    }
}

TEST(ViewportDemo, TheDetailsOfTheSelectedObjectAreEdited) {
    int step = 0;
    const AppRun run{[&step](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                             const Seen& seen) { editTheCamera(step, windows, window, seen); },
                     [&step](const Seen& /*seen*/) { return step == 5; },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.seen.shows("Object"));
    EXPECT_TRUE(run.seen.shows("Transform"));
    EXPECT_TRUE(run.seen.shows("-4.00"));
    EXPECT_FALSE(run.seen.shows("Main camera")) << "the outliner shows the new name too";
    EXPECT_EQ(missing(run.echoed, {"details: Main camera is at (-4.00, 2.00, 4.00)",
                                   "details: renamed Main camera to Eye"}),
              std::vector<std::string>{});
}

/// Where the home camera shows the demo scene's object `name` in the viewport (window DIPs).
Point iconOf(const Seen& seen, const std::string& name) {
    const std::vector<viewport_demo::SceneObject> scene = viewport_demo::demoScene();
    for (const viewport_demo::SceneObject* object : viewport_demo::placedObjects(scene)) {
        if (object->name == name) {
            const Rect rect = seen.surface.value_or(DrawSurface{}).rect;
            const Point local =
                viewport_demo::homeCamera()
                    .project(object->position.value_or(viewport_demo::Vec3{}), rect.size)
                    .value_or(Point{.x = -1000.0F, .y = -1000.0F});
            return {.x = rect.left() + local.x, .y = rect.top() + local.y};
        }
    }
    return {.x = -1000.0F, .y = -1000.0F};
}

constexpr Color kIconAccent = Color::fromHex(0x4C9AFFFFU);

/// One step per frame: picks the Sun's icon in the viewport, then the Fill light's row in the
/// outliner, noting whether the frame between showed an accent-ringed icon.
void pickIconThenRow(int& step, bool& accentAfterIcon, FakeWindowSystem& windows, WindowId window,
                     const Seen& seen) {
    if (step == 0 && seen.surface) {
        click(windows, window, iconOf(seen, "Sun"));
        step = 1;
    } else if (step == 1 && seen.shows("Fill light")) {
        accentAfterIcon = std::ranges::contains(seen.meshColors, kIconAccent);
        click(windows, window, seen.at("Fill light"));
        step = 2;
    } else if (step == 2) {
        step = 3;
    }
}

TEST(ViewportDemo, SceneIconsAndTheOutlinerShareOneSelection) {
    int step = 0;
    bool accentAfterIcon = false;
    const AppRun run{[&step, &accentAfterIcon](int /*wait*/, FakeWindowSystem& windows,
                                               WindowId window, const Seen& seen) {
                         pickIconThenRow(step, accentAfterIcon, windows, window, seen);
                     },
                     [&step](const Seen& /*seen*/) { return step == 3; },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(accentAfterIcon) << "the picked icon is ringed";
    EXPECT_EQ(missing(run.echoed,
                      {"viewport: selected Sun (light)", "outliner: selected Fill light (light)"}),
              std::vector<std::string>{});
    EXPECT_FALSE(anyContains(run.echoed, "outliner: selected Sun"))
        << "picking an icon selects its row without echoing it back";
    EXPECT_TRUE(std::ranges::contains(run.seen.meshColors, kIconAccent))
        << "the row's object is now the ringed icon";
}

/// The middle of the view toolbar's button `index` (0: zoom in ... 3: scene icons), from the view's
/// top-right corner: 10 in, 4 of padding, 28-DIP buttons 4 apart.
Point toolbarButton(const Seen& seen, int index) {
    const Rect rect = seen.surface.value_or(DrawSurface{}).rect;
    return {.x = rect.left() + rect.size.width - 10.0F - 4.0F - 14.0F,
            .y = rect.top() + 10.0F + 4.0F + 14.0F + (static_cast<float>(index) * 32.0F)};
}

constexpr Color kLightColour = Color::fromHex(0xF9A825FFU);

/// Clicks the view toolbar, two waits apart: zoom in, zoom out, zoom out, reset, then hides the
/// scene icons. Notes whether the first frame showed light icons and the lit (accent) eye.
struct ToolbarScript {
    bool iconsBefore = false;
    bool accentBefore = false;
    int lastWait = 0;

    void operator()(int wait, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
        lastWait = wait;
        constexpr std::array<int, 5> kButtons{0, 1, 1, 2, 3}; // in, out, out, reset, icons
        if (wait == 1) {
            iconsBefore = std::ranges::contains(seen.meshColors, kLightColour);
            accentBefore = std::ranges::contains(seen.meshColors, kIconAccent);
        }
        if (wait % 2 == 1 && wait / 2 < static_cast<int>(kButtons.size())) {
            click(windows, window,
                  toolbarButton(seen, kButtons.at(static_cast<std::size_t>(wait / 2))));
        }
    }
};

void expectToolbarRun(const AppRun& run, const ToolbarScript& script);
void expectToolbarCamera(const AppRun& run);

TEST(ViewportDemo, TheViewToolbarZoomsResetsAndHidesTheSceneIcons) {
    ToolbarScript script;
    const AppRun run{[&script](int wait, FakeWindowSystem& windows, WindowId window,
                               const Seen& seen) { script(wait, windows, window, seen); },
                     [&script](const Seen& /*seen*/) { return script.lastWait >= 11; }};
    EXPECT_EQ(run.result, 0);
    expectToolbarRun(run, script);
}

/// Zoom in, zoom out, zoom out, reset: one scene draw each after the first.
void expectToolbarCamera(const AppRun& run) {
    ASSERT_EQ(run.seen.draws.size(), 5U) << "hiding the icons does not redraw the scene";
    const float home = viewport_demo::homeCamera().distance();
    const float step = viewport_demo::kZoomPerStep;
    EXPECT_FLOAT_EQ(run.seen.draws.at(1).distance, home * step);
    EXPECT_NEAR(run.seen.draws.at(2).distance, home, 1e-3F);
    EXPECT_NEAR(run.seen.draws.at(3).distance, home / step, 1e-3F);
    EXPECT_FLOAT_EQ(run.seen.draws.at(4).distance, home);
}

/// What ToolbarScript should have done: the four camera changes, then the icons gone.
void expectToolbarRun(const AppRun& run, const ToolbarScript& script) {
    expectToolbarCamera(run);
    EXPECT_TRUE(script.iconsBefore && script.accentBefore) << "icons shown, the eye lit";
    EXPECT_FALSE(std::ranges::contains(run.seen.meshColors, kLightColour)) << "icons hidden";
    EXPECT_FALSE(std::ranges::contains(run.seen.meshColors, kIconAccent)) << "the eye unlit";
    EXPECT_EQ(missing(run.echoed, {"view: zoom in", "view: zoom out", "view: reset",
                                   "view: scene icons hidden"}),
              std::vector<std::string>{});
}

TEST(ViewportDemo, ActivatingTheMainCameraInTheOutlinerResetsTheView) {
    const AppRun run{[](int wait, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
                         if (wait == 1) {
                             const Point from = seen.viewCentre();
                             drag(windows, window, PointerButton::Secondary, from,
                                  Point{.x = from.x + 70.0F, .y = from.y - 30.0F});
                         } else if (wait == 3) {
                             click(windows, window, seen.at("Main camera"));
                             inject(windows, KeyPressed{.window = window, .key = Key::Enter});
                         }
                     },
                     [](const Seen& seen) { return seen.draws.size() >= 3; }};
    EXPECT_EQ(run.result, 0);
    ASSERT_EQ(run.seen.draws.size(), 3U);
    EXPECT_NE(run.seen.draws.at(1).target, Vec3{});  // The pan moved the target...
    EXPECT_EQ(run.seen.draws.back().target, Vec3{}); // ...and the camera brought it back.
}

/// A secondary press and release at `at`: a context-menu request.
void rightClick(FakeWindowSystem& windows, WindowId window, Point at) {
    drag(windows, window, PointerButton::Secondary, at, at);
}

/// The absolute path the app shows for the sample content file `relative`.
std::string samplePath(const std::string& relative) {
    return std::filesystem::canonical(std::filesystem::path{COIL_VIEWPORT_CONTENT_DIR} / relative)
        .string();
}

/// Every node of `node`'s tree, depth first.
void flatten(const coil::core::AutomationNode& node, std::vector<coil::core::AutomationNode>& all) {
    all.push_back(node);
    for (const coil::core::AutomationNode& child : node.children) {
        flatten(child, all);
    }
}

/// Whether `nodes` has one with `role` named `name`.
bool hasNode(const std::vector<coil::core::AutomationNode>& nodes, coil::core::AutomationRole role,
             std::string_view name) {
    return std::ranges::any_of(nodes, [role, name](const coil::core::AutomationNode& node) {
        return node.info.role == role && node.info.name == name;
    });
}

TEST(ViewportDemo, AgentsSeeTabsRowsIconsButtonsAndCards) {
    coil::automation::AutomationService automation;
    std::vector<coil::core::AutomationNode> nodes;
    const AppRun run{[&automation, &nodes](int /*wait*/, FakeWindowSystem& /*windows*/,
                                           WindowId /*window*/, const Seen& seen) {
                         if (nodes.empty() && seen.shows("Main camera")) {
                             const Expected<coil::core::AutomationNode> tree =
                                 automation.snapshot();
                             ASSERT_TRUE(tree.has_value());
                             flatten(*tree, nodes);
                         }
                     },
                     [&nodes](const Seen& /*seen*/) { return !nodes.empty(); },
                     AppRun::Pace::OncePerFrame, &automation};
    using coil::core::AutomationRole;
    const std::vector<std::pair<AutomationRole, std::string_view>> wanted{
        {AutomationRole::Tab, "Node editor"},    // A tab in the background.
        {AutomationRole::Tab, "Console log"},    //
        {AutomationRole::TreeItem, "Scene"},     // An outliner row.
        {AutomationRole::Button, "Main camera"}, // Its scene icon.
        {AutomationRole::Button, "Zoom in"},     // A view button.
        {AutomationRole::TextField, "Search"},   // The outliner's search field.
        {AutomationRole::ListItem, "logo.png"}}; // A content card.
    std::vector<std::string_view> unseen;
    for (const auto& [role, name] : wanted) {
        if (!hasNode(nodes, role, name)) {
            unseen.push_back(name);
        }
    }
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(unseen, std::vector<std::string_view>{});
}

/// The bounds of the node named `name` in `automation`'s main window, if there is one.
std::optional<Rect> boundsOfNode(const coil::automation::AutomationService& automation,
                                 std::string_view name) {
    const Expected<coil::core::AutomationNode> tree = automation.snapshot();
    std::vector<coil::core::AutomationNode> nodes;
    if (tree) {
        flatten(*tree, nodes);
    }
    const auto found = std::ranges::find_if(
        nodes, [name](const coil::core::AutomationNode& node) { return node.info.name == name; });
    if (found == nodes.end()) {
        return std::nullopt;
    }
    return found->bounds;
}

/// The middle of the node named `name` in `automation`'s main window, if there is one.
std::optional<Point> middleOfNode(const coil::automation::AutomationService& automation,
                                  std::string_view name) {
    return boundsOfNode(automation, name).transform([](Rect at) {
        return Point{.x = at.left() + (at.size.width / 2.0F),
                     .y = at.top() + (at.size.height / 2.0F)};
    });
}

/// One step per frame: selects the main camera, drags the handle that moves it along X 40 DIPs
/// right, notes whether its old X (-5.00) is gone from the details, then undoes the move.
void moveTheCameraAndUndo(int& step, bool& moved,
                          const coil::automation::AutomationService& automation,
                          FakeWindowSystem& windows, WindowId window, const Seen& seen) {
    if (step == 0 && seen.shows("Main camera")) {
        click(windows, window, seen.at("Main camera"));
        step = 1;
    } else if (step == 1 && seen.shows("-5.00")) {
        const std::optional<Point> handle = middleOfNode(automation, "Move X");
        if (handle) {
            drag(windows, window, PointerButton::Primary, *handle,
                 {.x = handle->x + 40.0F, .y = handle->y});
            step = 2;
        }
    } else if (step == 2) {
        moved = !seen.shows("-5.00");
        inject(windows, KeyPressed{.window = window,
                                   .key = Key::Z,
                                   .modifiers = coil::platform::commandModifier()});
        step = 3;
    } else if (step == 3) {
        step = 4; // A frame after the undo.
    }
}

TEST(ViewportDemo, TheSelectedObjectsHandlesMoveItAndUndoPutsItBack) {
    coil::automation::AutomationService automation;
    int step = 0;
    bool moved = false;
    const AppRun run{
        [&](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            moveTheCameraAndUndo(step, moved, automation, windows, window, seen);
        },
        [&step](const Seen& /*seen*/) { return step == 4; }, AppRun::Pace::OncePerFrame,
        &automation};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(moved);
    EXPECT_TRUE(run.seen.shows("-5.00")) << "back where it was";
    EXPECT_EQ(missing(run.echoed, {"viewport: moved Main camera", "undo: Move"}),
              std::vector<std::string>{});
}

/// The part of a line of `lines` that starts with `start` and ends the line with `end` (after the
/// time each line begins with), or an empty one.
std::string lineLike(const std::vector<std::string>& lines, std::string_view start,
                     std::string_view end) {
    for (const std::string& line : lines) {
        const std::size_t at = line.find(start);
        if (at != std::string::npos && line.ends_with(end)) {
            return line.substr(at);
        }
    }
    return {};
}

/// The smallest rectangle holding every scene icon in view, `margin` DIPs larger on each side, if
/// there are icons.
std::optional<Rect> aroundTheIcons(const coil::automation::AutomationService& automation,
                                   float margin) {
    const Expected<coil::core::AutomationNode> tree = automation.snapshot();
    std::vector<coil::core::AutomationNode> nodes;
    if (tree) {
        flatten(*tree, nodes);
    }
    std::optional<Rect> around;
    for (const coil::core::AutomationNode& node : nodes) {
        if (!node.id.value().contains("/icon#")) {
            continue;
        }
        const Rect at = node.bounds;
        const float left = std::min(at.left(), around ? around->left() : at.left());
        const float top = std::min(at.top(), around ? around->top() : at.top());
        const float right = std::max(at.right(), around ? around->right() : at.right());
        const float bottom = std::max(at.bottom(), around ? around->bottom() : at.bottom());
        around = Rect{.origin = {.x = left, .y = top},
                      .size = {.width = right - left, .height = bottom - top}};
    }
    return around.transform([margin](Rect at) {
        return Rect{.origin = {.x = at.left() - margin, .y = at.top() - margin},
                    .size = {.width = at.size.width + (2.0F * margin),
                             .height = at.size.height + (2.0F * margin)}};
    });
}

/// One step per frame: draws a rectangle around every scene icon with the command modifier held,
/// from its bottom-right corner up, then drags the handle that moves the selection along X.
void selectAllInARectangleAndMove(int& step, const coil::automation::AutomationService& automation,
                                  FakeWindowSystem& windows, WindowId window) {
    if (step == 0) {
        if (const std::optional<Rect> icons = aroundTheIcons(automation, 4.0F)) {
            const Point from{.x = icons->right(), .y = icons->bottom()};
            const Point to{.x = icons->left(), .y = icons->top()};
            const coil::platform::KeyModifiers command = coil::platform::commandModifier();
            inject(windows, PointerPressed{.window = window,
                                           .pointer = kMouse,
                                           .button = PointerButton::Primary,
                                           .position = from,
                                           .modifiers = command});
            inject(windows, PointerMoved{.window = window, .pointer = kMouse, .position = to});
            inject(windows, PointerReleased{.window = window,
                                            .pointer = kMouse,
                                            .button = PointerButton::Primary,
                                            .position = to});
            step = 1;
        }
    } else if (step == 1) {
        if (const std::optional<Point> handle = middleOfNode(automation, "Move X")) {
            drag(windows, window, PointerButton::Primary, *handle,
                 {.x = handle->x + 40.0F, .y = handle->y});
            step = 2;
        }
    } else if (step == 2) {
        step = 3; // A frame after the move.
    }
}

TEST(ViewportDemo, ARectangleSelectsWhatItCoversAndTheHandlesMoveItAll) {
    coil::automation::AutomationService automation;
    int step = 0;
    const AppRun run{
        [&](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& /*seen*/) {
            selectAllInARectangleAndMove(step, automation, windows, window);
        },
        [&step](const Seen& /*seen*/) { return step == 3; }, AppRun::Pace::OncePerFrame,
        &automation};
    EXPECT_EQ(run.result, 0);
    const std::string selected =
        lineLike(run.echoed, "viewport: selected ", " objects in a rectangle");
    std::string logged;
    for (const std::string& line : run.echoed) {
        logged += line + "\n";
    }
    ASSERT_FALSE(selected.empty()) << logged;
    // "viewport: selected <n> objects in a rectangle": the handles then move those n objects.
    const std::string count =
        selected.substr(std::string_view{"viewport: selected "}.size(),
                        selected.find(" objects") - std::string_view{"viewport: selected "}.size());
    EXPECT_GT(std::stoi(count), 1);
    EXPECT_EQ(missing(run.echoed, {std::format("viewport: moved {} objects", count)}),
              std::vector<std::string>{});
}

/// `lines`, one per line.
std::string logged(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) {
        text += line + "\n";
    }
    return text;
}

/// The middle of the `index`th node of `automation`'s main window whose id contains `segment` and
/// whose description or name is `text`, if there is one.
std::optional<Point> middleOfPart(const coil::automation::AutomationService& automation,
                                  std::string_view segment, std::string_view text,
                                  std::size_t index = 0) {
    const Expected<coil::core::AutomationNode> tree = automation.snapshot();
    std::vector<coil::core::AutomationNode> nodes;
    if (tree) {
        flatten(*tree, nodes);
    }
    std::size_t seen = 0;
    for (const coil::core::AutomationNode& node : nodes) {
        if (node.id.value().contains(segment) &&
            (node.info.name == text || node.info.description == text) && seen++ == index) {
            const Rect at = node.bounds;
            return Point{.x = at.left() + (at.size.width / 2.0F),
                         .y = at.top() + (at.size.height / 2.0F)};
        }
    }
    return std::nullopt;
}

/// One step per frame: picks the Water mesh by its icon, scrolls the details until its Texture
/// field (the second asset field) shows above the File explorer, drags the logo.png card onto it,
/// then undoes that.
void giveTheWaterATexture(int& step, const coil::automation::AutomationService& automation,
                          FakeWindowSystem& windows, WindowId window, const Seen& seen) {
    if (step == 0) {
        if (const std::optional<Point> icon = middleOfPart(automation, "/icon#", "Water")) {
            click(windows, window, *icon);
            step = 1;
        }
    } else if (step == 1 && seen.shows("logo.png")) {
        const std::optional<Point> field = middleOfPart(automation, "", "asset field", 1);
        const std::optional<Rect> explorer = boundsOfNode(automation, "File explorer");
        if (!field || !explorer) {
            return;
        }
        if (field->y + 12.0F < explorer->top()) {
            drag(windows, window, PointerButton::Primary, seen.at("logo.png"), *field);
            step = 2;
        } else {
            // The details go on under the File explorer: scroll them up, as a user would.
            inject(windows,
                   PointerScrolled{.window = window,
                                   .pointer = kMouse,
                                   .position = {.x = field->x, .y = explorer->top() - 40.0F},
                                   .deltaY = -1.0F});
        }
    } else if (step == 2) {
        inject(windows, KeyPressed{.window = window,
                                   .key = Key::Z,
                                   .modifiers = coil::platform::commandModifier()});
        step = 3;
    } else if (step == 3) {
        step = 4; // A frame after the undo.
    }
}

TEST(ViewportDemo, ATextureCardDroppedOnAMeshsFieldIsItsTextureUntilUndone) {
    coil::automation::AutomationService automation;
    int step = 0;
    const AppRun run{
        [&](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            giveTheWaterATexture(step, automation, windows, window, seen);
        },
        [&step](const Seen& /*seen*/) { return step == 4; }, AppRun::Pace::OncePerFrame,
        &automation};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(missing(run.echoed, {"viewport: selected Water (mesh)",
                                   "details: Water's texture is logo.png", "undo: Set texture"}),
              std::vector<std::string>{})
        << logged(run.echoed);
    EXPECT_FALSE(anyContains(run.echoed, "dropped")) << "it went to the field, not the view";
}

/// Draws a rectangle around every scene icon with the command modifier held, from its bottom-right
/// corner up. Whether there were icons to draw it around.
bool selectAllInARectangle(const coil::automation::AutomationService& automation,
                           FakeWindowSystem& windows, WindowId window) {
    const std::optional<Rect> icons = aroundTheIcons(automation, 4.0F);
    if (!icons) {
        return false;
    }
    const Point from{.x = icons->right(), .y = icons->bottom()};
    const Point to{.x = icons->left(), .y = icons->top()};
    inject(windows, PointerPressed{.window = window,
                                   .pointer = kMouse,
                                   .button = PointerButton::Primary,
                                   .position = from,
                                   .modifiers = coil::platform::commandModifier()});
    inject(windows, PointerMoved{.window = window, .pointer = kMouse, .position = to});
    inject(windows, PointerReleased{.window = window,
                                    .pointer = kMouse,
                                    .button = PointerButton::Primary,
                                    .position = to});
    return true;
}

/// One step per frame: selects every object with a rectangle, types 0 into the first axis of
/// theirs that differs (a dash in the details), then undoes that.
void levelTheSelection(int& step, const coil::automation::AutomationService& automation,
                       FakeWindowSystem& windows, WindowId window) {
    if (step == 0) {
        step = selectAllInARectangle(automation, windows, window) ? 1 : 0;
    } else if (step == 1) {
        if (const std::optional<Point> dash = middleOfPart(automation, "", "mixed values")) {
            click(windows, window, *dash);
            inject(windows, coil::platform::TextEntered{.window = window, .text = "0"});
            inject(windows, KeyPressed{.window = window, .key = Key::Enter});
            step = 2;
        }
    } else if (step == 2) {
        inject(windows, KeyPressed{.window = window,
                                   .key = Key::Z,
                                   .modifiers = coil::platform::commandModifier()});
        step = 3;
    } else if (step == 3) {
        step = 4; // A frame after the undo.
    }
}

TEST(ViewportDemo, SeveralSelectedObjectsShareTheirDetailsAndOneEditSetsThemAll) {
    coil::automation::AutomationService automation;
    int step = 0;
    const AppRun run{
        [&](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& /*seen*/) {
            levelTheSelection(step, automation, windows, window);
        },
        [&step](const Seen& /*seen*/) { return step == 4; }, AppRun::Pace::OncePerFrame,
        &automation};
    EXPECT_EQ(run.result, 0);
    const std::string selected =
        lineLike(run.echoed, "viewport: selected ", " objects in a rectangle");
    ASSERT_FALSE(selected.empty()) << logged(run.echoed);
    const std::string count =
        selected.substr(std::string_view{"viewport: selected "}.size(),
                        selected.find(" objects") - std::string_view{"viewport: selected "}.size());
    EXPECT_EQ(missing(run.echoed,
                      {std::format("details: Position of {} objects set", count), "undo: Move"}),
              std::vector<std::string>{})
        << logged(run.echoed);
}

TEST(ContentBrowserDemo, ShowsTheRootsFoldersAndOnlyItsImageAndFbxCards) {
    const std::unique_ptr<AppRun> run = runToFirstFrame();
    const Seen& seen = run->seen;
    EXPECT_TRUE(seen.shows("content"));
    EXPECT_TRUE(seen.shows("Meshes/"));
    EXPECT_TRUE(seen.shows("Textures/"));
    EXPECT_FALSE(seen.shows("../")); // no parent at the root
    EXPECT_TRUE(seen.shows("logo.png"));
    EXPECT_TRUE(seen.shows("Texture"));
    EXPECT_TRUE(seen.fills(viewport_demo::kTextureHeader));
    EXPECT_FALSE(seen.shows("README.txt"));
    EXPECT_FALSE(seen.shows("FBX")); // no FBX file at the root
}

TEST(ContentBrowserDemo, AFolderClickShowsItsYellowFbxCardsAndTheParentGoesBack) {
    bool sawMeshes = false;
    const AppRun run{
        [&sawMeshes](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            if (seen.shows("Meshes/")) {
                click(windows, window, seen.at("Meshes/"));
            } else if (seen.shows("Meshes")) {
                sawMeshes = seen.shows("crate.fbx") && seen.shows("barrel.fbx") &&
                            seen.shows("FBX") && seen.shows("Props/") &&
                            seen.fills(viewport_demo::kFbxHeader) &&
                            !seen.fills(viewport_demo::kTextureHeader);
                click(windows, window, seen.at("../"));
            }
        },
        [&sawMeshes](const Seen& seen) { return sawMeshes && seen.shows("logo.png"); },
        AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(sawMeshes);
    EXPECT_TRUE(run.seen.shows("logo.png")); // back at the root
    EXPECT_TRUE(run.seen.shows("content"));
}

/// Whether the frame shows all of `text`, in one line or in several that follow each other. Spaces
/// do not count, since a line may end in place of one.
bool showsWrapped(const Seen& seen, std::string text) {
    std::string shown;
    for (const std::string& line : seen.texts) {
        shown += line;
    }
    std::erase(shown, ' ');
    std::erase(text, ' ');
    return shown.contains(text);
}

TEST(ContentBrowserDemo, DroppingACardOnTheViewportAlertsItsAbsolutePathUntilOk) {
    const std::string path = samplePath("logo.png");
    bool alerted = false;
    const AppRun run{
        [&alerted, &path](int wait, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            if (wait == 1) {
                drag(windows, window, PointerButton::Primary, seen.at("logo.png"),
                     seen.viewCentre());
            } else if (seen.shows(std::string{viewport_demo::kDropTitle})) {
                alerted = showsWrapped(seen, path);
                click(windows, window, seen.at("OK"));
            }
        },
        [&alerted](const Seen& seen) {
            return alerted && !seen.shows(std::string{viewport_demo::kDropTitle});
        },
        AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(alerted);
    EXPECT_FALSE(run.seen.shows(std::string{viewport_demo::kDropTitle})); // OK closed it
    EXPECT_EQ(run.seen.draws.size(), 1U); // the drag never reached the camera
}

TEST(ContentBrowserDemo, AnFbxCardDropsTooAndEscapeClosesTheAlert) {
    const std::string path = samplePath("Meshes/crate.fbx");
    bool alerted = false;
    const AppRun run{[&alerted, &path](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                                       const Seen& seen) {
                         if (seen.shows(std::string{viewport_demo::kDropTitle})) {
                             alerted = showsWrapped(seen, path);
                             inject(windows, KeyPressed{.window = window, .key = Key::Escape});
                         } else if (seen.shows("crate.fbx") && !alerted) {
                             drag(windows, window, PointerButton::Primary, seen.at("crate.fbx"),
                                  seen.viewCentre());
                         } else if (seen.shows("Meshes/")) {
                             click(windows, window, seen.at("Meshes/"));
                         }
                     },
                     [&alerted](const Seen& seen) {
                         return alerted && !seen.shows(std::string{viewport_demo::kDropTitle});
                     },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(alerted);
    EXPECT_FALSE(run.seen.shows(std::string{viewport_demo::kDropTitle}));
}

TEST(ContentBrowserDemo, DroppingElsewhereOrClickingACardAlertsNothing) {
    const AppRun run{[](int wait, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
                         if (wait == 1) {
                             // Onto the folder pane, then a plain click on the card.
                             drag(windows, window, PointerButton::Primary, seen.at("logo.png"),
                                  seen.at("Textures/"));
                             click(windows, window, seen.at("logo.png"));
                         }
                     },
                     [](const Seen& seen) { return seen.frames >= 3; }};
    EXPECT_EQ(run.result, 0);
    EXPECT_FALSE(run.seen.shows(std::string{viewport_demo::kDropTitle}));
    EXPECT_TRUE(run.seen.shows("logo.png")); // still at the root: the drop opened nothing
}

TEST(ContentBrowserDemo, CardIconsAreSurfacesTheIconSizeInPixels) {
    const AppRun run{[](int wait, FakeWindowSystem& windows, WindowId window, const Seen& /*s*/) {
                         if (wait == 1) {
                             EXPECT_TRUE(windows.changeDisplayScale(window, 2.0F).has_value());
                         }
                     },
                     [](const Seen& seen) { return seen.draws.size() >= 2; }};
    EXPECT_EQ(run.result, 0);
    // Made after the scene's surface: 2 (textures) and 3 (FBX), destroyed when the app ended.
    EXPECT_EQ(run.renderer.surfaceSize(SurfaceId{.value = 2}).error().code(), ErrorCode::NotFound);
}

/// A loader that knows only the two icon files: a 1 x 1 image whose red channel is the name's
/// length, else NotFound.
Expected<coil::Image> fakeLoad(const std::filesystem::path& file) {
    const std::string name = file.filename().string();
    if (name != viewport_demo::kTextureIconFile && name != viewport_demo::kFbxIconFile) {
        return std::unexpected{coil::Error{ErrorCode::NotFound, name}};
    }
    coil::Image image(1, 1);
    image.pixels().front() = coil::Pixel{.r = static_cast<std::uint8_t>(name.size())};
    return image;
}

Expected<coil::Image> failingLoad(const std::filesystem::path& file) {
    return std::unexpected{coil::Error{ErrorCode::InvalidArgument, file.string()}};
}

TEST(ContentSetup, LoadsBothIconsFromTheAssetsFolder) {
    const auto setup = viewport_demo::loadContentSetup("/some/content", "/assets", &fakeLoad);
    ASSERT_TRUE(setup.has_value());
    EXPECT_EQ(setup->root, std::filesystem::path{"/some/content"});
    EXPECT_EQ(setup->textureIcon.pixel(0, 0).value_or(coil::Pixel{}).r,
              viewport_demo::kTextureIconFile.size());
    EXPECT_EQ(setup->fbxIcon.pixel(0, 0).value_or(coil::Pixel{}).r,
              viewport_demo::kFbxIconFile.size());
}

TEST(ContentSetup, FailsWithTheLoadersError) {
    const auto setup = viewport_demo::loadContentSetup("/c", "/assets", &failingLoad);
    ASSERT_FALSE(setup.has_value());
    EXPECT_EQ(setup.error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(setup.error().message(),
              (std::filesystem::path{"/assets"} / viewport_demo::kTextureIconFile).string());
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
    EXPECT_EQ(viewport_demo::runViewportDemo(windows, windows, factory, engine, font, clock,
                                             sampleContent()),
              1);
    EXPECT_TRUE(windows.windows().empty());
}

/// Switches the bottom panel to the console and back, one step per frame: clicks the "Console log"
/// tab, checks the console (`sawConsole`), then clicks the "File explorer" tab.
void switchPanels(int& step, bool& sawConsole, FakeWindowSystem& windows, WindowId window,
                  const Seen& seen) {
    if (step == 0 && seen.shows("logo.png")) {
        click(windows, window, seen.at("Console log"));
        step = 2;
    } else if (step == 2 && anyContains(seen.texts, "tab activated: Console log")) {
        sawConsole = !seen.shows("logo.png") &&
                     anyContains(seen.texts, "pointer 1 pressed Primary at") &&
                     anyContains(seen.texts, "pointer 1 released Primary at");
        click(windows, window, seen.at("File explorer"));
        step = 4;
    }
}

TEST(PanelSwitchDemo, TheTabsSwitchTheBottomPanelToTheConsoleOfEveryEventAndBack) {
    int step = 0;
    bool sawConsole = false;
    const AppRun run{[&step, &sawConsole](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                                          const Seen& seen) {
                         switchPanels(step, sawConsole, windows, window, seen);
                     },
                     [&step](const Seen& seen) { return step == 4 && seen.shows("logo.png"); },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(sawConsole);
    EXPECT_EQ(step, 4);
    // The content browser is back, the console gone.
    EXPECT_TRUE(run.seen.shows("logo.png") && !anyContains(run.seen.texts, "tab activated"));
    // Every event also went to the echo, timestamped.
    EXPECT_EQ(missing(run.echoed, {"    0.", "pointer 1 pressed Primary at",
                                   "tab activated: Console log", "tab activated: File explorer"}),
              std::vector<std::string>{});
}

/// Opens Meshes/, goes back, drops logo.png on the viewport and closes the alert, one step per
/// frame.
void browseDropAndClose(int& step, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
    if (step == 0 && seen.shows("Meshes/")) {
        click(windows, window, seen.at("Meshes/"));
        step = 1;
    } else if (step == 1 && seen.shows("Meshes")) {
        click(windows, window, seen.at("content"));
        step = 2;
    } else if (step == 2 && seen.shows("logo.png")) {
        drag(windows, window, PointerButton::Primary, seen.at("logo.png"), seen.viewCentre());
        step = 3;
    } else if (step == 3 && seen.shows(std::string{viewport_demo::kDropTitle})) {
        click(windows, window, seen.at("OK"));
        step = 4;
    }
}

TEST(PanelSwitchDemo, TheLogRecordsFoldersDropsAndAlerts) {
    const std::string path = samplePath("logo.png");
    int step = 0;
    const AppRun run{[&step](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                             const Seen& seen) { browseDropAndClose(step, windows, window, seen); },
                     [&step](const Seen& seen) {
                         return step == 4 && !seen.shows(std::string{viewport_demo::kDropTitle});
                     },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(step, 4);
    EXPECT_EQ(
        missing(run.echoed, {"folder opened: content/Meshes", "folder opened: content",
                             std::format("dropped {} on the viewport at", path),
                             std::format("alert shown: {}: {}", viewport_demo::kDropTitle, path),
                             "alert closed", "pointer 1 moved to"}),
        std::vector<std::string>{});
}

/// Clicks the main panel's "Node editor" tab, drags a Source and an Add node from the palette
/// onto the canvas and wires the Source's outlet to the Add's first inlet, one step per frame.
/// Nodes are dropped left of the palette's "Source node" row, so their ports are found from where
/// they were dropped (a node is centred on its drop point). Then drops a content card where the
/// viewport was, which must do nothing now that the viewport is hidden.
struct GraphSteps {
    int step = 0;
    bool viewportHidden = false;
    bool portsShown = false; ///< Both nodes' port labels, once they were dropped.
    Point viewCentre{};
};

void buildAGraph(GraphSteps& steps, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
    int& step = steps.step;
    const Point row = seen.at("Source node");
    const Point source{.x = row.x - 450.0F, .y = row.y + 100.0F};
    const Point add{.x = row.x - 200.0F, .y = row.y + 100.0F};
    if (step == 0 && seen.shows("Node editor")) {
        steps.viewCentre = seen.viewCentre();
        click(windows, window, seen.at("Node editor"));
        step = 2;
    } else if (step == 2 && seen.shows("Source node")) {
        steps.viewportHidden = !seen.surface.has_value();
        drag(windows, window, PointerButton::Primary, row, source);
        step = 3;
    } else if (step == 3 && seen.shows("Source")) {
        drag(windows, window, PointerButton::Primary, seen.at("Add node"), add);
        step = 4;
    } else if (step == 4 && seen.shows("Add")) {
        // Source (58 high): its outlet 9 below its centre, on its right edge. Add (82 high): its
        // first inlet 3 above its centre, on its left edge.
        drag(windows, window, PointerButton::Primary,
             Point{.x = source.x + (viewport_demo::kNodeWidth / 2.0F), .y = source.y + 9.0F},
             Point{.x = add.x - (viewport_demo::kNodeWidth / 2.0F), .y = add.y - 3.0F});
        step = 5;
    } else if (step == 5) {
        steps.portsShown = seen.shows("value") && seen.shows("sum");
        drag(windows, window, PointerButton::Primary, seen.at("logo.png"), steps.viewCentre);
        step = 6;
    } else if (step == 6) {
        step = 7; // A frame after the card was dropped.
    }
}

TEST(NodeEditorDemo, TheMainTabsSwitchToANodeEditorWhereNodesAreDroppedAndWired) {
    GraphSteps steps;
    const AppRun run{[&steps](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                              const Seen& seen) { buildAGraph(steps, windows, window, seen); },
                     [&steps](const Seen& /*seen*/) { return steps.step == 7; },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(steps.step, 7);
    EXPECT_TRUE(steps.viewportHidden);
    // The card dropped where the hidden viewport was did nothing.
    const bool dropIgnored = !anyContains(run.echoed, "dropped") &&
                             !run.seen.shows(std::string{viewport_demo::kDropTitle});
    EXPECT_TRUE(dropIgnored);
    EXPECT_TRUE(steps.portsShown);
    EXPECT_EQ(
        missing(run.echoed, {"tab activated: Node editor", "node added: Source #1 at",
                             "node added: Add #2 at", "link made: Source #1.value -> Add #2.a"}),
        std::vector<std::string>{});
}

/// Where a release tears a tab off: left of the main window, which the fake puts at (100, 100).
constexpr Point kOutside{.x = -300.0F, .y = 60.0F};

/// Tears the 3D viewport's tab off, checks it draws in its new window with that window's renderer,
/// then closes that window, which docks the viewport back; one step per frame.
struct ViewportTearOff {
    int step = 0;
    bool mainSurfaceGone = false;     ///< The main renderer's viewport surface, once torn off.
    bool tornSurfaceReleased = false; ///< The torn-off renderer's, once its window closed.
    std::size_t mainDraws = 0;        ///< Scene draws in the main window before it came back.
};

void tearOffTheViewport(ViewportTearOff& steps, FakeWindowSystem& windows, WindowId window,
                        const Seen& seen) {
    if (steps.step == 0 && seen.shows("3D viewport") && seen.surface.has_value()) {
        drag(windows, window, PointerButton::Primary, seen.at("3D viewport"), kOutside);
        steps.step = 1;
    } else if (steps.step == 1 && seen.torn && seen.torn->showsScene && seen.torn->sceneDraws > 0) {
        steps.mainSurfaceGone = !seen.surfaceSize.has_value();
        steps.mainDraws = seen.draws.size();
        EXPECT_TRUE(windows.requestClose(seen.torn->window).has_value());
        steps.step = 2;
    } else if (steps.step == 2 && seen.windowCount == 1 && seen.draws.size() > steps.mainDraws) {
        steps.tornSurfaceReleased = seen.torn && !seen.torn->surfaceAlive;
        steps.step = 3;
    }
}

TEST(DockingDemo, ATornOffViewportDrawsInItsOwnWindowAndDocksBackWhenThatWindowCloses) {
    ViewportTearOff steps;
    const AppRun run{
        [&steps](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            tearOffTheViewport(steps, windows, window, seen);
        },
        [&steps](const Seen& /*seen*/) { return steps.step == 3; }, AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(steps.step, 3);
    EXPECT_TRUE(steps.mainSurfaceGone) << "the surface left the main window's renderer";
    EXPECT_TRUE(steps.tornSurfaceReleased) << "and was destroyed in the closed window's";
    const bool redrawnInANewSurface =
        !run.seen.draws.empty() && run.seen.draws.back().surface != kSurface;
    EXPECT_TRUE(redrawnInANewSurface) << "drawn into a new main surface";
    EXPECT_EQ(missing(run.echoed, {"tab torn off: 3D viewport into a new window",
                                   "tab docked: 3D viewport into stack 1"}),
              std::vector<std::string>{});
}

/// Tears the Console log's tab off, then drags it from its window back onto the main window's
/// bottom tab bar; one step per frame.
void tearOffAndRedockTheConsole(int& step, FakeWindowSystem& windows, WindowId window,
                                const Seen& seen) {
    if (step == 0 && seen.shows("Console log")) {
        drag(windows, window, PointerButton::Primary, seen.at("Console log"), kOutside);
        step = 1;
    } else if (step == 1 && seen.torn && seen.windowCount == 2 &&
               anyContains(seen.torn->texts, "tab torn off: Console log")) {
        // The File explorer tab's spot, on the desktop, then in the torn-off window.
        const Point target = seen.at("File explorer");
        const coil::platform::ScreenPoint main = windows.position(window).value_or({});
        const coil::platform::ScreenPoint torn = windows.position(seen.torn->window).value_or({});
        drag(windows, seen.torn->window, PointerButton::Primary, seen.torn->at("Console log"),
             Point{.x = target.x + static_cast<float>(main.x - torn.x),
                   .y = target.y + static_cast<float>(main.y - torn.y)});
        step = 2;
    } else if (step == 2 && seen.windowCount == 1 && seen.shows("Console log")) {
        step = 3;
    }
}

TEST(DockingDemo, ATornOffConsoleShowsTheLogAndDocksBackWhenItsTabIsDraggedHome) {
    int step = 0;
    const AppRun run{
        [&step](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            tearOffAndRedockTheConsole(step, windows, window, seen);
        },
        [&step](const Seen& /*seen*/) { return step == 3; }, AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(step, 3);
    EXPECT_EQ(missing(run.echoed, {"tab torn off: Console log into a new window",
                                   "tab docked: Console log into stack 2 at position 1"}),
              std::vector<std::string>{});
}

/// Tears the File explorer's tab off, then drops a card from its window where the viewport is in
/// the main window; one step per frame.
struct ExplorerTearOff {
    int step = 0;
    Point viewCentre{};
    bool ownIcons = false;   ///< The torn-off window drew the card icons from its own renderer.
    bool ghostShown = false; ///< Mid-drag, the drag ghost showed in the torn-off window.
};

void dropFromATornOffExplorer(ExplorerTearOff& steps, FakeWindowSystem& windows, WindowId window,
                              const Seen& seen) {
    if (steps.step == 0 && seen.shows("File explorer") && seen.surface.has_value()) {
        steps.viewCentre = seen.viewCentre();
        drag(windows, window, PointerButton::Primary, seen.at("File explorer"), kOutside);
        steps.step = 1;
    } else if (steps.step == 1 && seen.torn &&
               std::ranges::find(seen.torn->texts, "logo.png") != seen.torn->texts.end()) {
        steps.ownIcons = !seen.torn->surfacesDrawn.empty() && seen.torn->drawsOwnSurfaces;
        const Point card = seen.torn->at("logo.png");
        inject(windows, PointerPressed{.window = seen.torn->window,
                                       .pointer = kMouse,
                                       .button = PointerButton::Primary,
                                       .position = card});
        inject(windows, PointerMoved{.window = seen.torn->window,
                                     .pointer = kMouse,
                                     .position = Point{.x = card.x + 40.0F, .y = card.y + 40.0F}});
        steps.step = 2;
    } else if (steps.step == 2 && seen.torn) {
        // The card's name, and the ghost's under the pointer.
        steps.ghostShown = std::ranges::count(seen.torn->texts, "logo.png") >= 2;
        inject(windows, PointerMoved{.window = seen.torn->window,
                                     .pointer = kMouse,
                                     .position = steps.viewCentre});
        inject(windows, PointerReleased{.window = seen.torn->window,
                                        .pointer = kMouse,
                                        .button = PointerButton::Primary,
                                        .position = steps.viewCentre});
        steps.step = 3;
    } else if (steps.step == 3) {
        steps.step = 4; // A frame after the card was dropped.
    }
}

TEST(DockingDemo, ACardFromATornOffExplorerCannotDropOnTheViewportInAnotherWindow) {
    ExplorerTearOff steps;
    const AppRun run{
        [&steps](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            dropFromATornOffExplorer(steps, windows, window, seen);
        },
        [&steps](const Seen& /*seen*/) { return steps.step == 4; }, AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(steps.step, 4);
    EXPECT_TRUE(anyContains(run.echoed, "tab torn off: File explorer"));
    EXPECT_TRUE(steps.ownIcons);
    EXPECT_TRUE(steps.ghostShown);
    const bool dropIgnored = !anyContains(run.echoed, "dropped") &&
                             !run.seen.shows(std::string{viewport_demo::kDropTitle});
    EXPECT_TRUE(dropIgnored);
}

/// Closes the Console log from its tab's menu, then reopens it from the File explorer tab's menu;
/// one step per frame.
void closeAndReopenTheConsole(int& step, FakeWindowSystem& windows, WindowId window,
                              const Seen& seen) {
    if (step == 0 && seen.shows("Console log")) {
        rightClick(windows, window, seen.at("Console log"));
        step = 1;
    } else if (step == 1 && seen.shows("Float in new window") && seen.shows("Dock all here")) {
        click(windows, window, seen.at("Close"));
        step = 2;
    } else if (step == 2 && !seen.shows("Console log") && !seen.shows("Close")) {
        rightClick(windows, window, seen.at("File explorer"));
        step = 3;
    } else if (step == 3 && seen.shows("Reopen Console log")) {
        click(windows, window, seen.at("Reopen Console log"));
        step = 4;
    } else if (step == 4 && seen.shows("Console log")) {
        step = 5;
    }
}

TEST(MenusDemo, ATabsMenuClosesItAndTheBarsMenuReopensIt) {
    int step = 0;
    const AppRun run{
        [&step](int /*wait*/, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
            closeAndReopenTheConsole(step, windows, window, seen);
        },
        [&step](const Seen& /*seen*/) { return step == 5; }, AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(step, 5);
    EXPECT_EQ(missing(run.echoed, {"tab closed: Console log", "tab reopened: Console log",
                                   "tab activated: Console log"}),
              std::vector<std::string>{});
}

/// Floats the Console log into a window of its own from its tab's menu (where floating it again is
/// disabled), then docks every tab into the bottom stack from the File explorer tab's menu (after
/// which docking all there again is disabled); one step per frame.
void floatAndDockAll(int& step, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
    const bool tornMenu =
        seen.torn && std::ranges::contains(seen.torn->texts, "Float in new window");
    if (step == 0 && seen.shows("Console log")) {
        rightClick(windows, window, seen.at("Console log"));
        step = 1;
    } else if (step == 1 && seen.shows("Float in new window")) {
        click(windows, window, seen.at("Float in new window"));
        step = 2;
    } else if (step == 2 && seen.windowCount == 2 && seen.torn &&
               !seen.shows("Float in new window")) {
        rightClick(windows, seen.torn->window, seen.torn->at("Console log"));
        step = 3;
    } else if (step == 3 && tornMenu) {
        // Alone in its window: the item is disabled, so clicking it leaves the menu open.
        click(windows, seen.torn->window, seen.torn->at("Float in new window"));
        step = 4;
    } else if (step == 4 && tornMenu) {
        rightClick(windows, window, seen.at("File explorer"));
        step = 5;
    } else if (step == 5 && seen.shows("Dock all here")) {
        click(windows, window, seen.at("Dock all here"));
        step = 6;
    } else if (step == 6 && seen.windowCount == 1 && seen.shows("Console log")) {
        rightClick(windows, window, seen.at("Console log"));
        step = 7;
    } else if (step == 7 && seen.shows("Dock all here")) {
        // No other stack has tabs left: disabled too.
        click(windows, window, seen.at("Dock all here"));
        step = 8;
    } else if (step == 8 && seen.shows("Dock all here")) {
        step = 9;
    }
}

TEST(MenusDemo, ATabFloatsIntoAWindowAndDockAllHereGathersEveryTab) {
    int step = 0;
    const AppRun run{[&step](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                             const Seen& seen) { floatAndDockAll(step, windows, window, seen); },
                     [&step](const Seen& /*seen*/) { return step == 9; },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(step, 9);
    // The main stack's two tabs and the floating window's one come into the bottom stack.
    EXPECT_EQ(missing(run.echoed, {"tab torn off: Console log into a new window",
                                   "tabs docked: 2 into stack 2", "tabs docked: 1 into stack 2"}),
              std::vector<std::string>{});
    EXPECT_TRUE(run.seen.shows("3D viewport"));
    EXPECT_TRUE(run.seen.shows("Drag a tab here")) << "the main stack is left empty";
}

/// On the node editor's canvas: adds a Source node from the canvas's menu, then deletes it from
/// the node's menu; one step per frame.
void addAndDeleteANode(int& step, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
    const Point row = seen.at("Source node");
    const Point spot{.x = row.x - 300.0F, .y = row.y + 120.0F};
    if (step == 0 && seen.shows("Node editor")) {
        click(windows, window, seen.at("Node editor"));
        step = 1;
    } else if (step == 1 && seen.shows("Source node")) {
        rightClick(windows, window, spot);
        step = 2;
    } else if (step == 2 && seen.shows("Add Source node") && seen.shows("Frame all")) {
        click(windows, window, seen.at("Add Source node"));
        step = 3;
    } else if (step == 3 && seen.shows("Source") && !seen.shows("Frame all")) {
        rightClick(windows, window, spot);
        step = 4;
    } else if (step == 4 && seen.shows("Delete") && seen.shows("Disconnect wires")) {
        click(windows, window, seen.at("Delete"));
        step = 5;
    } else if (step == 5 && !seen.shows("Source") && !seen.shows("Delete")) {
        step = 6;
    }
}

TEST(MenusDemo, TheCanvasMenuAddsANodeAndTheNodesMenuDeletesIt) {
    int step = 0;
    const AppRun run{[&step](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                             const Seen& seen) { addAndDeleteANode(step, windows, window, seen); },
                     [&step](const Seen& /*seen*/) { return step == 6; },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(step, 6);
    EXPECT_EQ(
        missing(run.echoed, {"node added: Source #1", "selected: Source #1", "deleted: Source #1"}),
        std::vector<std::string>{});
}

/// Picks Show details, Copy path, then Open in viewport from logo.png's card menu; one step per
/// frame.
void useACardsMenu(int& step, FakeWindowSystem& windows, WindowId window, const Seen& seen) {
    constexpr std::array<std::string_view, 3> kItems{"Show details", "Copy path",
                                                     "Open in viewport"};
    // Even steps open the menu, odd ones pick the next item.
    if (step < 6 && step % 2 == 0 && seen.shows("logo.png") && !seen.shows("Copy path")) {
        rightClick(windows, window, seen.at("logo.png"));
        ++step;
    } else if (step < 6 && step % 2 == 1 && seen.shows("Copy path")) {
        click(windows, window, seen.at(std::string{kItems.at(static_cast<std::size_t>(step / 2))}));
        ++step;
    }
}

TEST(MenusDemo, ACardsMenuShowsItsDetailsAndPathAndOpensItInTheViewport) {
    const std::string path = samplePath("logo.png");
    int step = 0;
    const AppRun run{[&step](int /*wait*/, FakeWindowSystem& windows, WindowId window,
                             const Seen& seen) { useACardsMenu(step, windows, window, seen); },
                     [&step](const Seen& seen) {
                         return step == 6 && seen.shows(std::string{viewport_demo::kDropTitle});
                     },
                     AppRun::Pace::OncePerFrame};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(step, 6);
    const std::string folder = std::filesystem::path{path}.parent_path().string();
    const std::uintmax_t bytes = std::filesystem::file_size(path);
    EXPECT_EQ(
        missing(run.echoed,
                {std::format("details: logo.png: texture file, {} bytes, in {}", bytes, folder),
                 std::format("path: {}", path), std::format("opened in the viewport: {}", path),
                 std::format("alert shown: {}: {}", viewport_demo::kDropTitle, path)}),
        std::vector<std::string>{});
}

} // namespace
