// ImageView: where each way of fitting puts the picture.
#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/widgets/image_view.hpp>

#include <gtest/gtest.h>

#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Rect;
using coil::foundation::Size;
using coil::render::DrawSurface;
using coil::widgets::ImageFit;
using coil::widgets::ImageView;
using coil::widgets::ImageViewStyle;
using coil::widgets::Picture;

/// 80 x 40 pixels at scale 2, so 40 x 20 DIPs.
constexpr Picture kPicture{
    .surface = {.value = 3}, .size = {.width = 80, .height = 40}, .pixelsPerDip = 2.0F};

/// What `view` draws of its picture in a window of `size`.
std::vector<DrawSurface> drawn(ImageView& view, Size size) {
    EXPECT_TRUE(layoutRoot(view, size).has_value());
    coil::render::DrawList list;
    view.paintTree(list);
    std::vector<DrawSurface> found;
    for (const auto& command : list.commands()) {
        if (const auto* surface = std::get_if<DrawSurface>(&command)) {
            found.push_back(*surface);
        }
    }
    return found;
}

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

TEST(ImageView, FitsThePictureInTheFourWays) {
    for (const auto& [fit, place] :
         std::vector<std::pair<ImageFit, Rect>>{{ImageFit::Contain, rect(0, 25, 100, 50)},
                                                {ImageFit::Cover, rect(-50, 0, 200, 100)},
                                                {ImageFit::Stretch, rect(0, 0, 100, 100)},
                                                {ImageFit::Natural, rect(30, 40, 40, 20)}}) {
        coil::core::UiContext context;
        ImageView view{context, "Bricks", ImageViewStyle{.fit = fit}};
        view.setPicture(kPicture);
        const std::vector<DrawSurface> shown = drawn(view, {.width = 100.0F, .height = 100.0F});
        ASSERT_EQ(shown.size(), 1U);
        EXPECT_EQ(shown.front().rect, place);
        EXPECT_EQ(shown.front().surface, kPicture.surface);
    }
}

TEST(ImageView, AsksForItsPicturesSizeAndDrawsNothingWithoutOne) {
    coil::core::UiContext context;
    ImageView view{context, "Bricks"};
    EXPECT_TRUE(drawn(view, {.width = 10.0F, .height = 10.0F}).empty());
    view.setPicture(kPicture);
    EXPECT_EQ(view.measure(coil::layout::BoxConstraints::unbounded()),
              (Size{.width = 40.0F, .height = 20.0F}));
}

TEST(ImageView, IsPaleWhileDisabledAndNamedForAutomation) {
    coil::core::UiContext context;
    ImageView view{context, "Bricks", ImageViewStyle{.disabledOpacity = 0.25F}};
    view.setPicture(kPicture);
    view.setEnabled(false);
    const std::vector<DrawSurface> shown = drawn(view, {.width = 40.0F, .height = 20.0F});
    ASSERT_EQ(shown.size(), 1U);
    EXPECT_EQ(shown.front().view.tint.a, 0.25F);
    EXPECT_EQ(view.automationSnapshot().info.role, coil::core::AutomationRole::Image);
    EXPECT_EQ(view.automationSnapshot().info.name, "Bricks");
}

} // namespace
