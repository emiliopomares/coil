// SPEC-0045: coil::core_testing — RecordingWidget and intent builders.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/testing/recording_widget.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <set>
#include <sstream>
#include <string_view>
#include <vector>

namespace {

using coil::core::Activate;
using coil::core::Cancel;
using coil::core::DropFiles;
using coil::core::FocusGained;
using coil::core::FocusLost;
using coil::core::Intent;
using coil::core::IntentRouter;
using coil::core::Navigate;
using coil::core::OpenContextMenu;
using coil::core::PointerDown;
using coil::core::PointerEnter;
using coil::core::PointerLeave;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::Reply;
using coil::core::Scroll;
using coil::core::TextInput;
using coil::core::UiContext;
using coil::core::testing::addRecordingChild;
using coil::core::testing::Delivery;
using coil::core::testing::DeliveryLog;
using coil::core::testing::intentName;
using coil::core::testing::kIntentCount;
using coil::core::testing::pointerDown;
using coil::core::testing::pointerMove;
using coil::core::testing::pointerUp;
using coil::core::testing::RecordingWidget;
using coil::core::testing::scrollAt;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::layout::center;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::platform::PointerButton;
using coil::platform::PointerId;

constexpr PointerId kP1{.value = 1};
constexpr PointerId kP2{.value = 2};
constexpr Point kOverA{.x = 100.0F, .y = 50.0F};

/// center() then size(100 x 50).
ModifierChain centeredA() {
    return ModifierChain{}.then(center()).then(
        coil::layout::size(Size{.width = 100.0F, .height = 50.0F}));
}

/// Lays out `root` at 200 x 100, failing the test on error.
void layOut(RecordingWidget& root) {
    const Expected<void> result = layoutRoot(root, Size{.width = 200.0F, .height = 100.0F});
    EXPECT_TRUE(result.has_value()) << "layoutRoot failed";
}

/// A delivery of `type` from pointer P1 to `name`, aimed at `target`.
Delivery delivery(std::string_view name, std::string_view type, const RecordingWidget& target) {
    return Delivery{.receiver = std::string{name},
                    .type = type,
                    .pointer = kP1.value,
                    .target = target.handle()};
}

TEST(RecordingWidget, AC1_LogsEachDelivery) {
    DeliveryLog log;
    UiContext ui;
    RecordingWidget root{ui, "R", log};
    root.ignore<PointerEnter, PointerLeave>();
    RecordingWidget& a = addRecordingChild(root, "A", log, centeredA());
    a.ignore<PointerEnter, PointerLeave>();
    a.setReply<PointerDown>(Reply::handled());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    EXPECT_EQ(router.route(pointerDown(kP1, kOverA)), Reply::handled());
    EXPECT_EQ(log, (DeliveryLog{delivery("A", "PointerDown", a)}));
}

TEST(RecordingWidget, AC2_DefaultAndPerTypeReplies) {
    DeliveryLog log;
    UiContext ui;
    RecordingWidget root{ui, "R", log};
    root.ignore<PointerEnter, PointerLeave>();
    RecordingWidget& a = addRecordingChild(root, "A", log, centeredA());
    a.ignore<PointerEnter, PointerLeave>();
    a.setDefaultReply(Reply::handled());
    a.setReply<PointerMove>(Reply::unhandled());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    EXPECT_EQ(router.route(pointerMove(kP1, kOverA)), Reply::unhandled());
    EXPECT_EQ(router.route(pointerDown(kP1, kOverA)), Reply::handled());
    EXPECT_EQ(log, (DeliveryLog{delivery("A", "PointerMove", a), delivery("R", "PointerMove", a),
                                delivery("A", "PointerDown", a)}));

    log.clear();
    a.setReply<PointerMove>(Reply::handled());
    EXPECT_EQ(router.route(pointerMove(kP1, kOverA)), Reply::handled());
    EXPECT_EQ(log, (DeliveryLog{delivery("A", "PointerMove", a)}));
}

TEST(RecordingWidget, AC3_ActionMayDestroyTheWidget) {
    DeliveryLog log;
    UiContext ui;
    RecordingWidget root{ui, "R", log};
    root.ignore<PointerEnter, PointerLeave>();
    RecordingWidget& a = addRecordingChild(root, "A", log, centeredA());
    a.ignore<PointerEnter, PointerLeave>();
    a.setReply<PointerDown>(Reply::handled());
    a.setAction<PointerDown>([&root, &a] { root.removeChild(a); });
    const DeliveryLog expected{delivery("A", "PointerDown", a)};
    layOut(root);
    IntentRouter router{ui, root.handle()};

    EXPECT_EQ(router.route(pointerDown(kP1, kOverA)), Reply::handled());
    EXPECT_EQ(log, expected);
    EXPECT_EQ(root.childCount(), 0U);
}

TEST(RecordingWidget, AC4_IgnoredTypesAreInvisible) {
    DeliveryLog log;
    UiContext ui;
    RecordingWidget root{ui, "R", log};
    root.ignore<PointerEnter, PointerLeave>();
    RecordingWidget& a = addRecordingChild(root, "A", log, centeredA());
    a.setDefaultReply(Reply::handled());
    a.ignore<PointerEnter, PointerLeave, PointerDown>();
    bool ran = false;
    a.setAction<PointerDown>([&ran] { ran = true; });
    layOut(root);
    IntentRouter router{ui, root.handle()};

    EXPECT_EQ(router.route(pointerDown(kP1, kOverA)), Reply::unhandled());
    EXPECT_EQ(log, (DeliveryLog{delivery("R", "PointerDown", a)}));
    EXPECT_FALSE(ran);
}

TEST(RecordingWidget, AC5_EveryIntentHasAName) {
    const std::vector<Intent> intents{
        Activate{},        Cancel{},       Navigate{},         Scroll{},
        PointerMove{},     PointerDown{},  PointerUp{},        TextInput{},
        PointerEnter{},    PointerLeave{}, FocusGained{},      FocusLost{},
        OpenContextMenu{}, DropFiles{},    coil::core::Edit{}, coil::core::ComposeText{}};
    ASSERT_EQ(intents.size(), kIntentCount);

    std::set<std::string_view> names;
    for (const Intent& intent : intents) {
        const std::string_view name = intentName(intent);
        EXPECT_FALSE(name.empty());
        names.insert(name);
    }
    EXPECT_EQ(names.size(), kIntentCount);
    EXPECT_EQ(intentName(Activate{}), "Activate");
    EXPECT_EQ(intentName(PointerDown{}), "PointerDown");
    EXPECT_EQ(intentName(FocusLost{}), "FocusLost");
    EXPECT_EQ(intentName(OpenContextMenu{}), "OpenContextMenu");
    EXPECT_EQ(intentName(DropFiles{}), "DropFiles");
    EXPECT_EQ(intentName(coil::core::Edit{}), "Edit");
}

TEST(RecordingWidget, AC6_IntentBuilders) {
    constexpr Point kAt{.x = 3.0F, .y = 4.0F};
    const Intent move = PointerMove{.window = {}, .pointer = kP2, .position = kAt};
    const Intent down = PointerDown{
        .window = {}, .pointer = kP2, .button = PointerButton::Primary, .position = kAt};
    const Intent up =
        PointerUp{.window = {}, .pointer = kP2, .button = PointerButton::Primary, .position = kAt};
    const Intent scroll = Scroll{.window = {}, .position = kAt, .deltaX = 0.0F, .deltaY = 1.0F};
    EXPECT_EQ(pointerMove(kP2, kAt), move);
    EXPECT_EQ(pointerDown(kP2, kAt), down);
    EXPECT_EQ(pointerUp(kP2, kAt), up);
    EXPECT_EQ(scrollAt(kAt), scroll);
}

TEST(RecordingWidget, AC7_DeliveryPrintsReadably) {
    std::ostringstream os;
    os << Delivery{.receiver = "A", .type = "PointerUp", .pointer = 2, .target = {}};
    EXPECT_EQ(os.str(), "{A, PointerUp, P2}");
}

} // namespace
