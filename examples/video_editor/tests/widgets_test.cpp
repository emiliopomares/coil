// video_editor's widgets, driven through an IntentRouter on a laid-out tree.
#include "color_grade.hpp"
#include "footage.hpp"
#include "grade_slider.hpp"
#include "histogram_view.hpp"
#include "media.hpp"
#include "preview_view.hpp"
#include "theme.hpp"
#include "timeline.hpp"
#include "timeline_view.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/path.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>
#include <coil/widgets/timeline_view.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace video_editor {
namespace {

using coil::core::IntentRouter;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;

using coil::foundation::Rect;
using coil::foundation::Size;
using coil::platform::PointerButton;
using coil::render::Color;

constexpr coil::platform::WindowId kWindow{.value = 1};
constexpr coil::platform::PointerId kMouse{.value = 1};

class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

Point centre(Rect rect) {
    return Point{.x = rect.left() + (rect.size.width / 2.0F),
                 .y = rect.top() + (rect.size.height / 2.0F)};
}

/// One widget, made by `make`, filling a `size` window; and a router into it.
template <typename W>
struct Harness {
    using Make = std::function<std::unique_ptr<W>(UiContext&, const TextCache&)>;

    Harness(Size size, const Make& make)
        : widget(&root.addChild(make(context, text))) {
        EXPECT_TRUE(coil::layout::layoutRoot(root, size).has_value());
    }

    void press(Point at) {
        static_cast<void>(router.route(coil::core::PointerDown{.window = kWindow,
                                                               .pointer = kMouse,
                                                               .button = PointerButton::Primary,
                                                               .position = at}));
    }

    void move(Point at) {
        static_cast<void>(router.route(
            coil::core::PointerMove{.window = kWindow, .pointer = kMouse, .position = at}));
    }

    void release(Point at) {
        static_cast<void>(router.route(coil::core::PointerUp{.window = kWindow,
                                                             .pointer = kMouse,
                                                             .button = PointerButton::Primary,
                                                             .position = at}));
    }

    void drag(Point from, Point to) {
        press(from);
        move(Point{.x = (from.x + to.x) / 2.0F, .y = (from.y + to.y) / 2.0F});
        move(to);
        release(to);
    }

    void send(const coil::core::Intent& intent) { static_cast<void>(router.route(intent)); }

    void focus() { EXPECT_TRUE(router.setFocus(widget->handle()).has_value()); }

    [[nodiscard]] coil::render::DrawList painted() const {
        coil::render::DrawList list;
        root.paintTree(list);
        return list;
    }

