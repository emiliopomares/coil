// Visibility and enabled state: what they do to layout, drawing, hits, focus, intents and the
// automation tree, for a widget and everything in it.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/testing/recording_widget.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace {

using coil::core::Activate;
using coil::core::AutomationNode;
using coil::core::IntentRouter;
using coil::core::PointerDown;
using coil::core::PointerUp;
using coil::core::Reply;
using coil::core::UiContext;
using coil::core::Visibility;
using coil::core::Widget;
using coil::core::testing::addRecordingChild;
using coil::core::testing::DeliveryLog;
using coil::core::testing::RecordingWidget;
using coil::foundation::ErrorCode;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::layout::BoxConstraints;
using coil::layout::ModifierChain;
using coil::platform::PointerId;

constexpr PointerId kMouse{.value = 1};
constexpr Point kInside{.x = 10.0F, .y = 10.0F};

/// Fills itself and counts how often it is told that its enabled state changed.
class Probe final : public Widget {
public:
    explicit Probe(UiContext& context)
        : Widget(context) {}

    [[nodiscard]] int changes() const { return m_changes; }

protected:
    void enabledChanged() override { ++m_changes; }

    void paint(coil::render::Painter& painter) const override {
        painter.fillRect(bounds(), coil::render::Color::fromHex(0xFF0000FFU));
    }

private:
    int m_changes = 0;
};

ModifierChain sized(float width, float height) {
    return ModifierChain{}.then(coil::layout::size({.width = width, .height = height}));
}

/// root > group > leaf, all filling 100 x 100.
struct Tree {
    UiContext context;
    DeliveryLog log;
    RecordingWidget root{context, "root", log};
    RecordingWidget& group = addRecordingChild(root, "group", log);
    RecordingWidget& leaf = addRecordingChild(group, "leaf", log);
    IntentRouter router{context, root.handle()};

    Tree() { EXPECT_TRUE(layoutRoot(root, {.width = 100.0F, .height = 100.0F}).has_value()); }

    /// Who received `intent`, in order, hover and focus aside.
    std::vector<std::string> receivers(const coil::core::Intent& intent) {
        log.clear();
        static_cast<void>(router.route(intent));
        std::vector<std::string> names;
        for (const auto& delivery : log) {
            if (delivery.type == coil::core::testing::intentName(intent)) {
                names.push_back(delivery.receiver);
            }
        }
        return names;
    }
};

using Names = std::vector<std::string>;

TEST(WidgetEnabled, ADisabledWidgetLetsIntentsPassToItsAncestors) {
    Tree tree;
    const PointerDown down{.window = {}, .pointer = kMouse, .position = kInside, .modifiers = {}};
    EXPECT_EQ(tree.receivers(down), (Names{"leaf", "group", "root"}));
    tree.leaf.setEnabled(false);
    EXPECT_EQ(tree.receivers(down), (Names{"group", "root"}));
    tree.leaf.setEnabled(true);
    tree.group.setEnabled(false);
    EXPECT_FALSE(tree.leaf.isEnabled());
    EXPECT_EQ(tree.receivers(down), (Names{"root"})) << "the leaf is disabled through the group";
}

TEST(WidgetEnabled, ADisabledWidgetKeepsWhatItsCapturedPointerDoes) {
    Tree tree;
    tree.leaf.setReply<PointerDown>(Reply::handled().capturePointer());
    static_cast<void>(tree.router.route(
        PointerDown{.window = {}, .pointer = kMouse, .position = kInside, .modifiers = {}}));
    tree.leaf.setEnabled(false);
    EXPECT_EQ(
        tree.receivers(PointerUp{.window = {}, .pointer = kMouse, .position = kInside}).front(),
        "leaf");
    EXPECT_EQ(tree.router.captor(kMouse), coil::core::WidgetHandle{});
}

TEST(WidgetEnabled, TellsExactlyTheWidgetsWhoseStateChanged) {
    UiContext context;
    Probe root{context};
    Probe& child = root.addChild(std::make_unique<Probe>(context));
    Probe& grandchild = child.addChild(std::make_unique<Probe>(context));
    grandchild.setEnabled(false);
    EXPECT_EQ(grandchild.changes(), 1);
    root.setEnabled(false);
    root.setEnabled(false);
    EXPECT_EQ(root.changes(), 1);
    EXPECT_EQ(child.changes(), 1);
    EXPECT_EQ(grandchild.changes(), 1) << "it was disabled already";
    grandchild.setEnabled(true);
    EXPECT_EQ(grandchild.changes(), 1) << "still disabled through the root";

    // Leaving and entering a disabled parent is a change too.
    const std::unique_ptr<Widget> taken = root.takeChild(child);
    EXPECT_TRUE(grandchild.isEnabled());
    EXPECT_EQ(child.changes(), 2);
    EXPECT_EQ(grandchild.changes(), 2);
    const Probe& late = root.addChild(std::make_unique<Probe>(context));
    EXPECT_EQ(late.changes(), 1);
}

