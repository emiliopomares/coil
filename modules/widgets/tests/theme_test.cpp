// Theme: every style takes its text and colours from the one set.
#include <coil/render/color.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/theme.hpp>

#include <gtest/gtest.h>

#include <array>

namespace {

using coil::render::Color;
using coil::widgets::TextStyle;
using coil::widgets::Theme;

TEST(Theme, EveryStyleUsesItsFontSizeAndTextColour) {
    const Color ink = Color::fromHex(0x123456FFU);
    const Theme theme{.font = {.value = 9}, .fontSize = 21.0F, .text = ink};
    const TextStyle expected{.font = {.value = 9}, .size = 21.0F, .color = ink};
    for (const TextStyle& style : std::array{
             theme.textStyle(), theme.buttonStyle().text, theme.dropdownStyle().text,
             theme.menuStyle().text, theme.menuStripStyle().text, theme.tooltipStyle().text,
             theme.treeStyle().text, theme.dialogStyle().button.text, theme.textFieldStyle().text,
             theme.timelineStyle().text, theme.inspectorStyle().tree.text}) {
        EXPECT_EQ(style, expected);
    }
}

TEST(Theme, TitlesAndAsidesHaveTheirOwnColours) {
    const Theme theme{.font = {.value = 9}, .text = Color::fromHex(0x123456FFU)};
    EXPECT_EQ(theme.dialogStyle().message, theme.dimTextStyle());
    EXPECT_EQ(theme.primaryButtonStyle().text.color, theme.onAccent);
    EXPECT_EQ(theme.graphCanvasStyle().text, theme.dimTextStyle());
    EXPECT_EQ(theme.graphCanvasStyle().title, theme.text);
    EXPECT_EQ(theme.curveEditorStyle().text.color, theme.dimTextStyle().color);
}

TEST(Theme, OneAccentReachesButtonsAndMenus) {
    const Color gold = Color::fromHex(0xF2C230FFU);
    const Theme theme{.font = {}, .accent = gold};
    EXPECT_EQ(theme.primaryButtonStyle().normal, gold);
    EXPECT_EQ(theme.menuStyle().highlightedRow, gold);
    EXPECT_NE(theme.buttonStyle().normal, gold);
}

} // namespace
