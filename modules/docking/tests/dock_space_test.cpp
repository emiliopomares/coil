// DockSpace and TabStackView: tabs, reordering, tear-off and re-dock across windows (SPEC-0053
// AC4-AC8).
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/docking/dock_model.hpp>
#include <coil/docking/dock_space.hpp>
#include <coil/docking/tab_stack_view.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>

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

namespace coil::docking {

namespace {

using core::UiContext;
using core::Widget;
using foundation::Point;
using foundation::Rect;
using foundation::Size;
using platform::PointerButton;
using platform::PointerId;
using platform::ScreenPoint;
using platform::WindowId;
using platform::WindowSize;

constexpr PointerId kMouse{.value = 1};
constexpr float kFontSize = 10.0F; // the fake font: glyphs 5 wide, lines 10 high
constexpr ScreenPoint kMainAt{.x = 100, .y = 100};
constexpr WindowSize kMainSize{.width = 600, .height = 400};
constexpr render::Color kAccent = render::Color::fromHex(0x4C9AFFFFU);

class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

/// The main window's root: its first child in the left half, its second in the right half.
class TwoPanes final : public Widget {
public:
    explicit TwoPanes(UiContext& ui)
        : Widget(ui) {}

protected:
    void arrangeContent(Rect content) override {
        const float half = content.size.width / 2.0F;
        for (std::size_t i = 0; i < childCount(); ++i) {
            Widget& child = childAt(i);
            const Rect rect{.origin = {.x = content.left() + (static_cast<float>(i) * half),
                                       .y = content.top()},
                            .size = {.width = half, .height = content.size.height}};
            static_cast<void>(child.measure(layout::BoxConstraints::tight(rect.size).value()));
            child.arrange(rect);
        }
    }
};

/// A window as the tests drive it: a root, laid out at the window's size, and its router.
struct TestWindow {
    TestWindow(UiContext& context, WindowId id, std::unique_ptr<Widget> top, Size size)
        : window{id}
        , root{std::move(top)}
        , router{context, root->handle()}
        , size{size} {}

    void layout() const { EXPECT_TRUE(layout::layoutRoot(*root, size).has_value()); }

    void down(Point at) {
        layout();
        static_cast<void>(router.route(core::PointerDown{.window = window,
                                                         .pointer = kMouse,
                                                         .button = PointerButton::Primary,
                                                         .position = at}));
        layout();
    }

    void move(Point at) {
        static_cast<void>(
            router.route(core::PointerMove{.window = window, .pointer = kMouse, .position = at}));
        layout();
    }

    void up(Point at) {
        static_cast<void>(router.route(core::PointerUp{.window = window,
                                                       .pointer = kMouse,
                                                       .button = PointerButton::Primary,
                                                       .position = at}));
        layout();
    }

    /// A context-menu request at `at`; whether something handled it.
    bool menu(Point at) {
        layout();
        return router.route(core::OpenContextMenu{.window = window, .position = at}).isHandled();
    }

    /// Press at `from`, move to `to` in two steps, release there.
    void drag(Point from, Point to) {
        down(from);
        move(Point{.x = (from.x + to.x) / 2.0F, .y = (from.y + to.y) / 2.0F});
        move(to);
        up(to);
    }

    [[nodiscard]] render::DrawList paint() const {
        layout();
        render::DrawList list;
        root->paintTree(list);
        return list;
    }

    WindowId window;
    std::unique_ptr<Widget> root;
    core::IntentRouter router;
    Size size;
};

/// FloatingWindows over the fake window system: each window gets a root holding the view. Closing
/// is deferred, as a real app must do, until flush().
struct FakeFloating final : public FloatingWindows {
    FakeFloating(UiContext& ui, platform::testing::FakeWindowSystem& fake)
        : context{&ui}
        , system{&fake} {}

