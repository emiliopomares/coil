// material_editor: the whole app on fakes, driven by the pointer.
#include "export_image.hpp"
#include "image_library.hpp"
#include "material_editor_app.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_desktop.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/render/text.hpp>
#include <coil/tasks/testing/manual_task_scheduler.hpp>
#include <coil/tasks/ui_task_queue.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Expected;
using coil::foundation::Point;
using coil::platform::Key;
using coil::platform::KeyModifiers;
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

    /// `menusInWindow`: as on a platform without a menu bar.
    explicit AppRun(std::vector<Step> script, bool menusInWindow = false)
        : steps(std::move(script))
        , hasMenuBar(!menusInWindow)
        , result(run()) {}

    int run() {
        windows.setWaitHook([this] { onWait(); });
        return material_editor::runMaterialEditor(
            material_editor::AppServices{
                .windows = &windows,
                .input = &windows,
                .shaper = &engine,
                .font = engine.addFont({}),
                .clock = &clock,
                .log = &log,
                .loadImage = fakeLoad,
                .files = {.read = [this](const std::string& path) -> Expected<std::string> {
                              if (!disk.contains(path)) {
                                  return coil::foundation::makeUnexpected(
                                      coil::foundation::ErrorCode::NotFound, "no file");
                              }
                              return disk.at(path);
                          },
                          .write = [this](const std::string& path,
                                          const std::string& text) -> Expected<void> {
                              disk[path] = text;
                              return {};
                          },
                          .writeImage = [this](const std::string& path,
                                               const coil::Image& image) -> Expected<void> {
                              if (path.starts_with("/full/")) {
                                  return coil::foundation::makeUnexpected(
                                      coil::foundation::ErrorCode::Unavailable, "disk full");
                              }
                              pictures[path] = image;
                              return {};
                          }},
                .ui = &ui,
                .background = &background,
                .assets = "/assets",
                .dialogs = &dialogs,
                .menuBar = hasMenuBar ? &menuBar : nullptr},
            renderer);
    }

    void onWait() {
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
            close();
            return;
        }
        steps.at(next++)(*this, seen);
    }

    /// Closes the window, without saving.
    void close() {
        if (!std::exchange(closing, true)) {
            last = seen;
        }
        if (seen.shows("Don't save")) {
            click(seen.at("Don't save"));
        } else {
            EXPECT_TRUE(windows.requestClose(window).has_value());
        }
    }

    void inject(const RawInputEvent& event) { EXPECT_TRUE(windows.injectInput(event).has_value()); }

    void click(Point at, PointerButton button = PointerButton::Primary) {
        inject(coil::platform::PointerPressed{
            .window = window, .pointer = kMouse, .button = button, .position = at});
        inject(coil::platform::PointerReleased{
            .window = window, .pointer = kMouse, .button = button, .position = at});
    }

    void press(Key key, KeyModifiers modifiers = {}) {
        inject(coil::platform::KeyPressed{
            .window = window, .key = key, .modifiers = modifiers, .repeat = false});
    }

    void choose(std::string_view menu, std::string_view entry) {
        EXPECT_TRUE(menuBar.choose(menu, entry).has_value()) << entry;
    }

    void answer(std::vector<std::string> paths) {
        EXPECT_TRUE(dialogs.answer(std::move(paths)).has_value());
    }

    [[nodiscard]] bool logged(const std::string& line) const {
        return log.str().contains(line + "\n");
    }

    std::vector<Step> steps;
    bool hasMenuBar;
    coil::platform::testing::FakeClock clock;
    coil::platform::testing::FakeWindowSystem windows{clock};
    coil::render::testing::RecordingRenderBackend renderer;
    coil::render::testing::FakeTextEngine engine;
    coil::platform::testing::FakeFileDialogs dialogs;
    coil::platform::testing::FakeMenuBar menuBar;
    std::map<std::string, std::string> disk;     ///< Files by path.
    std::map<std::string, coil::Image> pictures; ///< Exported, by path.
    coil::tasks::UiTaskQueue ui{[this] { windows.wake(); }};
    coil::tasks::testing::ManualTaskScheduler background;
    std::ostringstream log;
    std::size_t next = 0;
    bool closing = false;
    Seen last; ///< The frame after the last step.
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
        EXPECT_TRUE(run.last.shows(text)) << text;
    }
    EXPECT_EQ(run.last.previews.size(), 8U);
    EXPECT_TRUE(run.logged("loaded: bricks.png (2 x 2)")) << run.log.str();
    EXPECT_TRUE(run.last.shows("8 nodes, 0 selected    71%")) << "framed to fit the window";
}

