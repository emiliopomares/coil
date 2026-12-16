// AlertDialog: a centred panel over a scrim that blocks pointer input to everything behind it,
// dismissed once by OK or Cancel; the owner removes it afterwards.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/alert_dialog.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/label.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

namespace {

using coil::core::Activate;
using coil::core::AutomationRole;
using coil::core::Cancel;
using coil::core::IntentRouter;
using coil::core::Navigate;
using coil::core::NavigationDirection;
using coil::core::PointerDown;
using coil::core::PointerUp;
using coil::core::Scroll;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::FillRoundedRect;
using coil::render::Paint;
using coil::render::testing::FakeTextEngine;
using coil::widgets::AlertDialog;
using coil::widgets::AlertDialogStyle;
using coil::widgets::Button;
using coil::widgets::ButtonStyle;
using coil::widgets::TextStyle;

constexpr WindowId kWindow{.value = 1};
constexpr PointerId kMouse{.value = 1};
/// Inside the "Behind" button (top-left corner of the window), under the scrim.
constexpr Point kBehind{.x = 10.0F, .y = 10.0F};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

Point centre(Rect r) {
    return Point{.x = r.left() + (r.size.width / 2.0F), .y = r.top() + (r.size.height / 2.0F)};
}

/// A widget that draws nothing: the stacking root.
class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

/// A 600 x 400 root with a "Behind" button in its top-left corner and, on top, a dialog titled
/// "Title" saying "/content/a.png" (font size 10: glyphs 5 x 10, so the OK button is 42 x 26).
struct Harness {
    Harness() {
        const auto font = engine.addFont({});
        const TextStyle text{.font = font, .size = 10.0F, .color = Color::fromRgba8(255, 255, 255)};
        style =
            AlertDialogStyle{.title = text, .message = text, .button = ButtonStyle{.text = text}};
        Expected<std::unique_ptr<Button>> back =
            Button::create(context, engine, {.text = text}, "Behind");
        EXPECT_TRUE(back.has_value());
        if (back) {
            EXPECT_TRUE((*back)->setModifiers(
                ModifierChain{}.then(coil::layout::align(coil::layout::Alignment::topStart()))));
            behind = &root.addChild(std::move(*back));
            behind->setOnClick([this] { ++behindClicks; });
        }
        Expected<std::unique_ptr<AlertDialog>> made =
            AlertDialog::create(context, engine, style, "Title", "/content/a.png");
        EXPECT_TRUE(made.has_value());
        if (made) {
            dialog = &root.addChild(std::move(*made));
            dialog->setOnDismiss([this] { ++dismissals; });
        }
        relayout(Size{.width = 600.0F, .height = 400.0F});
    }

    void relayout(Size size) { EXPECT_TRUE(layoutRoot(root, size)); }

    void click(Point at) {
        static_cast<void>(router.route(PointerDown{.window = kWindow,
                                                   .pointer = kMouse,
                                                   .button = PointerButton::Primary,
                                                   .position = at}));
        static_cast<void>(router.route(PointerUp{.window = kWindow,
                                                 .pointer = kMouse,
                                                 .button = PointerButton::Primary,
                                                 .position = at}));
    }

    /// What its owner does once the dialog is dismissed, outside the dialog's event handling.
    void removeDialog() {
        root.removeChild(*dialog);
        dialog = nullptr;
    }

