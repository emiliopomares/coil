// material_editor: the whole app on fakes, driven by the pointer.
#include "image_library.hpp"
#include "material_editor_app.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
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
#include <functional>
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
using coil::platform::RawInputEvent;
using coil::platform::WindowId;
using coil::render::DrawList;
using coil::render::DrawSurface;

constexpr coil::platform::PointerId kMouse{.value = 1};
constexpr coil::render::RenderTargetId kTarget{.value = 1};
constexpr int kMaxWaits = 60;

/// The newest frame: its texts, where each starts, and the previews it shows.
struct Seen {
    std::vector<std::string> texts;
    std::vector<Point> origins;
    std::vector<DrawSurface> previews;

    [[nodiscard]] bool shows(const std::string& text) const {
        return std::ranges::contains(texts, text);
    }

    /// A point just inside the start of `text`'s first or last occurrence, or outside the window.
    [[nodiscard]] Point at(const std::string& text, bool last = false) const {
        Point found{.x = -1000, .y = -1000};
        for (std::size_t i = 0; i < texts.size(); ++i) {
            if (texts.at(i) == text) {
                found = {.x = origins.at(i).x + 2.0F, .y = origins.at(i).y - 3.0F};
                if (!last) {
                    break;
                }
            }
        }
        return found;
    }
};

Seen seenIn(const DrawList& frame) {
    Seen seen;
    for (const auto& command : frame.commands()) {
        if (const auto* run = std::get_if<coil::render::DrawGlyphRun>(&command)) {
            std::string text;
            for (const auto& glyph : run->run.glyphs) {
                text.push_back(static_cast<char>(glyph.glyph.value));
            }
            seen.texts.push_back(std::move(text));
            seen.origins.push_back(run->origin);
        } else if (const auto* surface = std::get_if<DrawSurface>(&command)) {
            seen.previews.push_back(*surface);
        }
    }
    return seen;
}

/// A 2 x 2 picture of one colour; only files named brick*.png exist.
Expected<coil::Image> fakeLoad(const std::string& path) {
    if (!material_editor::fileNameOf(path).starts_with("brick")) {
        return coil::foundation::makeUnexpected(coil::foundation::ErrorCode::NotFound, "no file");
    }
    coil::Image image{2, 2};
    std::ranges::fill(image.pixels(), coil::Pixel{.r = 200, .g = 80, .b = 40, .a = 255});
    return image;
}

/// Runs the editor on fakes: the next of `steps` gets the newest frame and may inject input. Input
/// is handled before one wait and shows in the frame drawn after it, so steps run at every second
/// wait. The window closes after the last.
struct AppRun {
    using Step = std::function<void(AppRun&, const Seen&)>;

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
            steps.at(next++)(*this, seen);
        });
        return material_editor::runMaterialEditor(
            material_editor::AppServices{.windows = &windows,
                                         .input = &windows,
                                         .shaper = &engine,
                                         .font = engine.addFont({}),
                                         .clock = &clock,
                                         .log = &log,
                                         .loadImage = fakeLoad,
                                         .assets = "/assets"},
            renderer);
    }

    void inject(const RawInputEvent& event) { EXPECT_TRUE(windows.injectInput(event).has_value()); }

    void click(Point at, PointerButton button = PointerButton::Primary) {
        inject(coil::platform::PointerPressed{
            .window = window, .pointer = kMouse, .button = button, .position = at});
        inject(coil::platform::PointerReleased{
            .window = window, .pointer = kMouse, .button = button, .position = at});
    }

    [[nodiscard]] bool logged(const std::string& line) const {
        return log.str().contains(line + "\n");
    }

    std::vector<Step> steps;
    coil::platform::testing::FakeClock clock;
    coil::platform::testing::FakeWindowSystem windows{clock};
    coil::render::testing::RecordingRenderBackend renderer;
    coil::render::testing::FakeTextEngine engine;
    std::ostringstream log;
    std::size_t next = 0;
    int waits = 0;
    WindowId window;
    Seen seen;
    int result;
};

/// A step that only lets a frame pass.
void look(AppRun& /*app*/, const Seen& /*seen*/) {}

TEST(MaterialEditorApp, TheSampleOpensFramedWithAPreviewInEveryNode) {
    const AppRun run{{look}};
    EXPECT_EQ(run.result, 0);
    for (const char* text : {"Material", "Mix", "Noise", "Levels", "Tile & offset", "bricks.png",
                             "Base color", "Roughness"}) {
        EXPECT_TRUE(run.seen.shows(text)) << text;
    }
    EXPECT_EQ(run.seen.previews.size(), 8U);
    EXPECT_TRUE(run.logged("loaded: bricks.png (2 x 2)")) << run.log.str();
    EXPECT_TRUE(run.seen.shows("8 nodes, 0 selected    74%")) << "framed to fit the window";
}

TEST(MaterialEditorApp, ARightClickOffersNodesAndAddsTheChosenOneThere) {
    const AppRun run{
        {[](AppRun& app, const Seen&) { app.click({.x = 300, .y = 60}, PointerButton::Secondary); },
         [](AppRun& app, const Seen& seen) { app.click(seen.at("Checker")); }, look}};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.logged("added: Checker #9")) << run.log.str();
    EXPECT_TRUE(run.seen.shows("Squares"));
    EXPECT_FALSE(run.seen.shows("Coordinates")) << "the menu closed";
    EXPECT_EQ(run.seen.previews.size(), 9U);
}

TEST(MaterialEditorApp, ANodesMenuDuplicatesAndDeletesIt) {
    std::size_t doubled = 0;
    const AppRun run{{[](AppRun& app, const Seen& seen) {
                          app.click(seen.at("Noise"), PointerButton::Secondary);
                      },
                      [](AppRun& app, const Seen& seen) { app.click(seen.at("Duplicate")); },
                      [&doubled](AppRun& app, const Seen& seen) {
                          doubled = seen.previews.size();
                          app.click(seen.at("Noise", true), PointerButton::Secondary);
                      },
                      [](AppRun& app, const Seen& seen) { app.click(seen.at("Delete")); }, look}};
    EXPECT_EQ(doubled, 9U);
    EXPECT_EQ(run.seen.previews.size(), 8U);
    EXPECT_TRUE(run.logged("deleted: 1 node")) << run.log.str();
}

/// Drops `paths` on an empty part of the canvas.
AppRun::Step drop(std::vector<std::string> paths) {
    return [paths = std::move(paths)](AppRun& app, const Seen&) {
        app.inject(coil::platform::FilesDropped{
            .window = app.window, .position = {.x = 250, .y = 90}, .paths = paths});
    };
}

TEST(MaterialEditorApp, DroppedPngsBecomeImageNodes) {
    const AppRun run{{drop({"/p/brick_red.png", "/p/brick_old.PNG"}), look}};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.seen.shows("brick_red.png"));
    EXPECT_TRUE(run.seen.shows("brick_old.PNG"));
    EXPECT_EQ(run.seen.previews.size(), 10U);
    EXPECT_TRUE(run.seen.shows("10 nodes, 2 selected    74%"));
}

TEST(MaterialEditorApp, DroppedFilesThatCannotBeShownAreExplained) {
    const AppRun run{{drop({"/p/lost.png", "/p/notes.txt"}), look}};
    EXPECT_TRUE(run.logged("not loaded: notes.txt is not a PNG picture")) << run.log.str();
    EXPECT_TRUE(run.log.str().contains("not loaded: lost.png: NotFound")) << run.log.str();
    EXPECT_EQ(run.seen.previews.size(), 8U);
}

} // namespace
