// WidgetInspector: the tree of widgets, picking one in the window, and its details.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/theme.hpp>
#include <coil/widgets/widget_inspector.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace {

using coil::core::AutomationInfo;
using coil::core::AutomationRole;
using coil::core::WidgetHandle;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::widgets::Theme;
using coil::widgets::WidgetInspector;

constexpr coil::platform::WindowId kWindow{.value = 1};
constexpr coil::platform::PointerId kMouse{.value = 1};

/// A widget with a place and something to say, which counts the presses it gets.
class Thing final : public coil::core::Widget {
public:
    Thing(coil::core::UiContext& ui, AutomationInfo says)
        : Widget(ui)
        , info(std::move(says)) {}

    AutomationInfo info;
    Rect place{.size = {.width = 800.0F, .height = 600.0F}};
    int presses = 0;

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override {
        presses += std::holds_alternative<coil::core::PointerDown>(event.intent()) ? 1 : 0;
        return coil::core::Reply::handled();
    }

protected:
    [[nodiscard]] Size measureContent(const coil::layout::BoxConstraints& constraints) override {
        static_cast<void>(Widget::measureContent(constraints));
        return constraints.constrain(place.size);
    }

    void arrangeContent(Rect area) override {
        for (std::size_t index = 0; index < childCount(); ++index) {
            const auto* const thing = dynamic_cast<const Thing*>(&childAt(index));
            childAt(index).arrange(thing != nullptr ? thing->place : area);
        }
    }

    [[nodiscard]] AutomationInfo automationInfo() const override { return info; }
};

/// A root with a button at (10, 10), 100 x 20, and the inspector 300 wide at the right of 800.
struct Harness {
    Harness() {
        button = &root.addChild(
            std::make_unique<Thing>(context, AutomationInfo{.role = AutomationRole::Button,
                                                            .name = "Save",
                                                            .description = {},
                                                            .value = 2.5,
                                                            .state = {.checked = true},
                                                            .actions = {"press"}}));
        button->place = {.origin = {.x = 10.0F, .y = 10.0F},
                         .size = {.width = 100.0F, .height = 20.0F}};
        auto style = Theme{.font = engine.addFont({})}.inspectorStyle();
        style.width = 300.0F;
        auto made = WidgetInspector::create(context, engine, style);
        EXPECT_TRUE(made.has_value());
        if (made) {
            inspector = &root.addChild(std::move(*made));
        }
        layOut();
    }

    void layOut() {
        EXPECT_TRUE(coil::layout::layoutRoot(root, Size{.width = 800.0F, .height = 600.0F}));
    }

    /// What an application does between two frames.
    void update() {
        EXPECT_TRUE(inspector->follow().has_value());
        layOut();
    }

    void move(Point at) {
        static_cast<void>(router.route(
            coil::core::PointerMove{.window = kWindow, .pointer = kMouse, .position = at}));
    }

    void press(Point at) {
        static_cast<void>(
            router.route(coil::core::PointerDown{.window = kWindow,
                                                 .pointer = kMouse,
                                                 .button = coil::platform::PointerButton::Primary,
                                                 .position = at}));
        static_cast<void>(
            router.route(coil::core::PointerUp{.window = kWindow,
                                               .pointer = kMouse,
                                               .button = coil::platform::PointerButton::Primary,
                                               .position = at}));
    }

    [[nodiscard]] coil::render::DrawList drawn() const {
        coil::render::DrawList list;
        root.paintTree(list);
        return list;
    }

    /// Where `text` is drawn, or far outside.
    [[nodiscard]] Point at(const std::string& text) const {
        for (const auto& command : drawn().commands()) {
            const auto* const run = std::get_if<coil::render::DrawGlyphRun>(&command);
            std::string found;
            if (run != nullptr) {
                for (const auto& glyph : run->run.glyphs) {
                    found.push_back(static_cast<char>(glyph.glyph.value));
                }
            }
            if (run != nullptr && found == text) {
                return {.x = run->origin.x + 2.0F, .y = run->origin.y - 3.0F};
            }
        }
        return {.x = -1000.0F, .y = -1000.0F};
    }

    [[nodiscard]] bool shows(const std::string& text) const { return at(text).x >= 0.0F; }

    /// Whether the button has the mark over it.
    [[nodiscard]] bool marksButton() const {
        return std::ranges::any_of(drawn().commands(), [this](const auto& command) {
            const auto* const fill = std::get_if<coil::render::FillRect>(&command);
            return fill != nullptr && fill->rect == button->bounds();
        });
    }

    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    Thing root{context, AutomationInfo{.role = AutomationRole::Window, .state = {}, .actions = {}}};
    Thing* button = nullptr;
    WidgetInspector* inspector = nullptr;
    coil::core::IntentRouter router{context, root.handle()};
};