    UiContext context;
    coil::render::testing::FakeTextEngine engine;
    coil::render::FontId font = engine.addFont({});
    TextCache text{engine, font, 10.0F};
    Box root{context};
    IntentRouter router{context, root.handle()};
    W* widget;
};

/// Writes `pixel` at column `x` of a one-row `image`.
void put(coil::Image& image, std::size_t x, coil::Pixel pixel) {
    *std::next(image.pixels().begin(), static_cast<std::ptrdiff_t>(x)) = pixel;
}

/// Point `index` of `path`.
Point pointAt(const coil::render::Path& path, std::size_t index) {
    return *std::next(path.points().begin(), static_cast<std::ptrdiff_t>(index));
}

std::size_t meshesIn(const coil::render::DrawList& list) {
    std::size_t count = 0;
    for (const coil::render::DrawCommand& command : list.commands()) {
        count += std::holds_alternative<coil::render::FillMesh>(command) ? 1 : 0;
    }
    return count;
}

Harness<GradeSlider>::Make slider(GradeChannel channel) {
    return [channel](UiContext& context, const TextCache& text) {
        return std::make_unique<GradeSlider>(context, text, channel);
    };
}

// ---- GradeSlider --------------------------------------------------------------------------

TEST(GradeSlider, APressMovesTheThumbThereAndADragFollows) {
    Harness<GradeSlider> h{Size{.width = 216, .height = 40}, slider(GradeChannel::Hue)};
    std::vector<float> changes;
    h.widget->setOnChanged([&changes](float value) { changes.push_back(value); });
    const Rect track = h.widget->trackBounds();
    ASSERT_FLOAT_EQ(track.size.width, 200.0F) << "the thumb's radius kept on each side";
    h.press({.x = track.left() + 150.0F, .y = track.top()}); // three quarters: +90°
    EXPECT_FLOAT_EQ(h.widget->value(), 90.0F);
    h.move({.x = track.left() + 25.0F, .y = 200.0F}); // off the slider: still dragging
    EXPECT_FLOAT_EQ(h.widget->value(), -135.0F);
    h.release({.x = track.left() + 25.0F, .y = 200.0F});
    h.move({.x = track.right(), .y = track.top()});
    EXPECT_FLOAT_EQ(h.widget->value(), -135.0F) << "released: no longer dragging";
    EXPECT_EQ(changes, (std::vector<float>{90.0F, -135.0F}));
    EXPECT_EQ(h.widget->valueText(), "-135°");
}

TEST(GradeSlider, KeysStepAndActivateResets) {
    Harness<GradeSlider> h{Size{.width = 216, .height = 40}, slider(GradeChannel::Saturation)};
    std::vector<float> changes;
    h.widget->setOnChanged([&changes](float value) { changes.push_back(value); });
    h.focus();
    using coil::core::NavigationDirection;
    h.send(coil::core::Navigate{.window = kWindow, .direction = NavigationDirection::Right});
    h.send(coil::core::Navigate{.window = kWindow, .direction = NavigationDirection::Right});
    EXPECT_NEAR(h.widget->value(), 0.02F, 1e-6F);
    EXPECT_EQ(h.widget->valueText(), "+2%");
    h.send(coil::core::Activate{.window = kWindow});
    EXPECT_FLOAT_EQ(h.widget->value(), 0.0F);
    EXPECT_EQ(h.widget->valueText(), "0%");
    EXPECT_EQ(changes.size(), 3U);
}

TEST(GradeSlider, SetValueClampsAndDoesNotReport) {
    const Harness<GradeSlider> h{Size{.width = 216, .height = 40},
                                 slider(GradeChannel::Saturation)};
    std::vector<float> changes;
    h.widget->setOnChanged([&changes](float value) { changes.push_back(value); });
    h.widget->setValue(5.0F);
    EXPECT_FLOAT_EQ(h.widget->value(), 1.0F) << "clamped";
    EXPECT_TRUE(changes.empty()) << "setValue does not report";
}

TEST(GradeSlider, IsASliderNamedAfterItsChannelAndPaintsAGradientTrack) {
    const Harness<GradeSlider> h{Size{.width = 216, .height = 40}, slider(GradeChannel::Lightness)};
    h.widget->setValue(-0.5F);
    const coil::core::AutomationInfo info = h.root.automationSnapshot().children.at(0).info;
    EXPECT_EQ(info.role, coil::core::AutomationRole::Slider);
    EXPECT_EQ(info.name, "Lightness");
    EXPECT_EQ(info.value, (coil::core::AutomationValue{-0.5}));
    bool gradientTrack = false;
    for (const coil::render::DrawCommand& command : h.painted().commands()) {
        if (const auto* rounded = std::get_if<coil::render::FillRoundedRect>(&command)) {
            gradientTrack = gradientTrack ||
                            std::holds_alternative<coil::render::LinearGradient>(rounded->paint);
        }
    }
    EXPECT_TRUE(gradientTrack);
    EXPECT_GE(meshesIn(h.painted()), 3U) << "the zero tick, the thumb and its ring";
}

// ---- HistogramView and ModeSwitch ------------------------------------------------------------

TEST(HistogramView, ACurveRunsAlongTheLevelsScaledToThePeak) {
    std::array<std::uint32_t, 256> counts{};
    counts.at(0) = 10;
    counts.at(255) = 5;
    const Rect area{.origin = {.x = 0, .y = 0}, .size = {.width = 255, .height = 100}};
    const coil::render::Path path = HistogramView::curve(counts, 10, area);
    ASSERT_EQ(path.points().size(), 258U) << "the bottom-left, 256 levels, the bottom-right";
    EXPECT_EQ(pointAt(path, 0), (Point{.x = 0, .y = 100}));
    EXPECT_EQ(pointAt(path, 1), (Point{.x = 0, .y = 0})) << "the peak reaches the top";
    EXPECT_EQ(pointAt(path, 2), (Point{.x = 1, .y = 100}));
    EXPECT_EQ(pointAt(path, 256), (Point{.x = 255, .y = 50}));
    EXPECT_EQ(path.verbs().back(), coil::render::PathVerb::Close);
}

TEST(HistogramView, CompoundDrawsOneCurveAndRgbThree) {
    const Harness<HistogramView> h{Size{.width = 300, .height = 150},
                                   [](UiContext& context, const TextCache& /*text*/) {
                                       return std::make_unique<HistogramView>(context);
                                   }};
    const std::size_t empty = meshesIn(h.painted()); // the dashed quarter lines
    coil::Image image{2, 2};
    for (coil::Pixel& pixel : image.pixels()) {
        pixel = coil::Pixel{.r = 200, .g = 100, .b = 30, .a = 255};
    }
    h.widget->setHistogram(histogramOf(image));
    EXPECT_EQ(meshesIn(h.painted()), empty + 2) << "the luma area and its outline";
    h.widget->setMode(HistogramMode::Rgb);
    EXPECT_EQ(meshesIn(h.painted()), empty + 6) << "three areas and three outlines";
}

TEST(ModeSwitch, PressingASegmentChoosesItAndKeysMoveTheChoice) {
    Harness<ModeSwitch> h{Size{.width = 200, .height = 26},
                          [](UiContext& context, const TextCache& text) {
                              return std::make_unique<ModeSwitch>(
                                  context, text, std::vector<std::string>{"Compound", "RGB"});
                          }};
    std::vector<std::size_t> changes;
    h.widget->setOnChanged([&changes](std::size_t index) { changes.push_back(index); });
    h.press(centre(h.widget->segmentBounds(1)));
    EXPECT_EQ(h.widget->selected(), 1U);
    h.press(centre(h.widget->segmentBounds(1)));
    h.focus();
    h.send(coil::core::Navigate{.window = kWindow,
                                .direction = coil::core::NavigationDirection::Left});
    EXPECT_EQ(changes, (std::vector<std::size_t>{1, 0}))
        << "choosing the chosen one reports nothing";
}

// ---- IconButton ---------------------------------------------------------------------------------

TEST(IconButton, ClicksWhenReleasedOnItAndNamesItsAction) {
    Harness<IconButton> h{Size{.width = 36, .height = 36},
                          [](UiContext& context, const TextCache& /*text*/) {
                              return std::make_unique<IconButton>(context, Icon::Play);
                          }};
    int clicks = 0;
    h.widget->setOnClick([&clicks] { ++clicks; });
    h.press({.x = 18, .y = 18});
    h.release({.x = 18, .y = 18});
    h.press({.x = 18, .y = 18});
    h.release({.x = 300, .y = 300}); // released elsewhere: no click
    EXPECT_EQ(clicks, 1);
    h.widget->setIcon(Icon::Pause);
    EXPECT_EQ(h.root.automationSnapshot().children.at(0).info.name, "Pause");
}

// ---- ClipTimeline
// ---------------------------------------------------------------------------------

const float kPixelsPerSecond = coil::widgets::TimelineStyle{}.pixelsPerSecond;
const float kScrollStep = coil::widgets::TimelineStyle{}.scrollStep;

struct TimelineHarness {
    TimelineHarness()
        : timeline(demoTimeline())
        , h(Size{.width = 800, .height = 200}, [this](UiContext& context,
                                                      const TextCache& /*text*/) {
            return std::make_unique<ClipTimeline>(context, engine, font, 10.0F, timeline, media);
        }) {}