    [[nodiscard]] foundation::Expected<WindowId> open(ScreenRect rect,
                                                      std::unique_ptr<Widget> view) override {
        opened.push_back(rect);
        if (refuse) {
            return foundation::makeUnexpected(foundation::ErrorCode::Unavailable, "no windows");
        }
        const foundation::Expected<WindowId> id = system->createWindow(
            platform::WindowDesc{.title = "floating", .size = rect.size, .position = rect.origin});
        if (!id) {
            return id;
        }
        auto root = std::make_unique<Box>(*context);
        root->addChild(std::move(view));
        windows.push_back(
            std::make_unique<TestWindow>(*context, *id, std::move(root),
                                         Size{.width = static_cast<float>(rect.size.width),
                                              .height = static_cast<float>(rect.size.height)}));
        return id;
    }

    [[nodiscard]] foundation::Expected<void> close(WindowId window) override {
        closed.push_back(window);
        return {};
    }

    /// Destroys the windows close() was asked for.
    void flush() {
        for (const WindowId gone : closed) {
            static_cast<void>(
                std::erase_if(windows, [gone](const auto& each) { return each->window == gone; }));
            EXPECT_TRUE(system->destroyWindow(gone).has_value());
        }
    }

    [[nodiscard]] TestWindow* find(WindowId id) const {
        const auto found =
            std::ranges::find_if(windows, [id](const auto& each) { return each->window == id; });
        return found == windows.end() ? nullptr : found->get();
    }

    std::vector<ScreenRect> opened;
    std::vector<WindowId> closed;
    std::vector<std::unique_ptr<TestWindow>> windows;
    bool refuse = false;
    UiContext* context;
    platform::testing::FakeWindowSystem* system;
};

/// A main window at kMainAt holding two docked stacks side by side: left has Alpha, Beta and
/// Gamma (Alpha shown), right has Delta.
///   Left tabs (y 4..26): Alpha x 4..53, Beta 55..99, Gamma 101..150. Right: Delta x 304..353.
struct Harness {
    Harness() {
        mainId = windows
                     .createWindow(platform::WindowDesc{
                         .title = "main", .size = kMainSize, .position = kMainAt})
                     .value_or(WindowId{});
        space = DockSpace::create(context, engine, font, kFontSize, windows, floating).value();
        space->setOnChange([this](std::string line) { lines.push_back(std::move(line)); });
        auto panes = std::make_unique<TwoPanes>(context);
        DockSpace::Docked left = space->addStack(mainId);
        DockSpace::Docked right = space->addStack(mainId);
        leftStack = left.stack;
        rightStack = right.stack;
        leftView = &panes->addChild(std::move(left.view));
        rightView = &panes->addChild(std::move(right.view));
        alpha = addPanel(leftStack, "Alpha");
        beta = addPanel(leftStack, "Beta");
        gamma = addPanel(leftStack, "Gamma");
        delta = addPanel(rightStack, "Delta");
        main = std::make_unique<TestWindow>(context, mainId, std::move(panes),
                                            Size{.width = static_cast<float>(kMainSize.width),
                                                 .height = static_cast<float>(kMainSize.height)});
        main->layout();
    }

    PanelId addPanel(StackId stack, std::string title) {
        return space->addPanel(stack, std::move(title), std::make_unique<Box>(context))
            .value_or(PanelId{});
    }

    [[nodiscard]] std::vector<PanelId> panelsOf(StackId stack) const {
        const TabStack* found = space->model().stack(stack);
        return found == nullptr ? std::vector<PanelId>{} : found->panels;
    }

    /// The widget showing `panel`'s content is a child of `view` (and so in its window).
    [[nodiscard]] bool showsIn(PanelId panel, const Widget& view) const {
        const Widget* content = space->content(panel);
        return content != nullptr && content->parent() == &view;
    }

    [[nodiscard]] bool parked(PanelId panel) const {
        const Widget* content = space->content(panel);
        return content != nullptr && content->parent() == nullptr;
    }