TEST(MaterialEditorApp, ARightClickOffersNodesAndAddsTheChosenOneThere) {
    const AppRun run{
        {[](AppRun& app, const Seen&) { app.click({.x = 300, .y = 60}, PointerButton::Secondary); },
         [](AppRun& app, const Seen& seen) { app.click(seen.at("Checker")); }, look}};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.logged("added: Checker #9")) << run.log.str();
    EXPECT_TRUE(run.last.shows("Squares"));
    EXPECT_FALSE(run.last.shows("Coordinates")) << "the menu closed";
    EXPECT_EQ(run.last.previews.size(), 9U);
}

/// Clicks on `text` in the one popup window, whose target is the second one made.
void chooseInPopup(AppRun& app, const std::string& text) {
    const std::vector<WindowId> open = app.windows.windows();
    ASSERT_EQ(open.size(), 2U);
    const Expected<std::vector<DrawList>> frames =
        app.renderer.frames(coil::render::RenderTargetId{.value = 2});
    ASSERT_TRUE(frames.has_value() && !frames->empty());
    const Seen menu = seenIn(frames->back());
    ASSERT_TRUE(menu.shows(text));
    app.inject(coil::platform::PointerPressed{
        .window = open.back(), .pointer = kMouse, .position = menu.at(text)});
    app.inject(coil::platform::PointerReleased{
        .window = open.back(), .pointer = kMouse, .position = menu.at(text)});
}

TEST(MaterialEditorApp, AMenuThatWouldCrossTheWindowsEdgeGoesPastItInAPopupWindow) {
    const AppRun run{{[](AppRun& app, const Seen&) {
                          app.click({.x = 1340, .y = 300}, PointerButton::Secondary);
                      },
                      [](AppRun& app, const Seen& seen) {
                          EXPECT_FALSE(seen.shows("Checker")) << "not in the window";
                          chooseInPopup(app, "Checker");
                      },
                      [](AppRun& app, const Seen&) {
                          EXPECT_EQ(app.windows.windows().size(), 1U)
                              << "the menu and its window are gone";
                      }}};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.logged("added: Checker #9")) << run.log.str();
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
    EXPECT_EQ(run.last.previews.size(), 8U);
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
    EXPECT_TRUE(run.last.shows("brick_red.png"));
    EXPECT_TRUE(run.last.shows("brick_old.PNG"));
    EXPECT_EQ(run.last.previews.size(), 10U);
    EXPECT_TRUE(run.last.shows("10 nodes, 2 selected    71%"));
}

TEST(MaterialEditorApp, DroppedFilesThatCannotBeShownAreExplained) {
    const AppRun run{{drop({"/p/lost.png", "/p/notes.txt"}), look}};
    EXPECT_TRUE(run.logged("not loaded: notes.txt is not a PNG picture")) << run.log.str();
    EXPECT_TRUE(run.log.str().contains("not loaded: lost.png: NotFound")) << run.log.str();
    EXPECT_EQ(run.last.previews.size(), 8U);
}

constexpr KeyModifiers kShift{.shift = true};

/// The title of the window in which `app` runs.
std::string titleOf(const AppRun& app) {
    return app.windows.title(app.window).value_or("no window");
}

/// Steps that do one thing.
AppRun::Step press(Key key, KeyModifiers modifiers = {}) {
    return [key, modifiers](AppRun& app, const Seen&) { app.press(key, modifiers); };
}

AppRun::Step clickOn(std::string text) {
    return [text = std::move(text)](AppRun& app, const Seen& seen) { app.click(seen.at(text)); };
}

AppRun::Step choose(std::string menu, std::string entry) {
    return [menu = std::move(menu), entry = std::move(entry)](AppRun& app, const Seen&) {
        app.choose(menu, entry);
    };
}

AppRun::Step answer(std::vector<std::string> paths) {
    return [paths = std::move(paths)](AppRun& app, const Seen&) { app.answer(paths); };
}

/// Adds the window's title to `titles`.
AppRun::Step noteTitle(std::vector<std::string>& titles) {
    return [&titles](AppRun& app, const Seen&) { titles.push_back(titleOf(app)); };
}

TEST(MaterialEditorApp, SavesUnderAChosenNameAndOpensAgain) {
    std::vector<std::string> titles;
    const AppRun run{{noteTitle(titles), press(Key::S, coil::platform::commandModifier()),
                      answer({"/work/wall"}), noteTitle(titles), choose("Edit", "Select All"),
                      press(Key::Backspace), noteTitle(titles), choose("File", "Open..."),
                      clickOn("Don't save"), answer({"/work/wall.coilmat"}), look}};
    EXPECT_EQ(titles, (std::vector<std::string>{
                          "Untitled - Coil material editor", "wall.coilmat - Coil material editor",
                          "wall.coilmat (not saved) - Coil material editor"}));
    EXPECT_TRUE(run.logged("saved: wall.coilmat")) << run.log.str();
    EXPECT_TRUE(run.logged("opened: wall.coilmat")) << run.log.str();
    EXPECT_EQ(run.last.previews.size(), 8U) << "all there again";
    EXPECT_EQ(run.result, 0);
}

