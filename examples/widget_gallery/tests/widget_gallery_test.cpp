// widget_gallery: the whole app on fakes, used with the pointer and the keyboard.
#include "widget_gallery.hpp"

#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clipboard.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/widgets/curve_editor.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Expected;
using coil::foundation::Point;
using coil::platform::Key;
using coil::platform::RawInputEvent;
using coil::platform::WindowId;
using coil::render::DrawList;

constexpr coil::platform::PointerId kMouse{.value = 1};
constexpr coil::render::RenderTargetId kTarget{.value = 1};
constexpr int kMaxWaits = 60;

/// The texts of a frame, and where the first of each starts.
using Seen = std::map<std::string, Point>;

Seen seenIn(const DrawList& frame) {
    Seen seen;
    for (const auto& command : frame.commands()) {
        if (const auto* run = std::get_if<coil::render::DrawGlyphRun>(&command)) {
            std::string text;
            for (const auto& glyph : run->run.glyphs) {
                text.push_back(static_cast<char>(glyph.glyph.value));
            }
            seen.emplace(std::move(text), run->origin);
        }
    }
    return seen;
}

class RecordingRendering final : public widget_gallery::WindowRendering {
public:
    explicit RecordingRendering(coil::render::RenderBackend& renderer)
        : m_renderer{&renderer} {}

    [[nodiscard]] coil::render::RenderBackend& renderer() override { return *m_renderer; }

    [[nodiscard]] std::optional<coil::core::DirectPresentation> presentation() override {
        return std::nullopt;
    }

private:
    coil::render::RenderBackend* m_renderer;
};

/// Runs the gallery on fakes: the next of `steps` gets to inject input. Input is handled before one
/// wait and shows in the frame drawn after it, so steps run at every second wait. The window closes
/// after the last.
struct AppRun {
    using Step = std::function<void(AppRun&)>;

    explicit AppRun(std::vector<Step> script)
        : steps(std::move(script))
        , result(run()) {}

    int run() {
        windows.setWaitHook([this] {
            const std::vector<WindowId> ids = windows.windows();
            if (ids.empty()) {
                return;
            }
            window = ids.front();
            const Expected<std::vector<DrawList>> frames = renderer.frames(kTarget);
            seen = frames && !frames->empty() ? seenIn(frames->back()) : Seen{};
            if (++waits % 2 == 0) {
                return;
            }
            if (next >= steps.size() || waits > kMaxWaits) {
                EXPECT_TRUE(windows.requestClose(window).has_value());
                return;
            }
            steps.at(next++)(*this);
        });
        return widget_gallery::runWidgetGallery(
            widget_gallery::AppServices{.windows = &windows,
                                        .input = &windows,
                                        .clipboard = &clipboard,
                                        .shaper = &engine,
                                        .font = engine.addFont({}),
                                        .clock = &clock},
            [this](
                WindowId /*window*/) -> Expected<std::unique_ptr<widget_gallery::WindowRendering>> {
                return std::make_unique<RecordingRendering>(renderer);
            });
    }

    void inject(const RawInputEvent& event) { EXPECT_TRUE(windows.injectInput(event).has_value()); }

    /// Clicks on `text` in the newest frame.
    void click(const std::string& text) {
        const auto found = seen.find(text);
        ASSERT_NE(found, seen.end()) << text;
        clickAt({.x = found->second.x + 2.0F, .y = found->second.y - 3.0F});
    }

    void clickAt(Point at) {
        inject(coil::platform::PointerPressed{.window = window, .pointer = kMouse, .position = at});
        inject(
            coil::platform::PointerReleased{.window = window, .pointer = kMouse, .position = at});
    }

    void type(const std::string& text) {
        inject(coil::platform::TextEntered{.window = window, .text = text});
    }

    void press(Key key) {
        inject(coil::platform::KeyPressed{.window = window, .key = key, .repeat = false});
    }

    [[nodiscard]] bool shows(const std::string& text) const { return seen.contains(text); }

    std::vector<Step> steps;
    coil::platform::testing::FakeClock clock;
    coil::platform::testing::FakeWindowSystem windows{clock};
    coil::platform::testing::FakeClipboard clipboard;
    coil::render::testing::RecordingRenderBackend renderer;
    coil::render::testing::FakeTextEngine engine;
    std::size_t next = 0;
    int waits = 0;
    WindowId window;
    Seen seen;
    int result;
};

/// A step that expects the line at the bottom to say `report` (unless empty), clicks on `text`,
/// types `typed` there and presses `key`.
struct Use {
    std::string report;
    std::string text;
    std::string typed;
    std::optional<Key> key;

    void operator()(AppRun& app) const {
        EXPECT_TRUE(report.empty() || app.shows(report)) << report;
        if (!text.empty()) {
            app.click(text);
        }
        if (!typed.empty()) {
            app.type(typed);
        }
        if (key) {
            app.press(*key);
        }
    }
};

/// Runs the gallery through `steps`, and expects it to get through all of them.
void expectRuns(const std::vector<Use>& steps) {
    const AppRun run{{steps.begin(), steps.end()}};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.next, steps.size());
}

TEST(WidgetGallery, ClicksReachTheirWidgetsAndAreReported) {
    expectRuns({{.report = "F12 shows how it is made", .text = "Snap", .typed = {}, .key = {}},
                {.report = "Snap is on", .text = "Mix", .typed = {}, .key = {}},
                {.report = "Blend is Mix", .text = "Disabled", .typed = {}, .key = {}},
                {.report = "Blend is Mix", .text = "Plain", .typed = {}, .key = {}},
                {.report = "Plain was clicked", .text = {}, .typed = {}, .key = {}}});
}