    [[nodiscard]] ClipId clip(Footage footage) const {
        for (const Track& track : timeline.tracks()) {
            for (const Clip& each : track.clips) {
                if (each.footage == footage) {
                    return each.id;
                }
            }
        }
        ADD_FAILURE() << "no clip of " << titleOf(footage);
        return ClipId{};
    }

    [[nodiscard]] double startOf(ClipId id) const {
        const auto found = timeline.find(id);
        return found.has_value() ? found->first.start : -1.0;
    }

    [[nodiscard]] std::optional<std::size_t> trackOf(ClipId id) const {
        const auto found = timeline.find(id);
        return found.has_value() ? std::optional{found->second} : std::nullopt;
    }

    [[nodiscard]] Rect bounds(Footage footage) const {
        return h.widget->clipBounds(clip(footage).value).value_or(Rect{});
    }

    Timeline timeline;
    MediaBin media;
    coil::render::testing::FakeTextEngine engine;
    coil::render::FontId font = engine.addFont({});
    Harness<ClipTimeline> h;
};

TEST(ClipTimeline, PressingAndDraggingOnTheRulerScrubs) {
    TimelineHarness t;
    std::vector<double> scrubs;
    t.h.widget->setOnScrub([&scrubs](double seconds) { scrubs.push_back(seconds); });
    const Rect ruler = t.h.widget->rulerBounds();
    t.h.drag({.x = t.h.widget->xOf(2.0), .y = ruler.top() + 5.0F},
             {.x = t.h.widget->xOf(5.5), .y = ruler.top() + 300.0F});
    EXPECT_DOUBLE_EQ(t.h.widget->playhead(), 5.5);
    ASSERT_FALSE(scrubs.empty());
    EXPECT_DOUBLE_EQ(scrubs.front(), 2.0);
    t.h.widget->setPlayhead(99.0);
    EXPECT_DOUBLE_EQ(t.h.widget->playhead(), 24.0) << "clamped to the end";
}

TEST(ClipTimeline, DraggingAClipSelectsItAndMovesItByWholeFrames) {
    TimelineHarness t;
    std::vector<std::optional<ClipId>> selections;
    std::vector<ClipId> moved;
    t.h.widget->setOnSelect(
        [&selections](std::optional<ClipId> clip) { selections.push_back(clip); });
    t.h.widget->setOnClipMoved([&moved](ClipId clip) { moved.push_back(clip); });
    const ClipId neon = t.clip(Footage::Neon); // V2, 9 s to 12 s
    const Point grab = centre(t.bounds(Footage::Neon));
    // 2.51 seconds to the right snaps to 2.5 (75 frames).
    t.h.drag(grab, {.x = grab.x + (2.51F * kPixelsPerSecond), .y = grab.y});
    EXPECT_EQ(t.h.widget->selectedClip(), neon);
    EXPECT_EQ(selections, (std::vector<std::optional<ClipId>>{neon}));
    EXPECT_EQ(moved, std::vector<ClipId>{neon});
    EXPECT_DOUBLE_EQ(t.startOf(neon), 11.5);
}

TEST(ClipTimeline, AClipMovesIntoAnotherLaneOfItsKindOnly) {
    TimelineHarness t;
    const ClipId neon = t.clip(Footage::Neon);
    const Point grab = centre(t.bounds(Footage::Neon));
    // Down onto A1 (audio): it stays on V2.
    const Point audio = centre(t.h.widget->laneBounds(2));
    t.h.drag(grab, {.x = grab.x, .y = audio.y});
    EXPECT_EQ(t.trackOf(neon), 0U);
    // Into V1 where it would overlap Ocean (7-13 s): it stays on V2.
    const Point v1 = centre(t.h.widget->laneBounds(1));
    t.h.drag(grab, {.x = grab.x, .y = v1.y});
    EXPECT_EQ(t.trackOf(neon), 0U);
    // Into V1 after the last clip (21 s on): it goes.
    t.h.drag(grab, {.x = t.h.widget->xOf(22.5), .y = v1.y});
    EXPECT_EQ(t.trackOf(neon), 1U);
    EXPECT_DOUBLE_EQ(t.startOf(neon), 21.0) << "clamped to end - length";
}

TEST(ClipTimeline, PressingAnEmptyLaneClearsTheSelectionAndTheWheelScrolls) {
    TimelineHarness t;
    t.h.widget->select(t.clip(Footage::Ocean).value);
    std::vector<std::optional<ClipId>> selections;
    t.h.widget->setOnSelect(
        [&selections](std::optional<ClipId> clip) { selections.push_back(clip); });
    const Rect v2 = t.h.widget->laneBounds(0);
    t.h.press({.x = t.h.widget->xOf(1.0), .y = centre(v2).y}); // V2 is empty before 9 s
    t.h.release({.x = t.h.widget->xOf(1.0), .y = centre(v2).y});
    EXPECT_EQ(t.h.widget->selectedClip(), std::nullopt);
    EXPECT_EQ(selections, (std::vector<std::optional<ClipId>>{std::nullopt}));
    const float before = t.h.widget->xOf(0.0);
    t.h.send(
        coil::core::Scroll{.window = kWindow, .position = centre(v2), .deltaX = 0, .deltaY = -2});
    EXPECT_FLOAT_EQ(t.h.widget->scrollOffset(), 2.0F * kScrollStep);
    EXPECT_FLOAT_EQ(t.h.widget->xOf(0.0), before - (2.0F * kScrollStep));
    t.h.send(
        coil::core::Scroll{.window = kWindow, .position = centre(v2), .deltaX = 0, .deltaY = 50});
    EXPECT_FLOAT_EQ(t.h.widget->scrollOffset(), 0.0F) << "never before the start";
}

/// One drop the timeline reported.
struct Drop {
    std::vector<std::string> paths;
    std::optional<std::size_t> lane;
    double seconds = 0.0;