    UiContext context;
    render::testing::FakeTextEngine engine;
    render::FontId font = engine.addFont({});
    platform::testing::FakeWindowSystem windows;
    FakeFloating floating{context, windows};
    std::unique_ptr<DockSpace> space;
    WindowId mainId;
    StackId leftStack;
    StackId rightStack;
    TabStackView* leftView = nullptr;
    TabStackView* rightView = nullptr;
    PanelId alpha;
    PanelId beta;
    PanelId gamma;
    PanelId delta;
    std::unique_ptr<TestWindow> main;
    std::vector<std::string> lines;
};

/// The stack a release would drop the dragged tab into, if a drag is on and over a tab bar.
[[nodiscard]] std::optional<StackId> dropStack(const DockSpace& space) {
    const std::optional<DockSpace::Drag>& drag = space.drag();
    return drag.has_value() ? drag->target : std::nullopt;
}

/// The index a release would drop the dragged tab at (0 without a drag).
[[nodiscard]] std::size_t dropIndex(const DockSpace& space) {
    const std::optional<DockSpace::Drag>& drag = space.drag();
    return drag.has_value() ? drag->index : 0U;
}

/// Where floating `stack`'s window is, if it is a floating stack.
[[nodiscard]] std::optional<ScreenPoint> floatingOrigin(const DockModel& model, StackId stack) {
    const TabStack* found = model.stack(stack);
    if (found == nullptr || !found->floating.has_value()) {
        return std::nullopt;
    }
    return found->floating->origin;
}

[[nodiscard]] Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

[[nodiscard]] bool drawsFill(const render::DrawList& list, Rect where, render::Color color) {
    return std::ranges::any_of(list.commands(), [&](const render::DrawCommand& command) {
        const auto* fill = std::get_if<render::FillRoundedRect>(&command);
        return fill != nullptr && fill->rect == where && fill->paint == render::Paint{color};
    });
}

[[nodiscard]] bool drawsRect(const render::DrawList& list, Rect where, render::Color color) {
    return std::ranges::any_of(list.commands(), [&](const render::DrawCommand& command) {
        const auto* fill = std::get_if<render::FillRect>(&command);
        return fill != nullptr && fill->rect == where && fill->paint == render::Paint{color};
    });
}

[[nodiscard]] bool drawsBorder(const render::DrawList& list, Rect where, render::Color color) {
    return std::ranges::any_of(list.commands(), [&](const render::DrawCommand& command) {
        const auto* border = std::get_if<render::StrokeBorder>(&command);
        return border != nullptr && border->rect == where && border->paint == render::Paint{color};
    });
}

TEST(DockSpace, AC4_ShowsATabPerPanelAndOnlyTheActivePanel) {
    Harness h;
    EXPECT_EQ(h.leftView->tabBounds(),
              (std::vector{rect(4, 4, 49, 22), rect(55, 4, 44, 22), rect(101, 4, 49, 22)}));
    EXPECT_EQ(h.leftView->tabBarBounds(), rect(0, 0, 300, 26));
    EXPECT_EQ(h.rightView->tabBounds(), (std::vector{rect(304, 4, 49, 22)}));
    EXPECT_TRUE(h.showsIn(h.alpha, *h.leftView));
    EXPECT_TRUE(h.parked(h.beta));
    EXPECT_TRUE(h.parked(h.gamma));
    EXPECT_TRUE(h.showsIn(h.delta, *h.rightView));
    EXPECT_EQ(h.space->content(h.alpha)->bounds(), rect(0, 26, 300, 374));
    EXPECT_EQ(h.main->root->findWidgetAt(Point{.x = 150, .y = 200}), h.space->content(h.alpha));
    EXPECT_TRUE(drawsFill(h.main->paint(), rect(4, 4, 49, 2), kAccent)) << "Alpha's accent";
}

TEST(DockSpace, AC4_PressingATabActivatesIt) {
    Harness h;
    h.main->down(Point{.x = 77, .y = 15});
    h.main->up(Point{.x = 77, .y = 15});
    EXPECT_EQ(h.space->model().activePanel(h.leftStack), h.beta);
    EXPECT_TRUE(h.showsIn(h.beta, *h.leftView));
    EXPECT_TRUE(h.parked(h.alpha));
    EXPECT_EQ(h.main->root->findWidgetAt(Point{.x = 150, .y = 200}), h.space->content(h.beta));
    EXPECT_TRUE(drawsFill(h.main->paint(), rect(55, 4, 44, 2), kAccent));
    EXPECT_EQ(h.lines, std::vector<std::string>{"tab activated: Beta"});
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.alpha, h.beta, h.gamma}));
}

