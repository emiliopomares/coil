// parseMarkup and RichLabel. A character of the fake font at size 20 is 10 wide and 20 high.
#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/render/color.hpp>
#include <coil/render/rich_text.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/rich_label.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using coil::render::Color;
using coil::render::TextSpan;
using coil::render::testing::FakeTextEngine;
using coil::widgets::parseMarkup;
using coil::widgets::RichLabel;
using coil::widgets::RichStyles;
using coil::widgets::TextStyle;

struct Styles {
    FakeTextEngine engine;
    TextStyle base{.font = engine.addFont({}), .size = 20.0F, .color = Color::fromHex(0xFFFFFFFFU)};
    TextStyle key{.font = base.font, .size = 20.0F, .color = Color::fromHex(0xF2C230FFU)};
    TextStyle dim{.font = base.font, .size = 10.0F, .color = Color::fromHex(0x9A9AA6FFU)};
    RichStyles named{{"key", key}, {"dim", dim}};

    [[nodiscard]] static TextSpan span(std::string text, const TextStyle& style) {
        return TextSpan{
            .text = std::move(text), .font = style.font, .size = style.size, .color = style.color};
    }
};

TEST(RichMarkup, TextBetweenATagAndItsEndIsInTheStyleItNames) {
    const Styles s;
    EXPECT_EQ(parseMarkup("Press <key>Cmd+E</> to export", s.base, s.named),
              (std::vector<TextSpan>{Styles::span("Press ", s.base), Styles::span("Cmd+E", s.key),
                                     Styles::span(" to export", s.base)}));
}

TEST(RichMarkup, TagsThatNameNoStyleAreText) {
    const Styles s;
    EXPECT_EQ(parseMarkup("a <b>c</> d </>", s.base, s.named),
              std::vector<TextSpan>{Styles::span("a <b>c</> d </>", s.base)});
    EXPECT_EQ(parseMarkup("1 < 2 <key", s.base, s.named),
              std::vector<TextSpan>{Styles::span("1 < 2 <key", s.base)});
}

TEST(RichMarkup, ATagInsideAStyleEndsIt) {
    const Styles s;
    EXPECT_EQ(parseMarkup("<key>1<dim>2</>3", s.base, s.named),
              (std::vector<TextSpan>{Styles::span("1", s.key), Styles::span("2", s.dim),
                                     Styles::span("3", s.base)}));
}

TEST(RichLabel, WrapsAtItsWidthAndReadsAsItsText) {
    const Styles s;
    coil::core::UiContext context;
    auto made = RichLabel::create(context, s.engine, s.base, s.named, "one two <key>three</>");
    ASSERT_TRUE(made.has_value());
    RichLabel& label = **made;
    ASSERT_TRUE(coil::layout::layoutRoot(label, {.width = 80.0F, .height = 40.0F}).has_value());
    ASSERT_EQ(label.lines().lines.size(), 2U);
    EXPECT_EQ(label.lines().lines.back().runs.front().color, s.key.color);
    const coil::core::AutomationInfo info = label.automationSnapshot().info;
    EXPECT_EQ(info.role, coil::core::AutomationRole::Label);
    EXPECT_EQ(info.name, "one two three");
    ASSERT_TRUE(coil::layout::layoutRoot(label, {.width = 200.0F, .height = 40.0F}).has_value());
    EXPECT_EQ(label.lines().lines.size(), 1U) << "with room again, one line";
}

TEST(RichLabel, MarkupThatCannotBeShownChangesNothing) {
    const Styles s;
    coil::core::UiContext context;
    auto made = RichLabel::create(context, s.engine, s.base, s.named, "<key>ok</>");
    ASSERT_TRUE(made.has_value());
    EXPECT_FALSE((*made)->setMarkup("\xFF").has_value());
    EXPECT_EQ((*made)->text(), "ok");
    EXPECT_FALSE(RichLabel::create(context, s.engine, s.base, s.named, "<dim>\xFF</>").has_value());
}

} // namespace