TEST(WidgetEnabled, DisabledAndHiddenWidgetsTakeNoFocus) {
    Tree tree;
    tree.leaf.setFocusable(true);
    tree.group.setEnabled(false);
    EXPECT_EQ(tree.router.setFocus(tree.leaf.handle()).error().code(), ErrorCode::InvalidArgument);
    tree.group.setEnabled(true);
    tree.group.setVisibility(Visibility::Hidden);
    EXPECT_EQ(tree.router.setFocus(tree.leaf.handle()).error().code(), ErrorCode::InvalidArgument);
    tree.group.setVisibility(Visibility::Visible);
    EXPECT_TRUE(tree.router.setFocus(tree.leaf.handle()).has_value());
    EXPECT_EQ(tree.receivers(Activate{}), (Names{"leaf", "group", "root"}));
}

TEST(WidgetVisibility, AHiddenFocusReceivesNothingUntilItShows) {
    Tree tree;
    tree.leaf.setFocusable(true);
    ASSERT_TRUE(tree.router.setFocus(tree.leaf.handle()).has_value());
    tree.group.setVisibility(Visibility::Hidden);
    EXPECT_TRUE(tree.receivers(Activate{}).empty());
    EXPECT_EQ(tree.router.focused(), coil::core::WidgetHandle{});
    tree.group.setVisibility(Visibility::Visible);
    EXPECT_EQ(tree.router.focused(), tree.leaf.handle());
    tree.group.setVisibility(Visibility::Hidden);
    tree.log.clear();
    tree.router.clearFocus();
    ASSERT_EQ(tree.log.size(), 1U);
    EXPECT_EQ(tree.log.front().type, "FocusLost");
}

TEST(WidgetVisibility, HiddenWidgetsAreNeitherDrawnNorHit) {
    UiContext context;
    Probe root{context};
    Probe& child = root.addChild(std::make_unique<Probe>(context));
    const auto fills = [&root] {
        coil::render::DrawList list;
        root.paintTree(list);
        return std::ranges::count_if(list.commands(), [](const auto& command) {
            return std::holds_alternative<coil::render::FillRect>(command);
        });
    };
    ASSERT_TRUE(layoutRoot(root, {.width = 50.0F, .height = 50.0F}).has_value());
    EXPECT_EQ(fills(), 2);
    EXPECT_EQ(root.findWidgetAt(kInside), &child);
    for (const Visibility gone : {Visibility::Hidden, Visibility::Collapsed}) {
        child.setVisibility(gone);
        EXPECT_EQ(fills(), 1);
        EXPECT_EQ(root.findWidgetAt(kInside), &root);
        EXPECT_FALSE(child.isVisible());
    }
}

TEST(WidgetVisibility, OnlyCollapsedGivesUpItsSpace) {
    UiContext context;
    Probe root{context};
    Probe& child = root.addChild(std::make_unique<Probe>(context));
    ASSERT_TRUE(child.setModifiers(sized(30.0F, 20.0F)).has_value());
    const Size full{.width = 30.0F, .height = 20.0F};
    EXPECT_EQ(root.measure(BoxConstraints::unbounded()), full);
    child.setVisibility(Visibility::Hidden);
    EXPECT_EQ(root.measure(BoxConstraints::unbounded()), full);
    child.setVisibility(Visibility::Collapsed);
    EXPECT_EQ(root.measure(BoxConstraints::unbounded()), (Size{}));
}

TEST(WidgetState, TheAutomationTreeReportsBoth) {
    Tree tree;
    tree.group.setEnabled(false);
    tree.group.setVisibility(Visibility::Hidden);
    const AutomationNode root = tree.root.automationSnapshot();
    EXPECT_TRUE(root.info.state.enabled);
    EXPECT_FALSE(root.info.state.hidden);
    const AutomationNode& leaf = root.children.front().children.front();
    EXPECT_FALSE(leaf.info.state.enabled);
    EXPECT_TRUE(leaf.info.state.hidden);
}

} // namespace