/// The tabs among the nodes of a tab stack view, as "<id> <name> <bounds> <selected>".
std::vector<std::string> tabsOf(const core::AutomationNode& view) {
    std::vector<std::string> tabs;
    for (const core::AutomationNode& node : view.children) {
        if (node.part && node.info.role == core::AutomationRole::Tab &&
            node.info.actions == std::vector<std::string>{"press"}) {
            const Rect at = node.bounds;
            tabs.push_back(std::format("{} {} ({}, {}, {}, {}){}", node.id.value(), node.info.name,
                                       at.left(), at.top(), at.size.width, at.size.height,
                                       node.info.state.selected ? " selected" : ""));
        }
    }
    return tabs;
}

TEST(DockSpace, EveryTabShowsToAutomationTheActiveOneSelected) {
    const Harness h;
    EXPECT_EQ(tabsOf(h.leftView->automationSnapshot()),
              (std::vector<std::string>{
                  std::format("panel#0/tab#{} Alpha (4, 4, 49, 22) selected", h.alpha.value),
                  std::format("panel#0/tab#{} Beta (55, 4, 44, 22)", h.beta.value),
                  std::format("panel#0/tab#{} Gamma (101, 4, 49, 22)", h.gamma.value)}));
}

TEST(DockSpace, AC5_DraggingATabAlongItsBarReordersIt) {
    Harness h;
    h.main->drag(Point{.x = 28, .y = 15}, Point{.x = 140, .y = 15});
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.beta, h.gamma, h.alpha}));
    EXPECT_EQ(h.space->model().activePanel(h.leftStack), h.alpha);
    EXPECT_TRUE(h.showsIn(h.alpha, *h.leftView));
    EXPECT_EQ(h.lines, std::vector<std::string>{"tab reordered: Alpha to position 3"});

    h.main->drag(Point{.x = 125, .y = 15}, Point{.x = 10, .y = 15}); // Alpha is now the third tab
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.alpha, h.beta, h.gamma}));
}

TEST(DockSpace, AC5_DragFeedbackMarksTheTargetBarAndFollowsThePointer) {
    Harness h;
    h.main->down(Point{.x = 77, .y = 15}); // Beta, grabbed 22, 11 from its corner
    h.main->move(Point{.x = 200, .y = 100});
    ASSERT_TRUE(h.space->drag().has_value());
    EXPECT_EQ(dropStack(*h.space), std::nullopt) << "over a panel, not a tab bar";
    h.main->move(Point{.x = 400, .y = 12});
    EXPECT_EQ(dropStack(*h.space), h.rightStack);
    EXPECT_EQ(dropIndex(*h.space), 1U) << "right of Delta's middle";
    const render::DrawList list = h.main->paint();
    EXPECT_TRUE(drawsBorder(list, rect(300, 0, 300, 26), kAccent)) << "the target bar";
    EXPECT_FALSE(drawsBorder(list, rect(0, 0, 300, 26), kAccent));
    EXPECT_TRUE(drawsRect(list, rect(353, 0, 2, 26), kAccent)) << "insertion mark after Delta";
    EXPECT_TRUE(drawsBorder(list, rect(378, 1, 44, 22), render::Color::fromHex(0x6A6A7AFFU)))
        << "the ghost tab under the pointer";
    h.main->up(Point{.x = 400, .y = 12});
    EXPECT_FALSE(h.space->drag().has_value());
    EXPECT_EQ(h.panelsOf(h.rightStack), (std::vector{h.delta, h.beta}));
    EXPECT_TRUE(h.showsIn(h.beta, *h.rightView));
    EXPECT_EQ(h.lines, (std::vector<std::string>{"tab activated: Beta",
                                                 "tab docked: Beta into stack 2 at position 2"}));
}