    UiContext context;
    FakeTextEngine engine;
    AlertDialogStyle style;
    Box root{context};
    IntentRouter router{context, root.handle()};
    Button* behind = nullptr;
    AlertDialog* dialog = nullptr;
    int behindClicks = 0;
    int dismissals = 0;
};

TEST(AlertDialog, CentresAPanelAroundTitleMessageAndOk) {
    const Harness h;
    ASSERT_NE(h.dialog, nullptr);
    EXPECT_EQ(h.dialog->bounds(), rect(0, 0, 600, 400));
    // Contents 70 wide (the message) < the 280 minimum; 10 + 12 + 10 + 12 + 26 tall, plus 2 x 20.
    EXPECT_EQ(h.dialog->panelBounds(), rect(160, 145, 280, 110));
    EXPECT_EQ(h.dialog->title().bounds(), rect(180, 165, 25, 10));
    EXPECT_EQ(h.dialog->message().bounds(), rect(180, 187, 70, 10));
    EXPECT_EQ(h.dialog->okButton().bounds(), rect(378, 209, 42, 26)); // right-aligned
    EXPECT_EQ(h.dialog->okButton().label().text(), "OK");
}

TEST(AlertDialog, DrawsTheScrimOverEverythingThenThePanel) {
    const Harness h;
    ASSERT_NE(h.dialog, nullptr);
    DrawList list;
    h.dialog->paintTree(list);
    bool scrimFirst = false;
    bool panelAfter = false;
    for (const auto& command : list.commands()) {
        if (const auto* fill = std::get_if<FillRect>(&command)) {
            scrimFirst = !panelAfter && fill->rect == rect(0, 0, 600, 400) &&
                         fill->paint == Paint{h.style.scrim};
        }
        if (const auto* panel = std::get_if<FillRoundedRect>(&command);
            panel != nullptr && panel->rect == h.dialog->panelBounds()) {
            panelAfter = scrimFirst;
        }
    }
    EXPECT_TRUE(scrimFirst);
    EXPECT_TRUE(panelAfter);
}

TEST(AlertDialog, OkDismissesItOnce) {
    Harness h;
    ASSERT_NE(h.dialog, nullptr);
    EXPECT_FALSE(h.dialog->isDismissed());
    h.click(centre(h.dialog->okButton().bounds()));
    EXPECT_TRUE(h.dialog->isDismissed());
    EXPECT_EQ(h.dismissals, 1);
    h.click(centre(h.dialog->okButton().bounds()));
    static_cast<void>(h.router.route(Cancel{.window = kWindow}));
    EXPECT_EQ(h.dismissals, 1);
}

TEST(AlertDialog, KeyboardOkAndCancelDismissIt) {
    Harness activated;
    ASSERT_NE(activated.dialog, nullptr);
    ASSERT_TRUE(activated.router.setFocus(activated.dialog->okButton().handle()));
    static_cast<void>(activated.router.route(Activate{.window = kWindow}));
    EXPECT_EQ(activated.dismissals, 1);

    Harness cancelled;
    ASSERT_NE(cancelled.dialog, nullptr);
    ASSERT_TRUE(cancelled.router.setFocus(cancelled.dialog->okButton().handle()));
    static_cast<void>(cancelled.router.route(Cancel{.window = kWindow}));
    EXPECT_EQ(cancelled.dismissals, 1);
}

TEST(AlertDialog, NothingBehindItGetsPointerInput) {
    Harness h;
    ASSERT_NE(h.dialog, nullptr);
    h.click(kBehind);
    EXPECT_EQ(h.behindClicks, 0);
    EXPECT_FALSE(h.behind->isHovered());
    const coil::core::Reply scrolled =
        h.router.route(Scroll{.window = kWindow, .position = kBehind, .deltaY = 1.0F});
    EXPECT_TRUE(scrolled.isHandled());
    EXPECT_EQ(h.dismissals, 0); // the scrim does not dismiss
}

TEST(AlertDialog, KeyboardNavigationStaysInside) {
    Harness h;
    ASSERT_NE(h.dialog, nullptr);
    ASSERT_TRUE(h.router.setFocus(h.dialog->okButton().handle()));
    static_cast<void>(h.router.route(Navigate{.window = kWindow}));
    EXPECT_EQ(h.router.focused(), h.dialog->okButton().handle());
}

TEST(AlertDialog, SeveralButtonsSitInARowAndReportWhichWasChosen) {
    Harness h;
    for (const std::size_t chosen : {0U, 1U, 2U}) {
        auto made = AlertDialog::create(h.context, h.engine, h.style, "Save?", "a.png",
                                        {"Save", "Discard", "Cancel"});
        ASSERT_TRUE(made.has_value());
        AlertDialog& dialog = h.root.addChild(std::move(*made));
        h.relayout(Size{.width = 600.0F, .height = 400.0F});
        EXPECT_EQ(dialog.button(1).bounds().left(),
                  dialog.button(0).bounds().right() + h.style.spacing);
        EXPECT_EQ(dialog.okButton().bounds().right(),
                  dialog.panelBounds().right() - h.style.padding);
        h.click(centre(dialog.button(chosen).bounds()));
        EXPECT_EQ(dialog.choice(), chosen);
        h.root.removeChild(dialog);
    }
}

TEST(AlertDialog, KeysMoveFocusAmongItsButtonsOnly) {
    Harness h;
    auto made =
        AlertDialog::create(h.context, h.engine, h.style, "Save?", "a.png", {"Save", "Cancel"});
    ASSERT_TRUE(made.has_value());
    AlertDialog& dialog = h.root.addChild(std::move(*made));
    h.relayout(Size{.width = 600.0F, .height = 400.0F});
    ASSERT_TRUE(h.router.setFocus(dialog.okButton().handle()).has_value());
    const auto press = [&h](NavigationDirection direction) {
        static_cast<void>(h.router.route(Navigate{.window = kWindow, .direction = direction}));
        return h.router.focused();
    };
    EXPECT_EQ(press(NavigationDirection::Next), dialog.button(0).handle()) << "it goes around";
    EXPECT_EQ(press(NavigationDirection::Right), dialog.button(1).handle());
    EXPECT_EQ(press(NavigationDirection::Left), dialog.button(0).handle());
    static_cast<void>(h.router.route(coil::core::Cancel{.window = kWindow}));
    EXPECT_TRUE(dialog.isDismissed());
    EXPECT_EQ(dialog.choice(), std::nullopt);
}

TEST(AlertDialog, OnceRemovedTheWidgetsBehindWorkAgain) {
    Harness h;
    ASSERT_NE(h.dialog, nullptr);
    h.click(centre(h.dialog->okButton().bounds()));
    ASSERT_EQ(h.dismissals, 1);
    h.removeDialog();
    h.relayout(Size{.width = 600.0F, .height = 400.0F});
    h.click(kBehind);
    EXPECT_EQ(h.behindClicks, 1);
}

TEST(AlertDialog, ThePanelShrinksToFitASmallWindow) {
    Harness h;
    ASSERT_NE(h.dialog, nullptr);
    h.relayout(Size{.width = 200.0F, .height = 100.0F});
    // 24 margin on each side: 152 x 52, centred. Children keep inside the 112-wide interior.
    EXPECT_EQ(h.dialog->panelBounds(), rect(24, 24, 152, 52));
    EXPECT_LE(h.dialog->message().bounds().size.width, 112.0F);
    EXPECT_LE(h.dialog->okButton().bounds().right(), 156.0F);
}

TEST(AlertDialog, IsAnAutomationPanelNamedByItsTitle) {
    Harness h;
    ASSERT_NE(h.dialog, nullptr);
    EXPECT_EQ(h.dialog->automationSnapshot().info.role, AutomationRole::Panel);
    EXPECT_EQ(h.dialog->automationSnapshot().info.name, "Title");
    EXPECT_TRUE(h.dialog->automationSnapshot().info.state.enabled);
    h.click(centre(h.dialog->okButton().bounds()));
    EXPECT_FALSE(h.dialog->automationSnapshot().info.state.enabled);
}

} // namespace