/// Whether Save can be chosen, and whether the question about unsaved changes is open.
struct SaveState {
    bool canSave = false;
    bool asks = false;

    friend bool operator==(const SaveState&, const SaveState&) = default;
};

/// Adds the state to `states`.
AppRun::Step noteSave(std::vector<SaveState>& states) {
    return [&states](AppRun& app, const Seen& seen) {
        const auto* const entry = app.menuBar.find("File", "Save");
        states.push_back({.canSave = entry != nullptr && entry->enabled,
                          .asks = seen.shows("Save the changes to Untitled?")});
    };
}

TEST(MaterialEditorApp, ClosingWithChangesAsksFirst) {
    std::vector<SaveState> states;
    const AppRun run{{clickOn("Noise"), noteSave(states), press(Key::Delete),
                      choose("File", "Close"), noteSave(states), press(Key::Escape),
                      noteSave(states), choose("File", "Close"), press(Key::Enter),
                      answer({"/work/wall.coilmat"})}};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(states, (std::vector<SaveState>{{.canSave = true, .asks = false},
                                              {.canSave = false, .asks = true},
                                              {.canSave = true, .asks = false}}));
    EXPECT_TRUE(run.disk.contains("/work/wall.coilmat")) << "Enter chose Save, and that closed it";
    EXPECT_FALSE(run.closing);
}

/// What two entries of the menu bar and the canvas show.
struct MenuState {
    bool canUndo = false;
    bool previewsChecked = false;
    bool showsPreviews = false;

    friend bool operator==(const MenuState&, const MenuState&) = default;
};

/// Adds the state to `states`.
AppRun::Step noteMenus(std::vector<MenuState>& states) {
    return [&states](AppRun& app, const Seen& seen) {
        const auto* const undo = app.menuBar.find("Edit", "Undo");
        const auto* const previews = app.menuBar.find("Window", "Previews");
        states.push_back({.canUndo = undo != nullptr && undo->enabled,
                          .previewsChecked = previews != nullptr && previews->checked,
                          .showsPreviews = !seen.previews.empty()});
    };
}

TEST(MaterialEditorApp, TheMenusFollowTheEditorsState) {
    std::vector<MenuState> states;
    // Shift+A opens the menu of nodes, which has the keyboard: its first entry is an image.
    const AppRun run{{noteMenus(states), choose("Window", "Previews"), noteMenus(states),
                      press(Key::A, kShift), press(Key::Down), press(Key::Enter), noteMenus(states),
                      press(Key::Z, coil::platform::commandModifier()), look}};
    EXPECT_EQ(states, (std::vector<MenuState>{
                          {.canUndo = false, .previewsChecked = true, .showsPreviews = true},
                          {.canUndo = false, .previewsChecked = false, .showsPreviews = false},
                          {.canUndo = true, .previewsChecked = false, .showsPreviews = false}}));
    EXPECT_TRUE(run.logged("added: Image #9")) << run.log.str();
    EXPECT_TRUE(run.logged("undone: Add node")) << run.log.str();
    EXPECT_EQ(run.result, 0);
}

/// What the status bar says of the nodes, e.g. "8 nodes, 2 selected".
std::string nodeCount(const Seen& seen) {
    const auto found = std::ranges::find_if(
        seen.texts, [](const std::string& text) { return text.contains(" nodes, "); });
    return found != seen.texts.end() ? found->substr(0, found->find("    ")) : std::string{};
}

TEST(MaterialEditorApp, WithoutAMenuBarTheMenusAreInTheWindow) {
    const auto isLeftAlone = [](AppRun&, const Seen& seen) {
        EXPECT_FALSE(seen.shows("Duplicate")) << "the menu is closed";
        EXPECT_EQ(nodeCount(seen), "8 nodes, 8 selected");
    };
    const AppRun run{{clickOn("Edit"), clickOn("Select All"), look, isLeftAlone,
                      // From the first menu to the next with the keyboard, and to its last entry.
                      press(Key::F10), press(Key::Right), press(Key::Up), press(Key::Enter), look,
                      clickOn("Edit"), clickOn("Duplicate"), look},
                     true};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(nodeCount(run.last), "16 nodes, 8 selected");
}

/// Expects the widget inspector to be there, and checked in the menu, or neither.
AppRun::Step expectInspector(bool isOpen) {
    return [isOpen](AppRun& app, const Seen& seen) {
        EXPECT_EQ(seen.shows("Pick"), isOpen);
        const auto* const entry = app.menuBar.find("Window", "Widget Inspector");
        EXPECT_EQ(entry != nullptr && entry->checked, isOpen);
    };
}

