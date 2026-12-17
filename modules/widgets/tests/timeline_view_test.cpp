// TimelineView: its ruler and playhead, and dragging clips where the application lets them go.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/timeline_view.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Point;
using coil::foundation::Size;
using coil::widgets::TimelineClip;
using coil::widgets::TimelineClipId;
using coil::widgets::TimelineStyle;
using coil::widgets::TimelineTrack;
using coil::widgets::TimelineView;

constexpr coil::platform::WindowId kWindow{.value = 1};
constexpr coil::platform::PointerId kMouse{.value = 1};

/// An application's timeline: two lanes, the second of which takes no clips.
class Editor final : public TimelineView {
public:
    Editor(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
           TimelineStyle style)
        : TimelineView(context, shaper, style, 60.0) {
        setTracks(model);
    }

    std::vector<TimelineTrack> model{
        {.name = "One",
         .clips = {{.id = 1, .start = 1.0, .length = 2.0, .label = "first"},
                   {.id = 2, .start = 5.0, .length = 2.0, .label = "second"}}},
        {.name = "Two", .clips = {}}};
    std::vector<std::string> heard;

protected:
    [[nodiscard]] bool moveClip(TimelineClipId id, std::size_t track, double start) override {
        heard.push_back(std::format("move {} to {:.2f} on {}", id, start, track));
        if (track != 0) {
            return false;
        }
        for (TimelineClip& clip : model.at(0).clips) {
            clip.start = clip.id == id ? start : clip.start;
        }
        setTracks(model);
        return true;
    }

    void clipMoved(TimelineClipId id) override { heard.push_back(std::format("moved {}", id)); }

    void playheadMoved() override { heard.push_back(std::format("at {:.2f}", playhead())); }

    void selectionChanged() override { heard.emplace_back("selection"); }
};

class Box final : public coil::core::Widget {
public:
    explicit Box(coil::core::UiContext& ui)
        : Widget(ui) {}
};

using Lines = std::vector<std::string>;

/// 100 DIPs a second, names 50 wide: in 650 DIPs, 6 seconds show.
struct Harness {
    Harness() {
        TimelineStyle style;
        style.text = {.font = engine.addFont({}), .size = 10.0F};
        style.headerWidth = 50.0F;
        style.pixelsPerSecond = 100.0F;
        view = &root.addChild(std::make_unique<Editor>(context, engine, style));
        layOut(650.0F);
    }

    void layOut(float width) {
        EXPECT_TRUE(coil::layout::layoutRoot(root, Size{.width = width, .height = 200.0F}));
    }

    void drag(Point from, Point to) {
        static_cast<void>(
            router.route(coil::core::PointerDown{.window = kWindow,
                                                 .pointer = kMouse,
                                                 .button = coil::platform::PointerButton::Primary,
                                                 .position = from}));
        static_cast<void>(router.route(
            coil::core::PointerMove{.window = kWindow, .pointer = kMouse, .position = to}));
        static_cast<void>(
            router.route(coil::core::PointerUp{.window = kWindow,
                                               .pointer = kMouse,
                                               .button = coil::platform::PointerButton::Primary,
                                               .position = to}));
    }

    /// A point in the middle of lane `track`, at `seconds`.
    [[nodiscard]] Point at(double seconds, std::size_t track = 0) const {
        return {.x = view->xOf(seconds), .y = view->laneBounds(track).top() + 20.0F};
    }

    [[nodiscard]] Lines takeHeard() const { return std::exchange(view->heard, {}); }

    [[nodiscard]] Lines texts() const {
        coil::render::DrawList list;
        root.paintTree(list);
        Lines found;
        for (const auto& command : list.commands()) {
            if (const auto* run = std::get_if<coil::render::DrawGlyphRun>(&command)) {
                std::string text;
                for (const auto& glyph : run->run.glyphs) {
                    text.push_back(static_cast<char>(glyph.glyph.value));
                }
                found.push_back(std::move(text));
            }
        }
        return found;
    }

    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    Box root{context};
    Editor* view = nullptr;
    coil::core::IntentRouter router{context, root.handle()};
};

