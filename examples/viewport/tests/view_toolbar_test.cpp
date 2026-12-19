// ViewToolbar: navigation buttons floating in the top-right corner of the 3D view.
#include "view_toolbar.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/path.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace {

using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::FillMesh;
using viewport_demo::ViewAction;
using viewport_demo::ViewToolbar;

constexpr WindowId kWindow{.value = 1};
constexpr PointerId kMouse{.value = 1};
constexpr Color kAccent = Color::fromHex(0x4C9AFFFFU);

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

Point centre(Rect r) {
    return Point{.x = r.left() + (r.size.width / 2.0F), .y = r.top() + (r.size.height / 2.0F)};
}

/// Stands for the 3D view: counts the presses that reach it.
class View final : public Widget {
public:
    explicit View(UiContext& ui)
        : Widget(ui) {}

    Reply onIntent(const RoutedIntent& event) override {
        if (std::holds_alternative<PointerDown>(event.intent())) {
            ++presses;
            return Reply::handled();
        }
        return Reply::unhandled();
    }

    int presses = 0;
};

/// A 400 x 300 view with the toolbar over it, logging its actions.
struct Harness {
    Harness() {
        toolbar = &view.addChild(std::make_unique<ViewToolbar>(context));
        toolbar->setOnAction([this](ViewAction action) { actions.push_back(action); });
        EXPECT_TRUE(coil::layout::layoutRoot(view, Size{.width = 400.0F, .height = 300.0F}));
    }

    void press(Point at, PointerButton button = PointerButton::Primary) {
        static_cast<void>(router.route(
            PointerDown{.window = kWindow, .pointer = kMouse, .button = button, .position = at}));
    }

    void release(Point at) {
        static_cast<void>(router.route(PointerUp{.window = kWindow,
                                                 .pointer = kMouse,
                                                 .button = PointerButton::Primary,
                                                 .position = at}));
    }

    void click(ViewAction action) {
        const Point at = centre(toolbar->buttonBounds(action));
        press(at);
        release(at);
    }

    [[nodiscard]] std::size_t accentMeshes() const {
        DrawList list;
        toolbar->paintTree(list);
        return static_cast<std::size_t>(
            std::ranges::count_if(list.commands(), [](const coil::render::DrawCommand& command) {
                const auto* mesh = std::get_if<FillMesh>(&command);
                return mesh != nullptr && std::holds_alternative<Color>(mesh->paint) &&
                       std::get<Color>(mesh->paint) == kAccent;
            }));
    }

    UiContext context;
    View view{context};
    coil::core::IntentRouter router{context, view.handle()};
    ViewToolbar* toolbar = nullptr;
    std::vector<ViewAction> actions;
};

TEST(ViewToolbar, AColumnOfButtonsSitsInTheTopRightCorner) {
    const Harness h;
    // 36 wide (28 + 2 x 4), 4 x 28 + 3 x 4 + 2 x 4 = 132 high, 10 in from the corner.
    EXPECT_EQ(h.toolbar->pillBounds(), rect(354, 10, 36, 132));
    EXPECT_EQ(h.toolbar->buttonBounds(ViewAction::ZoomIn), rect(358, 14, 28, 28));
    EXPECT_EQ(h.toolbar->buttonBounds(ViewAction::ToggleIcons), rect(358, 110, 28, 28));
}

TEST(ViewToolbar, AButtonActsWhenReleasedOverItAndTheRestReachesTheView) {
    Harness h;
    for (const ViewAction action : viewport_demo::kViewActions) {
        h.click(action);
    }
    EXPECT_EQ(h.actions, (std::vector<ViewAction>{viewport_demo::kViewActions.begin(),
                                                  viewport_demo::kViewActions.end()}));
    h.press(centre(h.toolbar->buttonBounds(ViewAction::ZoomIn)));
    h.release(centre(h.toolbar->buttonBounds(ViewAction::ZoomOut)));
    DrawList idle;
    h.toolbar->paintTree(idle);
    h.press(centre(h.toolbar->buttonBounds(ViewAction::ZoomIn)));
    h.release({.x = 100, .y = 100});
    EXPECT_EQ(h.actions.size(), 4U) << "released elsewhere: nothing";
    DrawList after;
    h.toolbar->paintTree(after);
    EXPECT_EQ(after.commands().size(), idle.commands().size())
        << "the press captured the pointer, so the release elsewhere un-pressed the button";
    EXPECT_EQ(h.view.presses, 0);
    h.press({.x = 100, .y = 100});
    h.press(centre(h.toolbar->buttonBounds(ViewAction::ZoomIn)), PointerButton::Secondary);
    EXPECT_EQ(h.view.presses, 2) << "outside the pill, or not the primary button";
}

TEST(ViewToolbar, TheIconsToggleIsLitWhileTheIconsShow) {
    const Harness h;
    EXPECT_EQ(h.accentMeshes(), 1U);
    h.toolbar->setIconsShown(false);
    EXPECT_EQ(h.accentMeshes(), 0U);
    EXPECT_TRUE(h.actions.empty()) << "setIconsShown does not report";
}

TEST(ViewToolbar, ShowsItsButtonsToAutomation) {
    const Harness h;
    const coil::core::AutomationNode bar = h.view.automationSnapshot().children.at(0);
    ASSERT_EQ(bar.children.size(), 4U);
    const coil::core::AutomationNode& zoom = bar.children.front();
    const coil::core::AutomationNode& toggle = bar.children.back();
    EXPECT_TRUE(zoom.id.value().ends_with("/zoom-in"));
    EXPECT_EQ(zoom.info.name, "Zoom in");
    EXPECT_EQ(zoom.bounds, h.toolbar->buttonBounds(ViewAction::ZoomIn));
    EXPECT_EQ(zoom.info.actions, std::vector<std::string>{"press"});
    EXPECT_TRUE(toggle.id.value().ends_with("/scene-icons"));
    EXPECT_TRUE(toggle.info.state.checked);
    h.toolbar->setIconsShown(false);
    EXPECT_FALSE(h.view.automationSnapshot().children.at(0).children.back().info.state.checked);
}

TEST(ViewToolbar, HoveringAButtonLightensItAndShowsAPointingHand) {
    Harness h;
    DrawList before;
    h.toolbar->paintTree(before);
    const Point over = centre(h.toolbar->buttonBounds(ViewAction::ResetView));
    static_cast<void>(
        h.router.route(PointerMove{.window = kWindow, .pointer = kMouse, .position = over}));
    DrawList after;
    h.toolbar->paintTree(after);
    EXPECT_EQ(after.commands().size(), before.commands().size() + 1) << "the hover disc";
    EXPECT_EQ(h.toolbar->cursor(over), coil::platform::CursorShape::PointingHand);
    const Rect zoomIn = h.toolbar->buttonBounds(ViewAction::ZoomIn);
    EXPECT_EQ(h.toolbar->cursor({.x = zoomIn.left() + 4.0F, .y = zoomIn.bottom() + 2.0F}),
              std::nullopt)
        << "the gap between buttons";
}

TEST(ViewToolbar, EveryActionHasAShapeInsideItsButton) {
    const Point at{.x = 20.0F, .y = 20.0F};
    for (const ViewAction action : viewport_demo::kViewActions) {
        const coil::render::Path shape = viewport_demo::actionShape(action, at);
        ASSERT_FALSE(shape.empty());
        for (const Point point : shape.points()) {
            EXPECT_LE(std::hypot(point.x - at.x, point.y - at.y), ViewToolbar::kButtonSize / 2.0F);
        }
        EXPECT_FALSE(viewport_demo::nameOf(action).empty());
    }
}

} // namespace
