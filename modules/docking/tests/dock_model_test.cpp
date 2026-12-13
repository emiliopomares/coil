// DockModel: tab stacks as plain data (SPEC-0053 AC1-AC3).
#include <coil/docking/dock_model.hpp>
#include <coil/foundation/error.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace coil::docking {

namespace {

constexpr ScreenRect kRect{.origin = {.x = 300, .y = 200}, .size = {.width = 400, .height = 300}};

/// A model with one docked stack of three panels A, B, C (A active), and a second, empty one.
struct Three {
    Three() {
        a = model.addPanel(first, "A").value_or(PanelId{});
        b = model.addPanel(first, "B").value_or(PanelId{});
        c = model.addPanel(first, "C").value_or(PanelId{});
    }

    [[nodiscard]] std::vector<PanelId> panelsOf(StackId stack) const {
        const TabStack* found = model.stack(stack);
        return found == nullptr ? std::vector<PanelId>{} : found->panels;
    }

    [[nodiscard]] std::optional<PanelId> active(StackId stack) const {
        return model.activePanel(stack);
    }

    DockModel model;
    StackId first = model.addStack();
    StackId second = model.addStack();
    PanelId a;
    PanelId b;
    PanelId c;
};

[[nodiscard]] bool failsWith(const foundation::Expected<void>& result, foundation::ErrorCode code) {
    return !result.has_value() && result.error().code() == code;
}

TEST(DockModel, AddsStacksAndPanelsWithFreshIds) {
    const Three t;
    EXPECT_EQ(t.first, StackId{1});
    EXPECT_EQ(t.second, StackId{2});
    EXPECT_EQ(t.panelsOf(t.first), (std::vector{PanelId{1}, PanelId{2}, PanelId{3}}));
    EXPECT_EQ(t.active(t.first), t.a) << "the first panel of an empty stack becomes active";
    EXPECT_EQ(t.active(t.second), std::nullopt);
    EXPECT_EQ(t.model.stackOf(t.b), t.first);
    ASSERT_NE(t.model.panel(t.c), nullptr);
    EXPECT_EQ(t.model.panel(t.c)->title, "C");
    EXPECT_FALSE(t.model.stack(t.first)->floating.has_value());

    DockModel model;
    EXPECT_FALSE(model.addPanel(StackId{7}, "X").has_value());
    EXPECT_TRUE(model.panels().empty());
}

TEST(DockModel, AC1_MoveWithinAStackReordersAndActivates) {
    Three t;
    ASSERT_TRUE(t.model.move(t.a, t.first, 2).has_value());
    EXPECT_EQ(t.panelsOf(t.first), (std::vector{t.b, t.c, t.a}));
    EXPECT_EQ(t.active(t.first), t.a);

    ASSERT_TRUE(t.model.move(t.c, t.first, 0).has_value());
    EXPECT_EQ(t.panelsOf(t.first), (std::vector{t.c, t.b, t.a}));
    EXPECT_EQ(t.active(t.first), t.c);

    ASSERT_TRUE(t.model.activate(t.b).has_value());
    EXPECT_EQ(t.active(t.first), t.b);
}

TEST(DockModel, AC1_BadMovesChangeNothing) {
    Three t;
    EXPECT_TRUE(failsWith(t.model.move(t.a, t.first, 3), foundation::ErrorCode::InvalidArgument))
        << "within a stack of three, index 2 is the last slot";
    EXPECT_TRUE(failsWith(t.model.move(t.a, t.second, 1), foundation::ErrorCode::InvalidArgument));
    EXPECT_TRUE(failsWith(t.model.move(PanelId{99}, t.first, 0), foundation::ErrorCode::NotFound));
    EXPECT_TRUE(failsWith(t.model.move(t.a, StackId{99}, 0), foundation::ErrorCode::NotFound));
    EXPECT_TRUE(failsWith(t.model.activate(PanelId{99}), foundation::ErrorCode::NotFound));
    EXPECT_EQ(t.panelsOf(t.first), (std::vector{t.a, t.b, t.c}));
    EXPECT_EQ(t.active(t.first), t.a);
    EXPECT_TRUE(t.panelsOf(t.second).empty());
}

TEST(DockModel, AC2_MovingToAnotherStackKeepsBothActiveIndicesValid) {
    Three t;
    ASSERT_TRUE(t.model.activate(t.c).has_value());
    ASSERT_TRUE(t.model.move(t.c, t.second, 0).has_value());
    EXPECT_EQ(t.panelsOf(t.first), (std::vector{t.a, t.b}));
    EXPECT_EQ(t.active(t.first), t.b) << "the active last tab left: the one before takes over";
    EXPECT_EQ(t.panelsOf(t.second), (std::vector{t.c}));
    EXPECT_EQ(t.active(t.second), t.c);

    ASSERT_TRUE(t.model.activate(t.b).has_value());
    ASSERT_TRUE(t.model.move(t.a, t.second, 1).has_value());
    EXPECT_EQ(t.active(t.first), t.b) << "a tab before the active one left: still the same panel";
    EXPECT_EQ(t.panelsOf(t.second), (std::vector{t.c, t.a}));
    EXPECT_EQ(t.active(t.second), t.a);

    ASSERT_TRUE(t.model.move(t.b, t.second, 0).has_value());
    EXPECT_TRUE(t.panelsOf(t.first).empty());
    EXPECT_NE(t.model.stack(t.first), nullptr) << "a docked stack stays when emptied";
    EXPECT_EQ(t.active(t.first), std::nullopt);
}

TEST(DockModel, AC2_ActiveMiddleTabLeavingHandsOverToTheNextOne) {
    Three t;
    ASSERT_TRUE(t.model.activate(t.b).has_value());
    ASSERT_TRUE(t.model.move(t.b, t.second, 0).has_value());
    EXPECT_EQ(t.active(t.first), t.c);
}

TEST(DockModel, AC2_AFloatingStackLeftEmptyIsRemoved) {
    Three t;
    const foundation::Expected<StackId> floating = t.model.detach(t.b, kRect);
    ASSERT_TRUE(floating.has_value());
    ASSERT_TRUE(t.model.move(t.c, *floating, 1).has_value());
    EXPECT_EQ(t.panelsOf(*floating), (std::vector{t.b, t.c}));

    ASSERT_TRUE(t.model.move(t.b, t.first, 0).has_value());
    ASSERT_TRUE(t.model.move(t.c, t.first, 2).has_value());
    EXPECT_EQ(t.model.stack(*floating), nullptr);
    EXPECT_EQ(t.model.stacks().size(), 2U);
    EXPECT_EQ(t.panelsOf(t.first), (std::vector{t.b, t.a, t.c}));
}

TEST(DockModel, AC2_ReorderingALoneFloatingTabKeepsItsStack) {
    Three t;
    const StackId floating = t.model.detach(t.a, kRect).value_or(StackId{});
    ASSERT_TRUE(t.model.move(t.a, floating, 0).has_value());
    ASSERT_NE(t.model.stack(floating), nullptr);
    EXPECT_EQ(t.panelsOf(floating), (std::vector{t.a}));
}

TEST(DockModel, AC3_DetachMakesAFloatingStackOfThatPanel) {
    Three t;
    const foundation::Expected<StackId> floating = t.model.detach(t.a, kRect);
    ASSERT_TRUE(floating.has_value());
    EXPECT_EQ(*floating, StackId{3});
    const TabStack* stack = t.model.stack(*floating);
    ASSERT_NE(stack, nullptr);
    EXPECT_EQ(stack->panels, (std::vector{t.a}));
    EXPECT_EQ(stack->floating, kRect);
    EXPECT_EQ(t.active(*floating), t.a);
    EXPECT_EQ(t.panelsOf(t.first), (std::vector{t.b, t.c}));
    EXPECT_EQ(t.active(t.first), t.b);

    constexpr ScreenRect kMoved{.origin = {.x = 10, .y = 20}, .size = kRect.size};
    ASSERT_TRUE(t.model.setFloatingRect(*floating, kMoved).has_value());
    EXPECT_EQ(t.model.stack(*floating)->floating, kMoved);
    EXPECT_TRUE(failsWith(t.model.setFloatingRect(t.first, kMoved),
                          foundation::ErrorCode::InvalidArgument));
}

TEST(DockModel, AC3_TheOnlyPanelOfAFloatingStackCannotBeDetached) {
    Three t;
    const StackId floating = t.model.detach(t.a, kRect).value_or(StackId{});
    const foundation::Expected<StackId> again = t.model.detach(t.a, kRect);
    ASSERT_FALSE(again.has_value());
    EXPECT_EQ(again.error().code(), foundation::ErrorCode::InvalidArgument);
    EXPECT_EQ(t.model.stacks().size(), 3U);
    EXPECT_EQ(t.panelsOf(floating), (std::vector{t.a}));

    ASSERT_TRUE(t.model.move(t.b, floating, 1).has_value());
    EXPECT_TRUE(t.model.detach(t.a, kRect).has_value()) << "with company it can be torn off";

    const foundation::Expected<StackId> unknown = t.model.detach(PanelId{99}, kRect);
    ASSERT_FALSE(unknown.has_value());
    EXPECT_EQ(unknown.error().code(), foundation::ErrorCode::NotFound);
}

TEST(DockModel, CloseRemovesThePanelAndAnEmptiedFloatingStack) {
    Three t;
    const StackId floating = t.model.detach(t.c, kRect).value_or(StackId{});
    ASSERT_TRUE(t.model.close(t.c).has_value());
    EXPECT_EQ(t.model.panel(t.c), nullptr);
    EXPECT_EQ(t.model.stack(floating), nullptr);
    ASSERT_TRUE(t.model.close(t.a).has_value());
    EXPECT_EQ(t.panelsOf(t.first), (std::vector{t.b}));
    EXPECT_EQ(t.active(t.first), t.b);
    EXPECT_TRUE(failsWith(t.model.close(t.a), foundation::ErrorCode::NotFound));
}

} // namespace

} // namespace coil::docking
