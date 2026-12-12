// click_me (Milestone 2): a "Click me" button counting clicks into a label, driven through fakes.
#include "click_me.hpp"

#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/render/text.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::DirectPresentation;
using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::platform::Key;
using coil::platform::KeyPressed;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::PointerPressed;
using coil::platform::PointerReleased;
using coil::platform::RawInputEvent;
using coil::platform::WindowId;
using coil::platform::testing::FakeClock;
using coil::platform::testing::FakeWindowSystem;
using coil::render::DrawCommand;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FontId;
using coil::render::RenderBackend;
using coil::render::RenderTargetDesc;
using coil::render::RenderTargetId;
using coil::render::testing::FakeTextEngine;
using coil::render::testing::RecordingRenderBackend;

constexpr PointerId kMouse{.value = 1};
/// The window's centre, where the button is; and a point well away from it.
constexpr Point kOnButton{.x = 240.0F, .y = 160.0F};
constexpr Point kOffButton{.x = 10.0F, .y = 10.0F};
/// The app's only render target (the recording backend numbers targets from 1).
constexpr RenderTargetId kTarget{.value = 1};
/// After this many waits the hook closes the window whatever happened, so a broken app still ends.
constexpr int kMaxWaits = 40;

/// The text of each glyph run in `frame`, in order. The fake engine's glyph ids are code points.
std::vector<std::string> textsIn(const DrawList& frame) {
    std::vector<std::string> texts;
    for (const DrawCommand& command : frame.commands()) {
        if (const auto* run = std::get_if<DrawGlyphRun>(&command)) {
            std::string text;
            for (const auto& glyph : run->run.glyphs) {
                text.push_back(static_cast<char>(glyph.glyph.value));
            }
            texts.push_back(std::move(text));
        }
    }
    return texts;
}

/// Runs the app on fakes. Before each wait, `script` gets the wait's number (from 1) and the window
/// and may inject input; the window is closed once `done` holds for the frames so far (or after
/// kMaxWaits waits).
struct AppRun {
    using Script = std::function<void(int wait, FakeWindowSystem&, WindowId)>;
    using Done = std::function<bool(const std::vector<std::vector<std::string>>& frames)>;

    AppRun(const Script& script, const Done& done)
        : result{launch(script, done)} {}

    /// Installs the wait hook and runs the app; returns runClickMe's result.
    int launch(const Script& script, const Done& done) {
        windows.setWaitHook([this, script, done] {
            ++waits;
            const std::vector<WindowId> ids = windows.windows();
            if (ids.empty()) {
                return;
            }
            // Frames must be read during the run: the target goes when the app ends.
            const Expected<std::vector<DrawList>> recorded = renderer.frames(kTarget);
            frames.clear();
            if (recorded) {
                for (const DrawList& frame : *recorded) {
                    frames.push_back(textsIn(frame));
                }
            }
            if (done(frames) || waits >= kMaxWaits) {
                EXPECT_TRUE(windows.requestClose(ids.front()).has_value());
                return;
            }
            script(waits, windows, ids.front());
        });
        return click_me::runClickMe(windows, windows, renderer, engine, font, clock, log);
    }

    FakeClock clock;
    FakeWindowSystem windows{clock};
    RecordingRenderBackend renderer;
    FakeTextEngine engine;
    FontId font = engine.addFont({});
    std::ostringstream log;
    int waits = 0;
    /// The texts drawn in each frame, oldest first, as of the last wait.
    std::vector<std::vector<std::string>> frames;
    int result;
};

void inject(FakeWindowSystem& windows, const RawInputEvent& event) {
    EXPECT_TRUE(windows.injectInput(event).has_value()) << "injectInput failed";
}

/// A primary press at `down` and release at `up`.
void click(FakeWindowSystem& windows, WindowId window, Point down, Point up) {
    inject(windows, PointerPressed{.window = window,
                                   .pointer = kMouse,
                                   .button = PointerButton::Primary,
                                   .position = down});
    inject(windows, PointerReleased{.window = window,
                                    .pointer = kMouse,
                                    .button = PointerButton::Primary,
                                    .position = up});
}

/// Whether the newest frame shows `text`.
bool lastFrameShows(const std::vector<std::vector<std::string>>& frames, const std::string& text) {
    return !frames.empty() && std::ranges::any_of(frames.back(), [&text](const std::string& shown) {
        return shown == text;
    });
}

TEST(ClickMe, FirstFrameShowsTheButtonAndAZeroCount) {
    const AppRun run{[](int /*wait*/, FakeWindowSystem& /*windows*/, WindowId /*window*/) {},
                     [](const auto& frames) { return !frames.empty(); }};
    EXPECT_EQ(run.result, 0);
    ASSERT_EQ(run.frames.size(), 1U);
    EXPECT_EQ(run.frames.front(), (std::vector<std::string>{"Click me", "Clicked 0 times"}));
    EXPECT_EQ(run.log.str(), "");
}

TEST(ClickMe, EachClickCountsAndShows) {
    // Click on waits 1, 3 and 5; the waits in between let a frame render.
    const AppRun run{[](int wait, FakeWindowSystem& windows, WindowId window) {
                         if (wait % 2 == 1 && wait <= 5) {
                             click(windows, window, kOnButton, kOnButton);
                         }
                     },
                     [](const auto& frames) { return lastFrameShows(frames, "Clicked 3 times"); }};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.log.str(), "Clicked 1 times\nClicked 2 times\nClicked 3 times\n");
    EXPECT_TRUE(lastFrameShows(run.frames, "Clicked 3 times"));
    EXPECT_LT(run.waits, kMaxWaits);
}

