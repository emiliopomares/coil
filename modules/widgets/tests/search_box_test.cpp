// What a search finds, and the box it is typed in.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/search_box.hpp>
#include <coil/widgets/theme.hpp>

#include <gtest/gtest.h>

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

using coil::widgets::matchesSearch;
using coil::widgets::SearchBox;

TEST(MatchesSearch, FindsEveryWordInAnyOrderAndCase) {
    EXPECT_TRUE(matchesSearch("Rim Light", "light"));
    EXPECT_TRUE(matchesSearch("Rim Light", "GHT ri"));
    EXPECT_FALSE(matchesSearch("Rim Light", "light sun"));
    EXPECT_TRUE(matchesSearch("Rim Light", ""));
    EXPECT_TRUE(matchesSearch("Rim Light", "  rim  "));
    EXPECT_FALSE(matchesSearch("", "a"));
}

struct Harness {
    Harness() {
        auto made = SearchBox::create(context, engine, nullptr, theme.textFieldStyle(), "Search");
        EXPECT_TRUE(made.has_value());
        box = &root.addChild(std::move(made).value_or(nullptr));
        box->setOnChange([this](const std::string& text) { changes.push_back(text); });
        EXPECT_TRUE(coil::layout::layoutRoot(root, {.width = 200.0F, .height = 24.0F}).has_value());
    }

    void click(Point at) {
        static_cast<void>(router.route(coil::core::PointerDown{
            .button = coil::platform::PointerButton::Primary, .position = at}));
        static_cast<void>(router.route(coil::core::PointerUp{
            .button = coil::platform::PointerButton::Primary, .position = at}));
    }

    void type(const std::string& text) {
        static_cast<void>(router.route(coil::core::TextInput{.text = text}));
    }

    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    coil::widgets::Theme theme{.font = engine.addFont({})};
    coil::widgets::Panel root{context};
    coil::core::IntentRouter router{context, root.handle()};
    SearchBox* box = nullptr;
    std::vector<std::string> changes;
};

TEST(SearchBox, EveryChangeIsReportedAsItIsTyped) {
    Harness h;
    h.click(centre(h.box->bounds()));
    h.type("s");
    h.type("u");
    EXPECT_EQ(h.changes, (std::vector<std::string>{"s", "su"}));
}

TEST(SearchBox, TheCrossEmptiesItAndIsOnlyThereWithText) {
    Harness h;
    EXPECT_FALSE(h.box->clearBounds().has_value());
    h.click(centre(h.box->bounds()));
    h.type("sun");
    const Rect cross = h.box->clearBounds().value_or(Rect{});
    EXPECT_EQ(cross.right(), 200.0F);
    h.click(centre(cross));
    EXPECT_EQ(h.box->text(), "");
    EXPECT_EQ(h.changes.back(), "");
    EXPECT_FALSE(h.box->clearBounds().has_value());
}

TEST(SearchBox, EscapeEmptiesItEvenAfterEnterAndThenGoesOn) {
    Harness h;
    h.click(centre(h.box->bounds()));
    h.type("sun");
    static_cast<void>(h.router.route(coil::core::Activate{}));
    EXPECT_TRUE(h.router.route(coil::core::Cancel{}).isHandled());
    EXPECT_EQ(h.changes, (std::vector<std::string>{"sun", ""}));
    EXPECT_FALSE(h.router.route(coil::core::Cancel{}).isHandled());
}

} // namespace
