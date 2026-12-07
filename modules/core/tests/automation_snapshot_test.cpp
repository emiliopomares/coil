// SPEC-0039: automation nodes and tree snapshot.
#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

namespace coil::foundation {
inline namespace {

// Readable failure messages (test-only; GoogleTest uses operator<<).
std::ostream& operator<<(std::ostream& os, Rect rect) {
    return os << "(" << rect.origin.x << ", " << rect.origin.y << ", " << rect.size.width << ", "
              << rect.size.height << ")";
}

} // namespace
} // namespace coil::foundation

namespace coil::core {
inline namespace {

std::ostream& operator<<(std::ostream& os, const AutomationId& id) {
    return os << "\"" << id.value() << "\"";
}

} // namespace
} // namespace coil::core

namespace {

using coil::ErrorCode;
using coil::Expected;
using coil::core::AutomationId;
using coil::core::AutomationInfo;
using coil::core::AutomationNode;
using coil::core::AutomationRole;
using coil::core::AutomationState;
using coil::core::AutomationValue;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::layoutRoot;

Size dims(float width, float height) {
    return Size{.width = width, .height = height};
}

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// A widget with the default automation info.
class Probe final : public Widget {
public:
    explicit Probe(UiContext& ui)
        : Widget(ui) {}
};

/// The info a Knob describes itself with.
AutomationInfo knobInfo(bool sensitive) {
    return AutomationInfo{
        .role = AutomationRole::Slider,
        .name = "Volume",
        .description = "Master volume",
        .value = AutomationValue{0.5},
        .state = AutomationState{.enabled = true, .selected = true, .sensitive = sensitive},
        .actions = {"increment", "decrement"},
    };
}

/// A slider-like widget that describes itself (rule 1).
class Knob final : public Widget {
public:
    explicit Knob(UiContext& ui, bool sensitive = false)
        : Widget(ui)
        , m_sensitive{sensitive} {}

protected:
    [[nodiscard]] AutomationInfo automationInfo() const override { return knobInfo(m_sensitive); }

private:
    bool m_sensitive;
};

/// Sets `widget`'s id segment, failing the test if it is rejected.
template <typename W>
W& named(W& widget, std::string_view segment) {
    const Expected<void> result = widget.setAutomationId(segment);
    EXPECT_TRUE(result.has_value()) << "setAutomationId(\"" << segment << "\") failed";
    return widget;
}

/// The ids of `node`'s children, in order.
std::vector<std::string> childIds(const AutomationNode& node) {
    std::vector<std::string> ids;
    ids.reserve(node.children.size());
    for (const AutomationNode& child : node.children) {
        ids.push_back(child.id.value());
    }
    return ids;
}

/// `setAutomationId(segment)` failed with InvalidArgument.
::testing::AssertionResult rejects(Widget& widget, std::string_view segment) {
    const Expected<void> result = widget.setAutomationId(segment);
    if (result.has_value()) {
        return ::testing::AssertionFailure() << "\"" << segment << "\" was accepted";
    }
    if (result.error().code() != ErrorCode::InvalidArgument) {
        return ::testing::AssertionFailure() << "\"" << segment << "\" failed with the wrong code";
    }
    return ::testing::AssertionSuccess();
}

TEST(AutomationSnapshot, AC1_DefaultNode) {
    UiContext ui;
    Probe probe{ui};
    ASSERT_TRUE(layoutRoot(probe, dims(200.0F, 100.0F)).has_value());
    const AutomationNode node = probe.automationSnapshot();
    EXPECT_EQ(node.id.value(), "group#0");
    EXPECT_EQ(node.info.role, AutomationRole::Group);
    EXPECT_TRUE(node.info.name.empty());
    EXPECT_TRUE(node.info.description.empty());
    EXPECT_TRUE(std::holds_alternative<std::monostate>(node.info.value));
    EXPECT_EQ(node.info.state, AutomationState{});
    EXPECT_TRUE(node.info.actions.empty());
    EXPECT_EQ(node.bounds, rect(0.0F, 0.0F, 200.0F, 100.0F));
    EXPECT_EQ(node.widget, probe.handle());
    EXPECT_TRUE(node.children.empty());
}

TEST(AutomationSnapshot, AC2_WidgetDescribesItself) {
    UiContext ui;
    const Knob knob{ui};
    const AutomationNode node = knob.automationSnapshot();
    const AutomationInfo expected = knobInfo(false);
    EXPECT_EQ(node.info.role, expected.role);
    EXPECT_EQ(node.info.name, expected.name);
    EXPECT_EQ(node.info.description, expected.description);
    EXPECT_EQ(node.info.value, expected.value);
    EXPECT_EQ(node.info.state, expected.state);
    EXPECT_EQ(node.info.actions, expected.actions);
}

TEST(AutomationSnapshot, AC3_ExplicitIdsFormAPath) {
    UiContext ui;
    Probe dialog{ui};
    static_cast<void>(named(dialog, "dialog"));
    Probe& buttons = named(dialog.addChild(std::make_unique<Probe>(ui)), "buttons");
    static_cast<void>(named(buttons.addChild(std::make_unique<Probe>(ui)), "ok"));
    const AutomationNode root = dialog.automationSnapshot();
    EXPECT_EQ(root.id.value(), "dialog");
    ASSERT_EQ(root.children.size(), 1U);
    EXPECT_EQ(root.children.at(0).id.value(), "dialog/buttons");
    ASSERT_EQ(root.children.at(0).children.size(), 1U);
    EXPECT_EQ(root.children.at(0).children.at(0).id.value(), "dialog/buttons/ok");
}

TEST(AutomationSnapshot, AC4_DerivedSegments) {
    UiContext ui;
    Probe dialog{ui};
    static_cast<void>(named(dialog, "dialog"));
    static_cast<void>(dialog.addChild(std::make_unique<Probe>(ui)));
    Knob& knob = dialog.addChild(std::make_unique<Knob>(ui));
    static_cast<void>(named(knob.addChild(std::make_unique<Probe>(ui)), "ok"));
    static_cast<void>(named(dialog.addChild(std::make_unique<Probe>(ui)), "ok"));
    const AutomationNode root = dialog.automationSnapshot();
    EXPECT_EQ(childIds(root),
              (std::vector<std::string>{"dialog/group#0", "dialog/slider#1", "dialog/ok"}));
    ASSERT_EQ(root.children.size(), 3U);
    EXPECT_EQ(childIds(root.children.at(1)), std::vector<std::string>{"dialog/slider#1/ok"});
}

TEST(AutomationSnapshot, AC5_IdsAreUniqueAndValidated) {
    UiContext ui;
    Probe dialog{ui};
    static_cast<void>(named(dialog, "dialog"));
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(named(dialog.addChild(std::make_unique<Probe>(ui)), "ok"));
    }
    EXPECT_EQ(childIds(dialog.automationSnapshot()),
              (std::vector<std::string>{"dialog/ok", "dialog/ok#1", "dialog/ok#2"}));

