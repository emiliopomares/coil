// The way to where the user is, as parts to click.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/breadcrumbs.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/theme.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;

Point centre(Rect rect) {
    return {.x = rect.left() + (rect.size.width / 2.0F),
            .y = rect.top() + (rect.size.height / 2.0F)};
}

using coil::widgets::Breadcrumbs;

struct Harness {
    explicit Harness(float width) {
        auto made = Breadcrumbs::create(context, engine, theme.breadcrumbsStyle(),
                                        {"content", "Textures", "Wood", "Old"});
        EXPECT_TRUE(made.has_value());
        crumbs = &root.addChild(std::move(made).value_or(nullptr));
        crumbs->setOnSelect([this](std::size_t part) { chosen.push_back(part); });
        layOut(width);
    }

    void layOut(float width) {
        EXPECT_TRUE(coil::layout::layoutRoot(root, {.width = width, .height = 24.0F}).has_value());
    }

    void clickPart(std::size_t part) { click(centre(crumbs->partBounds(part).value_or(Rect{}))); }

    void click(Point at) {
        static_cast<void>(router.route(coil::core::PointerDown{
            .button = coil::platform::PointerButton::Primary, .position = at}));
        static_cast<void>(router.route(coil::core::PointerUp{
            .button = coil::platform::PointerButton::Primary, .position = at}));
    }

    void navigate(coil::core::NavigationDirection direction) {
        static_cast<void>(router.route(coil::core::Navigate{.direction = direction}));
    }

    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    coil::widgets::Theme theme{.font = engine.addFont({})};
    coil::widgets::Panel root{context};
    coil::core::IntentRouter router{context, root.handle()};
    Breadcrumbs* crumbs = nullptr;
    std::vector<std::size_t> chosen;
};

TEST(Breadcrumbs, AClickOnAPartGoesThereButNotOnTheLastOne) {
    Harness h{1000.0F};
    EXPECT_FALSE(h.crumbs->restBounds().has_value());
    h.clickPart(1);
    h.clickPart(3);
    h.clickPart(0);
    EXPECT_EQ(h.chosen, (std::vector<std::size_t>{1, 0}));
}

TEST(Breadcrumbs, TheOuterPartsGiveWayWhereThereIsNoRoom) {
    Harness h{1000.0F};
    // Room for the last two and the "…", but not for a third.
    const float from = h.crumbs->partBounds(2).value_or(Rect{}).left();
    const float to = h.crumbs->partBounds(3).value_or(Rect{}).right();
    h.layOut(to - from + 40.0F);
    EXPECT_FALSE(h.crumbs->partBounds(1).has_value());
    ASSERT_TRUE(h.crumbs->partBounds(2).has_value());
    const Rect rest = h.crumbs->restBounds().value_or(Rect{});
    EXPECT_EQ(rest.left(), 0.0F);
    EXPECT_LT(rest.right(), h.crumbs->partBounds(2).value_or(Rect{}).left());
    h.click(centre(rest));
    EXPECT_EQ(h.chosen, (std::vector<std::size_t>{1})) << "the innermost that gave way";
    h.layOut(10.0F);
    EXPECT_TRUE(h.crumbs->partBounds(3).has_value()) << "the last part always shows";
}

TEST(Breadcrumbs, TheKeysChooseAPart) {
    Harness h{1000.0F};
    h.clickPart(3); // Takes the focus.
    h.navigate(coil::core::NavigationDirection::Left);
    h.navigate(coil::core::NavigationDirection::Left);
    static_cast<void>(h.router.route(coil::core::Activate{}));
    EXPECT_EQ(h.chosen, (std::vector<std::size_t>{1}));
}

TEST(Breadcrumbs, NewPartsTakeThePlaceOfTheOldOnes) {
    Harness h{1000.0F};
    ASSERT_TRUE(h.crumbs->setParts({"content"}).has_value());
    h.layOut(1000.0F);
    EXPECT_FALSE(h.crumbs->partBounds(1).has_value());
    h.clickPart(0);
    EXPECT_TRUE(h.chosen.empty());
}

} // namespace
