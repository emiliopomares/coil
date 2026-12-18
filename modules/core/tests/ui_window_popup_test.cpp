// UiWindow rule 9: parts of the tree that ask for a popup window of their own get one, which shows
// them past the window's edges and passes its input on to them.
#include "capture_backend.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/render_backend.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::PopupRequest;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::UiContext;
using coil::core::UiWindow;
using coil::core::Widget;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::platform::PopupKind;
using coil::platform::PopupPlacement;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawList;

const Color kItem = Color::fromHex(0x00FF00FFU);
/// Past the right and bottom edges of the 200 x 100 window.
constexpr Rect kArea{.origin = {.x = 150.0F, .y = 80.0F},
                     .size = {.width = 100.0F, .height = 60.0F}};

/// Paints its bounds in kItem, and keeps where it was pressed.
class Item final : public Widget {
public:
    explicit Item(UiContext& ui)
        : Widget(ui) {}

    [[nodiscard]] Reply onIntent(const RoutedIntent& event) override {
        if (const auto* down = std::get_if<coil::core::PointerDown>(&event.intent())) {
            presses.push_back(down->position);
            return Reply::handled();
        }
        return Reply::unhandled();
    }

    std::vector<Point> presses;

protected:
    void paint(coil::render::Painter& painter) const override { painter.fillRect(bounds(), kItem); }
};

/// The root: it places an Item at kArea, past its own bounds.
class Floating final : public Widget {
public:
    explicit Floating(UiContext& ui)
        : Widget(ui)
        , item{&addChild(std::make_unique<Item>(ui))} {}

    Item* item;

protected:
    void arrangeContent(Rect /*contentBounds*/) override {
        static_cast<void>(item->measure(coil::layout::BoxConstraints::tight(kArea.size)
                                            .value_or(coil::layout::BoxConstraints{})));
        item->arrange(kArea);
    }
};

struct Harness {
    Harness() {
        context.setFrameScheduler(&scheduler);
        const Expected<WindowId> created =
            windows.createWindow({.title = "w", .size = {.width = 200, .height = 100}});
        EXPECT_TRUE(created.has_value());
        window = created.value_or(WindowId{});
        auto made = std::make_unique<Floating>(context);
        root = made.get();
        auto madeUi = UiWindow::create(context, windows, renderer, window, std::move(made));
        EXPECT_TRUE(madeUi.has_value());
        ui = std::move(madeUi).value_or(nullptr);
    }

    void ask() const {
        root->item->requestPopupWindow(PopupRequest{.kind = PopupKind::Menu, .area = kArea});
    }

    [[nodiscard]] std::optional<WindowId> popupWindow() const {
        for (const WindowId id : windows.windows()) {
            if (id != window) {
                return id;
            }
        }
        return std::nullopt;
    }

    /// Whether the last frame of `target` fills `rect` in kItem.
    [[nodiscard]] bool fills(coil::render::RenderTargetId target, Rect rect) const {
        const Expected<std::vector<DrawList>> frames = renderer.recording().frames(target);
        if (!frames || frames->empty()) {
            return false;
        }
        return std::ranges::any_of(frames->back().commands(), [rect](const auto& command) {
            const auto* fill = std::get_if<coil::render::FillRect>(&command);
            return fill != nullptr && fill->rect == rect &&
                   fill->paint == coil::render::Paint{kItem};
        });
    }

    coil::platform::testing::FakeClock clock;
    coil::platform::testing::FakeWindowSystem windows{clock};
    coil::core::testing::CaptureBackend renderer;
    coil::platform::FrameScheduler scheduler{clock, std::chrono::milliseconds{16}};
    UiContext context;
    WindowId window;
    Floating* root = nullptr;
    std::unique_ptr<UiWindow> ui;
};

TEST(UiWindowPopups, APartThatAsksShowsInAPopupWindowOfItsOwn) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.ask();
    ASSERT_TRUE(h.ui->renderFrame().has_value());
    const WindowId popup = h.popupWindow().value_or(WindowId{});
    ASSERT_NE(popup, WindowId{});
    EXPECT_EQ(h.windows.popup(popup).value_or(std::nullopt),
              (PopupPlacement{.parent = h.window, .x = 150, .y = 80, .kind = PopupKind::Menu}));
    EXPECT_EQ(h.windows.size(popup).value_or(coil::platform::WindowSize{}),
              (coil::platform::WindowSize{.width = 100, .height = 60}));
    EXPECT_TRUE(h.root->item->isInPopupWindow());
    ASSERT_EQ(h.renderer.created().size(), 2U);
    EXPECT_TRUE(h.fills(h.renderer.created().back(), {.origin = {}, .size = kArea.size}))
        << "drawn from the popup window's corner";
    EXPECT_FALSE(h.fills(h.renderer.created().front(), kArea)) << "and not in the window";
}

TEST(UiWindowPopups, InputInThePopupWindowReachesThePartItShows) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.ask();
    ASSERT_TRUE(h.ui->renderFrame().has_value());
    const WindowId popup = h.popupWindow().value_or(WindowId{});
    ASSERT_NE(popup, WindowId{});
    h.ui->handleInput(
        coil::platform::PointerPressed{.window = popup, .position = {.x = 70.0F, .y = 40.0F}});
    EXPECT_EQ(h.root->item->presses, std::vector<Point>{(Point{.x = 220.0F, .y = 120.0F})})
        << "past the window's edges, where the part is";
}

TEST(UiWindowPopups, ThePopupWindowGoesWhenThePartNoLongerAsks) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.ask();
    ASSERT_TRUE(h.ui->renderFrame().has_value());
    h.root->item->requestPopupWindow(std::nullopt);
    ASSERT_TRUE(h.ui->renderFrame().has_value());
    EXPECT_EQ(h.windows.windows(), std::vector<WindowId>{h.window});
    EXPECT_FALSE(h.root->item->isInPopupWindow());
    EXPECT_TRUE(h.fills(h.renderer.created().front(), kArea)) << "it paints with the rest again";
}

TEST(UiWindowPopups, WithoutPopupWindowsThePartPaintsWithTheRest) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.windows.setPopups(false);
    h.ask();
    ASSERT_TRUE(h.ui->renderFrame().has_value());
    EXPECT_FALSE(h.context.popupWindowsAvailable());
    EXPECT_EQ(h.windows.windows(), std::vector<WindowId>{h.window});
    EXPECT_FALSE(h.root->item->isInPopupWindow());
}

TEST(UiWindowPopups, PopupWindowsGoWithTheirUiWindow) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.ask();
    ASSERT_TRUE(h.ui->renderFrame().has_value());
    ASSERT_EQ(h.windows.windows().size(), 2U);
    h.ui.reset();
    EXPECT_EQ(h.windows.windows(), std::vector<WindowId>{h.window});
}

} // namespace
