// Popup: where its box goes, inside its bounds or past them in a popup window of its own.
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/widgets/popup.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <optional>

namespace {

using coil::core::PopupRequest;
using coil::core::UiContext;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::widgets::Popup;
using coil::widgets::PopupStyle;

/// 60 x 40, with the box's padding of 10 around it.
class Content final : public coil::core::Widget {
public:
    explicit Content(UiContext& ui)
        : Widget(ui) {}

protected:
    [[nodiscard]] Size measureContent(const coil::layout::BoxConstraints& constraints) override {
        return constraints.constrain({.width = 60.0F, .height = 40.0F});
    }
};

/// A 200 x 100 popup, as over a window of that size.
struct Harness {
    explicit Harness(bool popupWindows) {
        if (popupWindows) {
            context.setPopupWindowsPossible(); // As a UiWindow does.
        }
        popup.setContent(std::make_unique<Content>(context));
    }

    void openAt(Rect anchor) {
        popup.openAt(anchor);
        EXPECT_TRUE(
            coil::layout::layoutRoot(popup, {.width = 200.0F, .height = 100.0F}).has_value());
    }

    UiContext context;
    Popup popup{context, PopupStyle{.padding = 10.0F, .gap = 4.0F}};
};

constexpr Rect kNearTheCorner{.origin = {.x = 170.0F, .y = 80.0F},
                              .size = {.width = 20.0F, .height = 10.0F}};

TEST(Popup, ABoxThatFitsStaysInsideAndAsksForNoWindow) {
    Harness h{true};
    h.openAt({.origin = {.x = 10.0F, .y = 10.0F}, .size = {.width = 20.0F, .height = 10.0F}});
    EXPECT_EQ(h.popup.boxBounds(), (Rect{.origin = {.x = 10.0F, .y = 24.0F},
                                         .size = {.width = 80.0F, .height = 60.0F}}));
    EXPECT_EQ(h.popup.popupRequest(), std::nullopt);
}

TEST(Popup, ABoxThatWouldCrossTheEdgeGoesPastItInAPopupWindow) {
    Harness h{true};
    h.openAt(kNearTheCorner);
    const Rect above{.origin = {.x = 170.0F, .y = 16.0F},
                     .size = {.width = 80.0F, .height = 60.0F}};
    EXPECT_EQ(h.popup.boxBounds(), above) << "above, where there is room, and past the right edge";
    EXPECT_EQ(h.popup.popupRequest(),
              (PopupRequest{.kind = coil::platform::PopupKind::Menu, .area = above}));
    EXPECT_EQ(h.popup.childAt(0).bounds(), (Rect{.origin = {.x = 180.0F, .y = 26.0F},
                                                 .size = {.width = 60.0F, .height = 40.0F}}));
    h.popup.close();
    EXPECT_EQ(h.popup.popupRequest(), std::nullopt) << "closed, it gives the window back";
}

TEST(Popup, WithRoomNeitherAboveNorBelowItGoesBelowPastTheBottom) {
    Harness h{true};
    h.openAt({.origin = {.x = 10.0F, .y = 40.0F}, .size = {.width = 20.0F, .height = 10.0F}});
    const Rect below{.origin = {.x = 10.0F, .y = 54.0F}, .size = {.width = 80.0F, .height = 60.0F}};
    EXPECT_EQ(h.popup.boxBounds(), below);
    EXPECT_EQ(h.popup.popupRequest(),
              (PopupRequest{.kind = coil::platform::PopupKind::Menu, .area = below}));
}

TEST(Popup, WithoutPopupWindowsTheBoxIsKeptInside) {
    Harness h{false};
    h.openAt(kNearTheCorner);
    EXPECT_EQ(h.popup.boxBounds(), (Rect{.origin = {.x = 120.0F, .y = 16.0F},
                                         .size = {.width = 80.0F, .height = 60.0F}}))
        << "above, and moved left to fit";
    EXPECT_EQ(h.popup.popupRequest(), std::nullopt);
}

} // namespace
