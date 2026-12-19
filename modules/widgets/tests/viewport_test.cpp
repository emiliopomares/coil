// Viewport: shows an application-drawn GPU surface and hands it the input (ADR-0020 slice 5).
#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/surface.hpp>
#include <coil/widgets/viewport.hpp>

#include <gtest/gtest.h>

#include <format>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::AutomationRole;
using coil::core::Intent;
using coil::core::IntentRouter;
using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::Scroll;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Insets;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::platform::PointerId;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::DrawSurface;
using coil::render::FillRect;
using coil::render::SurfaceId;
using coil::render::SurfaceSize;
using coil::widgets::Viewport;

constexpr WindowId kWindow{.value = 1};
constexpr PointerId kMouse{.value = 1};

class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

/// A 200 x 100 root with a viewport inset by 10.5 DIPs on the left and top, laid out.
struct Harness {
    Harness() {
        auto made = Viewport::create(context);
        EXPECT_TRUE(made->setModifiers(
            ModifierChain{}.then(coil::layout::padding(Insets{.left = 10.5F, .top = 10.5F}))));
        viewport = &root.addChild(std::move(made));
        EXPECT_TRUE(layoutRoot(root, Size{.width = 200.0F, .height = 100.0F}).has_value());
    }

    /// What the viewport paints (the root paints nothing; clips are dropped).
    [[nodiscard]] std::vector<coil::render::DrawCommand> painted() const {
        DrawList list;
        root.paintTree(list);
        std::vector<coil::render::DrawCommand> drawn;
        for (const auto& command : list.commands()) {
            if (std::holds_alternative<FillRect>(command) ||
                std::holds_alternative<DrawSurface>(command)) {
                drawn.push_back(command);
            }
        }
        return drawn;
    }

    Reply route(const Intent& intent) { return router.route(intent); }

    UiContext context;
    Box root{context};
    Viewport* viewport = nullptr;
    IntentRouter router{context, root.handle()};
};

constexpr Rect kContent{.origin = {.x = 10.5F, .y = 10.5F},
                        .size = {.width = 189.5F, .height = 89.5F}};

TEST(Viewport, ShowsItsSurfaceOverItsContentOrTheBackgroundWithout) {
    const Harness h;
    const Color grey = Color::fromRgba8(40, 40, 40);
    h.viewport->setBackground(grey);
    const std::vector<coil::render::DrawCommand> background{
        FillRect{.rect = kContent, .paint = grey}};
    EXPECT_EQ(h.painted(), background);
    h.viewport->setSurface(SurfaceId{.value = 7});
    EXPECT_EQ(h.viewport->surface(), SurfaceId{.value = 7});
    const std::vector<coil::render::DrawCommand> shown{
        DrawSurface{.rect = kContent, .surface = SurfaceId{.value = 7}}};
    EXPECT_EQ(h.painted(), shown);
}

TEST(Viewport, PixelSizeCoversTheContentAtTheScale) {
    const Harness h;
    EXPECT_EQ(h.viewport->pixelSize(1.0F), (SurfaceSize{.width = 190, .height = 90}));
    EXPECT_EQ(h.viewport->pixelSize(2.0F), (SurfaceSize{.width = 379, .height = 179}));
    EXPECT_EQ(h.viewport->pixelSize(0.0F), (SurfaceSize{}));
}

/// A handler that records the intents it gets (hover enter/leave left out) and captures the
/// pointer on PointerDown.
struct InputLog {
    void attach(Viewport& viewport) {
        viewport.setOnInput([this](const RoutedIntent& event) {
            const Intent& intent = event.intent();
            if (!std::holds_alternative<coil::core::PointerEnter>(intent) &&
                !std::holds_alternative<coil::core::PointerLeave>(intent)) {
                received.push_back(intent);
            }
            return std::holds_alternative<PointerDown>(intent) ? Reply::handled().capturePointer()
                                                               : Reply::handled();
        });
    }

    std::vector<Intent> received;
};

TEST(Viewport, IntentsGoToTheHandlerWhoseReplyCanCaptureThePointer) {
    Harness h;
    InputLog log;
    log.attach(*h.viewport);
    const PointerDown down{.window = kWindow, .pointer = kMouse, .position = {.x = 50, .y = 50}};
    const PointerMove away{.window = kWindow, .pointer = kMouse, .position = {.x = 2, .y = 2}};
    const PointerUp up{.window = kWindow, .pointer = kMouse, .position = {.x = 2, .y = 2}};
    const Scroll scroll{.window = kWindow, .position = {.x = 60, .y = 40}, .deltaY = -1.5F};
    EXPECT_TRUE(h.route(down).isHandled());
    EXPECT_EQ(h.router.captor(kMouse), h.viewport->handle());
    EXPECT_TRUE(h.route(away).isHandled()); // outside the viewport, but captured
    EXPECT_TRUE(h.route(up).isHandled());
    EXPECT_TRUE(h.route(scroll).isHandled());
    const std::vector<Intent> expected{down, away, up, scroll};
    EXPECT_EQ(log.received, expected);
}

TEST(Viewport, WithoutAHandlerIntentsAreUnhandled) {
    Harness h;
    EXPECT_FALSE(
        h.route(PointerDown{.window = kWindow, .pointer = kMouse, .position = {.x = 50, .y = 50}})
            .isHandled());
    EXPECT_EQ(h.router.captor(kMouse), coil::core::WidgetHandle{});
}

TEST(Viewport, TakesWhatItsDropHandlersAcceptAndSaysWhenItLeaves) {
    const Harness h;
    const coil::core::DragEvent picture{.payload = {"rock.png", std::string{"rock.png"}},
                                        .position = {.x = 40.0F, .y = 30.0F}};
    const coil::core::DragEvent number{.payload = {"7", 7}, .position = {}};
    EXPECT_FALSE(h.viewport->dragOver(picture)) << "no handlers: nothing is taken";
    std::vector<std::string> log;
    h.viewport->setDrop(
        [](const coil::core::DragEvent& event) {
            return event.payload.get<std::string>() != nullptr;
        },
        [&log](const coil::core::DragEvent& event) {
            log.push_back(std::format("took {} at {}", event.payload.label(),
                                      static_cast<int>(event.position.x)));
        },
        [&log] { log.emplace_back("left"); });
    EXPECT_FALSE(h.viewport->dragOver(number));
    EXPECT_TRUE(h.viewport->dragOver(picture));
    h.viewport->dragLeft();
    EXPECT_TRUE(h.viewport->dragOver(picture));
    h.viewport->takeDrop(picture);
    EXPECT_EQ(log, (std::vector<std::string>{"left", "took rock.png at 40"}));
}

TEST(Viewport, AutomationRoleIsViewport) {
    const Harness h;
    EXPECT_EQ(h.viewport->automationSnapshot().info.role, AutomationRole::Viewport);
}

} // namespace