    EXPECT_TRUE(rejects(dialog, ""));
    EXPECT_TRUE(rejects(dialog, "a/b"));
    EXPECT_TRUE(rejects(dialog, "a#1"));
    EXPECT_EQ(dialog.automationSnapshot().id.value(), "dialog");
}

TEST(AutomationSnapshot, AC6_IdsSurviveLayoutAndSnapshotsAreValues) {
    UiContext ui;
    Probe dialog{ui};
    static_cast<void>(named(dialog, "dialog"));
    Probe& first = dialog.addChild(std::make_unique<Probe>(ui));
    static_cast<void>(named(dialog.addChild(std::make_unique<Probe>(ui)), "ok"));

    ASSERT_TRUE(layoutRoot(dialog, dims(200.0F, 100.0F)).has_value());
    const AutomationNode before = dialog.automationSnapshot();
    // Control: real ids, so two empty snapshots can't pass.
    ASSERT_EQ(childIds(before), (std::vector<std::string>{"dialog/group#0", "dialog/ok"}));

    ASSERT_TRUE(layoutRoot(dialog, dims(300.0F, 50.0F)).has_value());
    const AutomationNode after = dialog.automationSnapshot();
    EXPECT_EQ(after.id, before.id);
    EXPECT_EQ(childIds(after), childIds(before));
    EXPECT_EQ(after.bounds, rect(0.0F, 0.0F, 300.0F, 50.0F));

    dialog.removeChild(first);
    EXPECT_EQ(childIds(before), (std::vector<std::string>{"dialog/group#0", "dialog/ok"}));
}

TEST(AutomationSnapshot, AC7_SensitiveValueIsHidden) {
    UiContext ui;
    const Knob knob{ui, true};
    const AutomationNode node = knob.automationSnapshot();
    const AutomationInfo expected = knobInfo(true);
    // Control first: the node really describes the knob, so an empty node can't pass.
    ASSERT_EQ(node.info.name, expected.name);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(node.info.value));
    EXPECT_EQ(node.info.role, expected.role);
    EXPECT_EQ(node.info.description, expected.description);
    EXPECT_EQ(node.info.state, expected.state);
    EXPECT_EQ(node.info.actions, expected.actions);
}

TEST(AutomationSnapshotDeathTest, AC8_OffThreadSnapshotDies) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            UiContext ui;
            const Probe probe{ui};
            std::size_t count = 0;
            std::thread other{[&] { count = probe.automationSnapshot().children.size(); }};
            other.join();
        },
        "precondition failed");
}

} // namespace