TEST(ClickMe, TabThenEnterClicks) {
    const AppRun run{[](int wait, FakeWindowSystem& windows, WindowId window) {
                         if (wait == 1) {
                             inject(windows, KeyPressed{.window = window, .key = Key::Tab});
                             inject(windows, KeyPressed{.window = window, .key = Key::Enter});
                         }
                     },
                     [](const auto& frames) { return lastFrameShows(frames, "Clicked 1 times"); }};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.log.str(), "Clicked 1 times\n");
    EXPECT_LT(run.waits, kMaxWaits);
}

TEST(ClickMe, ReleasingOffTheButtonDoesNotCount) {
    const AppRun run{[](int wait, FakeWindowSystem& windows, WindowId window) {
                         if (wait == 1) {
                             click(windows, window, kOnButton, kOffButton);
                         }
                     },
                     [](const auto& /*frames*/) { return false; }};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.log.str(), "");
    EXPECT_TRUE(lastFrameShows(run.frames, "Clicked 0 times"));
}

/// What the direct rendering below saw: frames shown, and whether the window still existed when
/// the rendering was destroyed.
struct DirectLog {
    int framesDone = 0;
    std::optional<bool> windowAliveAtDestruction;
};

/// Draws with a recording backend into a target made by its direct presentation, and counts the
/// frames it is asked to show.
class DirectRendering final : public click_me::WindowRendering {
public:
    DirectRendering(RecordingRenderBackend& renderer, FakeWindowSystem& windows, WindowId window,
                    DirectLog& log)
        : m_renderer{&renderer}
        , m_windows{&windows}
        , m_window{window}
        , m_log{&log} {}

    ~DirectRendering() override {
        const std::vector<WindowId> ids = m_windows->windows();
        m_log->windowAliveAtDestruction = std::ranges::find(ids, m_window) != ids.end();
    }

    DirectRendering(const DirectRendering&) = delete;
    DirectRendering& operator=(const DirectRendering&) = delete;
    DirectRendering(DirectRendering&&) = delete;
    DirectRendering& operator=(DirectRendering&&) = delete;

    [[nodiscard]] RenderBackend& renderer() override { return *m_renderer; }

    [[nodiscard]] std::optional<DirectPresentation> presentation() override {
        return DirectPresentation{.createTarget =
                                      [renderer = m_renderer](const RenderTargetDesc& desc) {
                                          return renderer->createTarget(desc);
                                      },
                                  .frameDone = [log = m_log] -> Expected<void> {
                                      ++log->framesDone;
                                      return {};
                                  }};
    }

private:
    RecordingRenderBackend* m_renderer;
    FakeWindowSystem* m_windows;
    WindowId m_window;
    DirectLog* m_log;
};

/// What a run with DirectRendering produced.
struct DirectRun {
    int result = -1;
    /// Frames the target had presented at the first wait, when the window is closed.
    std::size_t presentsAtClose = 0;
    DirectLog direct;
    bool windowsLeft = true;
};

/// Runs the app with DirectRendering on fakes and closes the window at the first wait.
DirectRun runDirect() {
    FakeClock clock;
    FakeWindowSystem windows{clock};
    RecordingRenderBackend renderer;
    FakeTextEngine engine;
    const FontId font = engine.addFont({});
    std::ostringstream log;
    DirectRun run;
    windows.setWaitHook([&windows, &renderer, &run] {
        const std::vector<WindowId> ids = windows.windows();
        if (!ids.empty()) {
            run.presentsAtClose = renderer.presentCount(kTarget).value_or(0);
            EXPECT_TRUE(windows.requestClose(ids.front()).has_value());
        }
    });
    const click_me::RenderingFactory factory =
        [&renderer, &windows,
         &run](WindowId window) -> Expected<std::unique_ptr<click_me::WindowRendering>> {
        return std::make_unique<DirectRendering>(renderer, windows, window, run.direct);
    };
    run.result = click_me::runClickMe(windows, windows, factory, engine, font, clock, log);
    run.windowsLeft = !windows.windows().empty();
    return run;
}

TEST(ClickMe, DirectRenderingShowsFramesThroughFrameDoneAndGoesBeforeTheWindow) {
    const DirectRun run = runDirect();
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.presentsAtClose, 1U);
    EXPECT_EQ(run.direct.framesDone, 1);
    EXPECT_EQ(run.direct.windowAliveAtDestruction, std::optional<bool>{true});
    EXPECT_FALSE(run.windowsLeft);
}

TEST(ClickMe, ARenderingThatCannotBeMadeEndsTheAppAndClosesTheWindow) {
    FakeClock clock;
    FakeWindowSystem windows{clock};
    FakeTextEngine engine;
    const FontId font = engine.addFont({});
    std::ostringstream log;
    std::vector<WindowId> asked;
    const click_me::RenderingFactory factory =
        [&asked](WindowId window) -> Expected<std::unique_ptr<click_me::WindowRendering>> {
        asked.push_back(window);
        return std::unexpected{coil::Error{ErrorCode::Unavailable, "no GL"}};
    };

    EXPECT_EQ(click_me::runClickMe(windows, windows, factory, engine, font, clock, log), 1);
    EXPECT_EQ(asked.size(), 1U);
    EXPECT_TRUE(windows.windows().empty());
}

TEST(ClickMe, IdleRendersNothing) {
    // Nothing happens for kMaxWaits idle waits: only the first frame is drawn.
    const AppRun run{[](int /*wait*/, FakeWindowSystem& /*windows*/, WindowId /*window*/) {},
                     [](const auto& /*frames*/) { return false; }};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.waits, kMaxWaits);
    EXPECT_EQ(run.frames.size(), 1U);
}

} // namespace