    friend bool operator==(const Drop&, const Drop&) = default;
};

TEST(ClipTimeline, DroppedFilesAreReportedWithTheLaneAndTimeUnderThem) {
    TimelineHarness t;
    std::vector<Drop> drops;
    t.h.widget->setOnFilesDropped([&drops](const std::vector<std::string>& paths,
                                           std::optional<std::size_t> lane, double seconds) {
        drops.push_back(Drop{.paths = paths, .lane = lane, .seconds = seconds});
    });
    const auto dropAt = [&t](Point at) {
        t.h.send(coil::core::DropFiles{.window = kWindow, .position = at, .paths = {"a.png"}});
    };
    dropAt({.x = t.h.widget->xOf(3.0), .y = centre(t.h.widget->laneBounds(1)).y});
    dropAt({.x = t.h.widget->xOf(3.0), .y = centre(t.h.widget->rulerBounds()).y});
    dropAt({.x = 0.0F, .y = centre(t.h.widget->laneBounds(2)).y}); // on the lane's header
    EXPECT_EQ(drops,
              (std::vector<Drop>{
                  {{"a.png"}, 1U, 3.0}, {{"a.png"}, std::nullopt, 3.0}, {{"a.png"}, 2U, 0.0}}));
}

/// The texts `list` draws.
std::vector<std::string> textsIn(const coil::render::DrawList& list) {
    std::vector<std::string> texts;
    for (const coil::render::DrawCommand& command : list.commands()) {
        if (const auto* run = std::get_if<coil::render::DrawGlyphRun>(&command)) {
            std::string text;
            for (const auto& glyph : run->run.glyphs) {
                text.push_back(static_cast<char>(glyph.glyph.value));
            }
            texts.push_back(std::move(text));
        }
    }
    return texts;
}

/// Whether `list` fills a rounded rect with a gradient from `from` to `to`.
bool hasGradientBar(const coil::render::DrawList& list, Color from, Color to) {
    return std::ranges::any_of(
        list.commands(), [from, to](const coil::render::DrawCommand& command) {
            const auto* rounded = std::get_if<coil::render::FillRoundedRect>(&command);
            const auto* gradient = rounded != nullptr
                                       ? std::get_if<coil::render::LinearGradient>(&rounded->paint)
                                       : nullptr;
            return gradient != nullptr && gradient->stops.size() == 2 &&
                   gradient->stops.front().color == from && gradient->stops.back().color == to;
        });
}

TEST(ClipTimeline, AStillClipShowsItsPicturesNameAndColours) {
    TimelineHarness t;
    coil::Image picture{2, 1};
    put(picture, 0, coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 255});
    put(picture, 1, coil::Pixel{.r = 0, .g = 0, .b = 255, .a = 255});
    const StillId still = t.media.add("red.png", picture, {.width = 16, .height = 9});
    ASSERT_TRUE(t.timeline.addClip(0, Footage::Still, 0.0, 5.0, still).has_value());
    t.h.widget->refresh();
    const coil::render::DrawList painted = t.h.painted();
    EXPECT_TRUE(std::ranges::contains(textsIn(painted), std::string{"red.png"}));
    EXPECT_TRUE(hasGradientBar(painted, Color{.r = 1, .g = 0, .b = 0, .a = 1},
                               Color{.r = 0, .g = 0, .b = 1, .a = 1}))
        << "red on the left, blue on the right";
}

TEST(ClipTimeline, PaintsClipsWaveformsTheDashedSelectionAndThePlayhead) {
    const TimelineHarness t;
    const std::size_t unselected = meshesIn(t.h.painted());
    t.h.widget->select(t.clip(Footage::Forest).value);
    EXPECT_EQ(meshesIn(t.h.painted()), unselected + 1) << "the dashed outline";
    std::size_t gradients = 0;
    for (const coil::render::DrawCommand& command : t.h.painted().commands()) {
        if (const auto* rounded = std::get_if<coil::render::FillRoundedRect>(&command)) {
            gradients +=
                std::holds_alternative<coil::render::LinearGradient>(rounded->paint) ? 1 : 0;
        }
    }
    EXPECT_EQ(gradients, 6U) << "one per clip";
}

} // namespace
} // namespace video_editor