TEST(DockSpace, AC6_ReleasingOutsideEveryWindowTearsTheTabOff) {
    Harness h;
    h.main->drag(Point{.x = 77, .y = 15}, Point{.x = -50, .y = 15});
    ASSERT_EQ(h.floating.opened.size(), 1U);
    // Released at screen (50, 115), grabbed 22, 11 from the tab, which sits 4, 4 into the view.
    EXPECT_EQ(h.floating.opened.front(),
              (ScreenRect{.origin = {.x = 24, .y = 100}, .size = {.width = 300, .height = 400}}));
    ASSERT_EQ(h.floating.windows.size(), 1U);
    TestWindow& torn = *h.floating.windows.front();
    EXPECT_EQ(h.windows.position(torn.window).value_or(ScreenPoint{}),
              (ScreenPoint{.x = 24, .y = 100}));
    const std::optional<StackId> stack = h.space->floatingIn(torn.window);
    ASSERT_TRUE(stack.has_value());
    EXPECT_EQ(h.panelsOf(stack.value_or(StackId{})), std::vector{h.beta});
    ASSERT_EQ(torn.root->childCount(), 1U);
    EXPECT_TRUE(h.showsIn(h.beta, torn.root->childAt(0)));
    torn.layout();
    EXPECT_EQ(h.space->content(h.beta)->bounds(), rect(0, 26, 300, 374));
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.alpha, h.gamma}));
    EXPECT_TRUE(h.showsIn(h.gamma, *h.leftView)) << "the tab after the one that left";
    EXPECT_EQ(h.lines, (std::vector<std::string>{"tab activated: Beta",
                                                 "tab torn off: Beta into a new window"}));
}

TEST(DockSpace, AC6_AWindowThatCannotOpenLeavesTheTabWhereItWas) {
    Harness h;
    h.floating.refuse = true;
    h.main->drag(Point{.x = 77, .y = 15}, Point{.x = -50, .y = 15});
    EXPECT_EQ(h.floating.opened.size(), 1U);
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.alpha, h.beta, h.gamma}));
    EXPECT_EQ(h.space->model().stacks().size(), 2U);
    EXPECT_TRUE(h.showsIn(h.beta, *h.leftView));
    ASSERT_EQ(h.lines.size(), 2U);
    EXPECT_EQ(h.lines.back(), "could not tear off Beta: no windows");
}

TEST(DockSpace, AC7_DraggingAFloatingTabOntoATabBarDocksItAndClosesTheWindow) {
    Harness h;
    h.main->drag(Point{.x = 77, .y = 15}, Point{.x = -50, .y = 15});
    ASSERT_EQ(h.floating.windows.size(), 1U);
    TestWindow& torn = *h.floating.windows.front();
    const WindowId tornId = torn.window;
    // The user moves the window; positions are read when the drag happens.
    ASSERT_TRUE(h.windows.userMove(tornId, ScreenPoint{.x = 40, .y = 500}).has_value());
    // Beta's tab is at 4..48, 4..26 in the torn window. The right bar's screen x range is
    // 400..700; aim left of Delta's middle (x 428 on screen is 328 in the main window).
    torn.drag(Point{.x = 26, .y = 15}, Point{.x = 428 - 40, .y = 110 - 500});
    EXPECT_EQ(h.panelsOf(h.rightStack), (std::vector{h.beta, h.delta}));
    EXPECT_TRUE(h.showsIn(h.beta, *h.rightView));
    EXPECT_EQ(h.floating.closed, std::vector{tornId});
    EXPECT_EQ(h.space->floatingIn(tornId), std::nullopt);
    EXPECT_EQ(h.space->model().stacks().size(), 2U);
    EXPECT_EQ(h.lines.back(), "tab docked: Beta into stack 2 at position 1");
    h.floating.flush();
    EXPECT_TRUE(h.showsIn(h.beta, *h.rightView)) << "the panel survives its old window";
}