TEST(WidgetInspector, ClosedItShowsNothingAndLetsThePointerThrough) {
    Harness h;
    h.update();
    EXPECT_FALSE(h.shows("window"));
    h.press({.x = 20.0F, .y = 20.0F});
    EXPECT_EQ(h.button->presses, 1);
}

TEST(WidgetInspector, SelectingARowShowsItsDetailsAndMarksItsWidget) {
    Harness h;
    h.inspector->setOpen(true);
    h.update();
    EXPECT_TRUE(h.shows("window"));
    EXPECT_FALSE(h.marksButton());
    h.press(h.at("button \"Save\""));
    EXPECT_EQ(h.inspector->selected(), h.button->handle());
    h.update();
    EXPECT_EQ(h.inspector->details(), "button \"Save\"\nValue: 2.5\nState: enabled, checked\n"
                                      "Actions: press\nPlace: 10.0, 10.0\nSize: 100.0 x 20.0\n"
                                      "Id: window#0/button#0");
    EXPECT_TRUE(h.marksButton());
}

TEST(WidgetInspector, PickingSelectsTheWidgetUnderThePointerWhichDoesNotGetThePress) {
    Harness h;
    h.inspector->startPicking();
    EXPECT_TRUE(h.inspector->isOpen());
    h.update();
    h.move({.x = 20.0F, .y = 20.0F});
    EXPECT_TRUE(h.marksButton());
    h.move({.x = 600.0F, .y = 400.0F});
    EXPECT_FALSE(h.marksButton()) << "over the inspector itself";
    h.press({.x = 20.0F, .y = 20.0F});
    EXPECT_FALSE(h.inspector->isPicking());
    EXPECT_EQ(h.inspector->selected(), h.button->handle());
    EXPECT_EQ(h.button->presses, 0);
}

TEST(WidgetInspector, EscapeGivesUpPicking) {
    Harness h;
    h.inspector->setOpen(true);
    h.update();
    h.press(h.at("Pick"));
    EXPECT_TRUE(h.inspector->isPicking());
    static_cast<void>(h.router.route(coil::core::Cancel{.window = kWindow}));
    EXPECT_FALSE(h.inspector->isPicking());
    EXPECT_TRUE(h.inspector->selected().isNull());
}

TEST(WidgetInspector, ItFollowsWhatChangesAndForgetsWidgetsThatAreGone) {
    Harness h;
    h.inspector->setOpen(true);
    h.inspector->select(h.button->handle());
    h.update();
    h.button->info.name = "Store";
    h.button->place.origin.x = 50.0F;
    h.layOut();
    h.update();
    EXPECT_TRUE(h.shows("button \"Store\""));
    EXPECT_TRUE(h.inspector->details().contains("Place: 50.0, 10.0"));
    h.root.removeChild(*h.button);
    h.update();
    EXPECT_FALSE(h.shows("button \"Store\""));
    EXPECT_TRUE(h.inspector->selected().isNull());
    EXPECT_EQ(h.inspector->details(), "");
}

TEST(WidgetInspector, AWidgetThatALayoutMovesGetsAnotherFrameForItsDetails) {
    const coil::platform::testing::FakeClock clock;
    coil::platform::FrameScheduler frames{clock, std::chrono::milliseconds{10}};
    Harness h;
    h.context.setFrameScheduler(&frames);
    h.inspector->setOpen(true);
    h.inspector->select(h.button->handle());
    h.update();
    frames.frameRendered();
    EXPECT_EQ(frames.waitBudget(), std::nullopt);
    h.button->place.origin.x = 50.0F;
    h.layOut();
    frames.frameRendered();
    EXPECT_NE(frames.waitBudget(), std::nullopt);
    h.update();
    EXPECT_TRUE(h.inspector->details().contains("Place: 50.0, 10.0"));
    frames.frameRendered();
    EXPECT_EQ(frames.waitBudget(), std::nullopt);
    h.context.setFrameScheduler(nullptr);
}

TEST(WidgetInspector, ItsButtonsMoveAndCloseIt) {
    Harness h;
    h.inspector->setOpen(true);
    h.update();
    EXPECT_GT(h.at("Pick").x, 500.0F);
    h.press(h.at("Move"));
    h.update();
    EXPECT_LT(h.at("Pick").x, 300.0F);
    h.press(h.at("Close"));
    EXPECT_FALSE(h.inspector->isOpen());
    h.update();
    EXPECT_FALSE(h.shows("window"));
}

} // namespace