TEST(MaterialEditorApp, TheWindowMenuOpensTheWidgetInspector) {
    const AppRun run{{expectInspector(false), choose("Window", "Widget Inspector"), look,
                      expectInspector(true), press(Key::F12), look, expectInspector(false)}};
    EXPECT_EQ(run.result, 0);
}

TEST(MaterialEditorApp, AnImageNodesButtonChoosesItsPicture) {
    const AppRun run{{[](AppRun& app, const Seen& seen) { app.click(seen.at("bricks.png")); },
                      [](AppRun& app, const Seen&) {
                          ASSERT_EQ(app.dialogs.open().size(), 1U);
                          EXPECT_EQ(app.dialogs.open().front().desc.types.front().extensions,
                                    std::vector<std::string>{"png"});
                          app.answer({"/p/brick_red.png"});
                      },
                      look}};
    EXPECT_TRUE(run.last.shows("brick_red.png")) << run.log.str();
    EXPECT_FALSE(run.last.shows("bricks.png"));
    EXPECT_EQ(run.last.previews.size(), 8U);
}

TEST(MaterialEditorApp, AFileThatCannotBeReadChangesNothing) {
    const AppRun run{{[](AppRun& app, const Seen&) {
                          app.disk["/work/bad.coilmat"] = "coil-material 1\nnode 1 cheese 0 0\n";
                          app.choose("File", "Open...");
                      },
                      [](AppRun& app, const Seen&) { app.answer({"/work/bad.coilmat"}); },
                      [](AppRun& app, const Seen&) { app.choose("File", "Open..."); },
                      [](AppRun& app, const Seen&) { app.answer({}); }, look}};
    EXPECT_TRUE(run.log.str().contains("not opened: bad.coilmat: InvalidArgument: line 2"))
        << run.log.str();
    EXPECT_EQ(run.last.previews.size(), 8U);
}

/// Does the work that waits in the background.
AppRun::Step work() {
    return [](AppRun& app, const Seen&) { EXPECT_TRUE(app.background.runNext()); };
}

/// Whether Export Image and Cancel Export can be chosen.
struct ExportState {
    bool canExport = false;
    bool canCancel = false;

    friend bool operator==(const ExportState&, const ExportState&) = default;
};

/// Adds the state to `states`.
AppRun::Step noteExport(std::vector<ExportState>& states) {
    return [&states](AppRun& app, const Seen&) {
        const auto* const start = app.menuBar.find("File", "Export Image...");
        const auto* const cancel = app.menuBar.find("File", "Cancel Export");
        states.push_back({.canExport = start != nullptr && start->enabled,
                          .canCancel = cancel != nullptr && cancel->enabled});
    };
}

TEST(MaterialEditorApp, ExportsTheMaterialInTheBackground) {
    std::vector<ExportState> states;
    const AppRun run{{noteExport(states), choose("File", "Export Image..."), answer({"/work/wall"}),
                      noteExport(states), work(), noteExport(states)}};
    EXPECT_EQ(run.result, 0);
    EXPECT_EQ(states, (std::vector<ExportState>{{.canExport = true, .canCancel = false},
                                                {.canExport = false, .canCancel = true},
                                                {.canExport = true, .canCancel = false}}));
    ASSERT_TRUE(run.pictures.contains("/work/wall.png"));
    EXPECT_EQ(run.pictures.at("/work/wall.png").width(), material_editor::kExportSide);
    EXPECT_TRUE(run.logged("exporting: wall.png")) << run.log.str();
    EXPECT_TRUE(run.logged("exported: wall.png (2048 x 2048)")) << run.log.str();
}

TEST(MaterialEditorApp, AnExportCanBeCancelled) {
    const AppRun run{{choose("File", "Export Image..."), answer({"/work/wall.png"}),
                      choose("File", "Cancel Export"), work(), look}};
    EXPECT_TRUE(run.pictures.empty());
    EXPECT_TRUE(run.logged("not exported: wall.png: cancelled")) << run.log.str();
}

TEST(MaterialEditorApp, AnExportThatCannotBeWrittenIsExplained) {
    const AppRun run{{choose("File", "Export Image..."), answer({"/full/wall.png"}), work(), look}};
    EXPECT_TRUE(run.logged("not exported: wall.png: Unavailable: disk full")) << run.log.str();
}

TEST(MaterialEditorApp, ClosingDuringAnExportDropsIt) {
    const AppRun run{{choose("File", "Export Image..."), answer({"/work/wall.png"})}};
    EXPECT_EQ(run.result, 0);
    EXPECT_TRUE(run.pictures.empty());
}

} // namespace