TEST(DockSpace, AC7_DockAllEmptiesAFloatingWindowIntoAStack) {
    Harness h;
    h.main->drag(Point{.x = 77, .y = 15}, Point{.x = -50, .y = 15});
    const WindowId tornId = h.floating.windows.front()->window;
    const StackId torn = h.space->floatingIn(tornId).value_or(StackId{});
    ASSERT_TRUE(h.space->dockAll(torn, h.leftStack).has_value());
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.alpha, h.gamma, h.beta}));
    EXPECT_TRUE(h.showsIn(h.beta, *h.leftView));
    EXPECT_EQ(h.floating.closed, std::vector{tornId});
    EXPECT_FALSE(h.space->dockAll(torn, h.leftStack).has_value());
}

TEST(DockSpace, AC8_ReleasingInsideAWindowButNotOnATabBarChangesNothing) {
    Harness h;
    h.main->drag(Point{.x = 28, .y = 15}, Point{.x = 150, .y = 200});
    h.main->drag(Point{.x = 28, .y = 15}, Point{.x = 450, .y = 300});
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.alpha, h.beta, h.gamma}));
    EXPECT_EQ(h.panelsOf(h.rightStack), std::vector{h.delta});
    EXPECT_TRUE(h.showsIn(h.alpha, *h.leftView));
    EXPECT_TRUE(h.floating.opened.empty());
    EXPECT_TRUE(h.lines.empty());
    EXPECT_FALSE(h.space->drag().has_value());
}

TEST(DockSpace, AC8_AShortPressIsNoDrag) {
    Harness h;
    h.main->down(Point{.x = 28, .y = 15});
    h.main->move(Point{.x = 30, .y = 16});
    EXPECT_FALSE(h.space->drag().has_value());
    h.main->up(Point{.x = 30, .y = 16});
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.alpha, h.beta, h.gamma}));
}

TEST(DockSpace, TheLoneTabOfAFloatingWindowMovesTheWindow) {
    Harness h;
    h.main->drag(Point{.x = 77, .y = 15}, Point{.x = -50, .y = 15});
    TestWindow& torn = *h.floating.windows.front();
    // Window at (24, 100); release at window point (-10, 300) = screen (14, 400), off every window.
    torn.drag(Point{.x = 26, .y = 15}, Point{.x = -10, .y = 300});
    EXPECT_EQ(h.floating.opened.size(), 1U) << "no second window";
    EXPECT_EQ(h.windows.position(torn.window).value_or(ScreenPoint{}),
              (ScreenPoint{.x = 14 - 26, .y = 400 - 15}));
    const StackId stack = h.space->floatingIn(torn.window).value_or(StackId{});
    EXPECT_EQ(floatingOrigin(h.space->model(), stack), (ScreenPoint{.x = -12, .y = 385}));
    EXPECT_EQ(h.lines.back(), "window moved: Beta");
}

TEST(DockSpace, AnEmptyDockedStackSaysWhereToDropTabs) {
    Harness h;
    h.main->drag(Point{.x = 328, .y = 15}, Point{.x = 120, .y = 15}); // Delta into the left bar
    EXPECT_TRUE(h.panelsOf(h.rightStack).empty());
    EXPECT_EQ(h.rightView->shownPanel(), std::nullopt);
    // "Drag a tab here" is 75 wide and 10 high, centred in the right content area (300, 26,
    // 300x374); its baseline is 8 below its top.
    const render::DrawList list = h.main->paint();
    const bool saysIt = std::ranges::any_of(list.commands(), [](const render::DrawCommand& c) {
        const auto* run = std::get_if<render::DrawGlyphRun>(&c);
        return run != nullptr && run->origin == Point{.x = 412.5F, .y = 216.0F} &&
               run->run.glyphs.size() == 15;
    });
    EXPECT_TRUE(saysIt);
    h.main->drag(Point{.x = 28, .y = 15}, Point{.x = 400, .y = 12}); // and back into the empty one
    EXPECT_EQ(h.panelsOf(h.rightStack), std::vector{h.alpha});
}