TEST(TimelineView, ScrubbingStaysOnFramesWithinTheDuration) {
    Harness h;
    h.view->setFramesPerSecond(10.0);
    const float ruler = h.view->rulerBounds().top() + 5.0F;
    h.drag({.x = h.view->xOf(2.04), .y = ruler}, {.x = h.view->xOf(3.97), .y = 190.0F});
    EXPECT_EQ(h.takeHeard(), (Lines{"at 2.00", "at 4.00"}));
    h.drag({.x = h.view->xOf(1.0), .y = ruler}, {.x = -500.0F, .y = ruler});
    EXPECT_EQ(h.takeHeard(), (Lines{"at 1.00", "at 0.00"}));
    h.view->setPlayhead(99.0);
    EXPECT_EQ(h.view->playhead(), 60.0);
    h.view->setDuration(30.0);
    EXPECT_EQ(h.view->playhead(), 30.0);
    EXPECT_EQ(h.takeHeard(), Lines{}) << "only what the user does is told";
}

TEST(TimelineView, AClipIsDraggedByWhereItWasGrabbedAndFallsBackToItsLane) {
    Harness h;
    h.drag(h.at(1.5), h.at(2.0));
    EXPECT_EQ(h.takeHeard(), (Lines{"selection", "move 1 to 1.50 on 0", "moved 1"}));
    EXPECT_EQ(h.view->selected(), 1U);
    h.drag(h.at(2.0), h.at(3.0, 1));
    const Lines heard = h.takeHeard();
    ASSERT_GE(heard.size(), 2U);
    EXPECT_EQ(heard.at(0), "move 1 to 2.50 on 1");
    EXPECT_EQ(heard.at(1), "move 1 to 2.50 on 0") << "refused there, so along its own lane";
    EXPECT_EQ(heard.back(), "moved 1");
    EXPECT_EQ(h.view->tracks().at(0).clips.at(0).start, 2.5);
}

TEST(TimelineView, AClickSelectsAndMovesNothing) {
    Harness h;
    h.drag(h.at(1.5), h.at(1.5));
    EXPECT_EQ(h.takeHeard(), Lines{"selection"});
    h.drag(h.at(1.5), h.at(1.5));
    EXPECT_EQ(h.takeHeard(), Lines{}) << "it is selected already";
    h.drag(h.at(4.0), h.at(4.0));
    EXPECT_EQ(h.view->selected(), std::nullopt);
    h.view->select(2);
    h.view->model.at(0).clips.pop_back();
    h.view->setTracks(h.view->model);
    EXPECT_EQ(h.view->selected(), std::nullopt) << "what is gone is not selected";
    EXPECT_EQ(h.takeHeard(), (Lines{"selection", "selection"}));
}

TEST(TimelineView, ShowsAndLabelsWhatIsInView) {
    const Harness h;
    EXPECT_EQ(h.texts(), (Lines{"0:00", "0:01", "0:02", "0:03", "0:04", "0:05", "0:06", "first",
                                "second", "One", "Two"}));
    h.view->setScrollOffset(5000.0F);
    const Lines later = h.texts();
    EXPECT_EQ(later.back(), "Two");
    EXPECT_EQ(std::ranges::count(later, std::string{"first"}), 0);
    EXPECT_EQ(std::ranges::count(later, std::string{"0:51"}), 1);
}

TEST(TimelineView, ScrollsNoFurtherThanItsEndAlsoWhenItGrows) {
    Harness h;
    h.view->setScrollOffset(1.0E6F);
    EXPECT_FLOAT_EQ(h.view->scrollOffset(), 6000.0F + 48.0F - 600.0F);
    h.layOut(1050.0F);
    EXPECT_FLOAT_EQ(h.view->scrollOffset(), 6000.0F + 48.0F - 1000.0F);
    h.view->setScrollOffset(-5.0F);
    EXPECT_EQ(h.view->scrollOffset(), 0.0F);
}

} // namespace