TEST(WidgetGallery, AGamepadMovesTheFocusAndPresses) {
    using coil::platform::GamepadButton;
    const auto pad = [](GamepadButton button) {
        return [button](AppRun& app) {
            app.inject(coil::platform::GamepadPressed{.window = app.window, .button = button});
            app.inject(coil::platform::GamepadReleased{.window = app.window, .button = button});
        };
    };
    const AppRun run{{pad(GamepadButton::RightShoulder), pad(GamepadButton::South),
                      [](const AppRun& app) { EXPECT_TRUE(app.shows("Plain was clicked")); }}};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.next, 3U);
}

TEST(WidgetGallery, RichTextShowsEachStyleAsItsOwnRun) {
    const AppRun run{{[](const AppRun& app) {
        EXPECT_TRUE(app.shows("Cmd+E"));
        EXPECT_TRUE(app.shows("selected node"));
    }}};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.next, 1U);
}

TEST(WidgetGallery, NotesTakeSeveralLines) {
    expectRuns(
        {{.report = {}, .text = "Notes about the material", .typed = "Grain", .key = Key::Enter},
         {.report = {}, .text = {}, .typed = "Knots", .key = Key::Tab},
         {.report = "Notes are 2 lines", .text = {}, .typed = {}, .key = {}}});
}

TEST(WidgetGallery, TextAndNumbersAreTyped) {
    expectRuns({{.report = {}, .text = "Name of the material", .typed = "Oak", .key = Key::Enter},
                {.report = "Name is \"Oak\"", .text = "40.0", .typed = "75", .key = Key::Enter},
                {.report = "Amount is 75.0 %", .text = "-2.50", .typed = "4", .key = Key::Tab},
                {.report = "Location is 1.00, 4.00, 0.00", .text = {}, .typed = {}, .key = {}}});
}

/// Expects "Plain" to be `factor` times as far from the corner as at (`before`).
void expectScaled(const AppRun& app, Point before, float factor) {
    const Point now = app.seen.at("Plain");
    EXPECT_FLOAT_EQ(now.x, before.x * factor);
    EXPECT_FLOAT_EQ(now.y, before.y * factor);
}

TEST(WidgetGallery, TheWholeInterfaceCanBeLarger) {
    Point before;
    const AppRun run{{[&before](AppRun& app) {
                          before = app.seen.at("Plain");
                          app.click("100 %");
                      },
                      Use{.report = {}, .text = "150 %", .typed = {}, .key = {}},
                      [&before](AppRun& app) {
                          expectScaled(app, before, 1.5F);
                          app.click("Plain");
                      },
                      Use{.report = "Plain was clicked", .text = "150 %", .typed = {}, .key = {}},
                      Use{.report = {}, .text = "75 %", .typed = {}, .key = {}},
                      [&before](const AppRun& app) { expectScaled(app, before, 0.75F); }}};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.next, run.steps.size());
}

/// The middles of the discs that mark the keys of a curve, from left to right.
std::vector<Point> curveKeys(const AppRun& app) {
    std::vector<Point> found;
    const Expected<std::vector<DrawList>> frames = app.renderer.frames(kTarget);
    if (!frames || frames->empty()) {
        return found;
    }
    constexpr float kSide = 2.0F * coil::widgets::CurveEditorStyle{}.keyRadius;
    for (const auto& command : frames->back().commands()) {
        if (const auto* disc = std::get_if<coil::render::FillRoundedRect>(&command);
            disc != nullptr && disc->rect.size.width == kSide && disc->rect.size.height == kSide) {
            found.push_back(
                {.x = disc->rect.left() + (kSide / 2.0F), .y = disc->rect.top() + (kSide / 2.0F)});
        }
    }
    return found;
}

TEST(WidgetGallery, TheShapeOfACurveChangesAtItsSelectedKey) {
    const AppRun run{{Use{.report = {}, .text = "Stepped", .typed = {}, .key = {}},
                      [](AppRun& app) {
                          EXPECT_TRUE(app.shows("Select a key of the curve first"));
                          const std::vector<Point> keys = curveKeys(app);
                          ASSERT_EQ(keys.size(), 4U);
                          app.clickAt(keys.at(2));
                      },
                      Use{.report = {}, .text = "Stepped", .typed = {}, .key = {}},
                      Use{.report = "Key 3 is Stepped", .text = {}, .typed = {}, .key = {}}}};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.next, 4U);
}

TEST(WidgetGallery, TheInspectorShowsAWidgetThatIsPickedWithoutPressingIt) {
    const auto close = [](AppRun& app) {
        EXPECT_TRUE(app.shows("button \"Plain\"")) << "in the tree and the details";
        EXPECT_TRUE(app.shows("F12 shows how it is made")) << "no click was reported";
        app.press(Key::F12);
    };
    const AppRun run{{Use{.report = {}, .text = {}, .typed = {}, .key = Key::F12},
                      Use{.report = {}, .text = "Pick", .typed = {}, .key = {}},
                      Use{.report = {}, .text = "Plain", .typed = {}, .key = {}}, close}};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(run.next, 4U);
    EXPECT_FALSE(run.shows("Pick"));
}

TEST(WidgetGallery, ANotificationComesUpAndItsActionClosesIt) {
    expectRuns({{.report = {}, .text = "Warning", .typed = {}, .key = {}},
                {.report = "Look at the corner", .text = "Keep their size", .typed = {}, .key = {}},
                {.report = "The size is kept", .text = {}, .typed = {}, .key = {}}});
}

TEST(WidgetGallery, TheTableIsSortedByItsTitlesAndItsRowsAreSelected) {
    expectRuns({{.report = {}, .text = "Size", .typed = {}, .key = {}},
                {.report = {}, .text = "1 kB", .typed = {}, .key = {}},
                {.report = "1 of 100000 assets selected", .text = {}, .typed = {}, .key = {}}});
}

} // namespace