TEST(DockSpace, AMenuRequestOnATabBarNamesTheTabItsStackAndWindow) {
    Harness h;
    std::vector<TabMenuRequest> requests;
    h.space->setOnTabMenu(
        [&requests](const TabMenuRequest& request) { requests.push_back(request); });
    EXPECT_TRUE(h.main->menu(Point{.x = 77, .y = 15}));
    EXPECT_TRUE(h.main->menu(Point{.x = 200, .y = 15}));
    EXPECT_TRUE(h.main->menu(Point{.x = 320, .y = 15}));
    EXPECT_FALSE(h.main->menu(Point{.x = 150, .y = 200})) << "in a panel: not the tab bar's";
    const std::vector<TabMenuRequest> expected{
        {.panel = h.beta, .stack = h.leftStack, .window = h.mainId, .position = {.x = 77, .y = 15}},
        {.panel = std::nullopt,
         .stack = h.leftStack,
         .window = h.mainId,
         .position = {.x = 200, .y = 15}},
        {.panel = h.delta,
         .stack = h.rightStack,
         .window = h.mainId,
         .position = {.x = 320, .y = 15}}};
    EXPECT_EQ(requests, expected);
    EXPECT_EQ(h.space->model().activePanel(h.leftStack), h.alpha) << "a request activates nothing";
}

TEST(DockSpace, WithoutATabMenuCallbackRequestsGoOn) {
    Harness h;
    EXPECT_FALSE(h.main->menu(Point{.x = 77, .y = 15}));
}

TEST(DockSpace, ClosingTheShownPanelGivesBackItsWidgetAndShowsAnother) {
    Harness h;
    const Widget* alphaWidget = h.space->content(h.alpha);
    const foundation::Expected<std::unique_ptr<Widget>> closed = h.space->close(h.alpha);
    ASSERT_TRUE(closed.has_value());
    EXPECT_EQ(closed.value().get(), alphaWidget);
    EXPECT_EQ(closed.value()->parent(), nullptr);
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.beta, h.gamma}));
    EXPECT_EQ(h.space->model().panel(h.alpha), nullptr);
    EXPECT_EQ(h.space->content(h.alpha), nullptr);
    EXPECT_TRUE(h.showsIn(h.beta, *h.leftView));
    EXPECT_EQ(h.lines, std::vector<std::string>{"tab closed: Alpha"});
    h.main->layout();
    EXPECT_EQ(h.leftView->tabBounds().size(), 2U);
    EXPECT_EQ(h.space->close(h.alpha).error().code(), foundation::ErrorCode::NotFound);
}

TEST(DockSpace, ClosingAHiddenPanelGivesBackItsParkedWidget) {
    Harness h;
    const Widget* gammaWidget = h.space->content(h.gamma);
    const foundation::Expected<std::unique_ptr<Widget>> closed = h.space->close(h.gamma);
    ASSERT_TRUE(closed.has_value());
    EXPECT_EQ(closed.value().get(), gammaWidget);
    EXPECT_EQ(h.panelsOf(h.leftStack), (std::vector{h.alpha, h.beta}));
    EXPECT_TRUE(h.showsIn(h.alpha, *h.leftView));
}

TEST(DockSpace, ClosingTheLastPanelOfAFloatingWindowClosesTheWindow) {
    Harness h;
    h.main->drag(Point{.x = 77, .y = 15}, Point{.x = -50, .y = 15});
    ASSERT_EQ(h.floating.windows.size(), 1U);
    const WindowId tornId = h.floating.windows.front()->window;
    ASSERT_TRUE(h.space->close(h.beta).has_value());
    EXPECT_EQ(h.floating.closed, std::vector{tornId});
    EXPECT_EQ(h.space->floatingIn(tornId), std::nullopt);
    EXPECT_EQ(h.space->model().stacks().size(), 2U);
}

} // namespace

} // namespace coil::docking
