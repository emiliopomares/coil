// SPEC-0041: onIntent, Reply and pointer-intent routing with bubbling.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <ostream>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::Activate;
using coil::core::Intent;
using coil::core::IntentRouter;
using coil::core::PointerDown;
using coil::core::PointerEnter;
using coil::core::PointerLeave;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::Scroll;
using coil::core::TextInput;
using coil::core::UiContext;
using coil::core::Widget;
using coil::core::WidgetHandle;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::layout::align;
using coil::layout::Alignment;
using coil::layout::center;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::platform::PointerButton;

/// The name of an intent's type, for readable logs.
std::string_view typeOf(const Intent& intent) {
    constexpr std::array<std::string_view, 8> kNames{"Activate",  "Cancel",      "Navigate",
                                                     "Scroll",    "PointerMove", "PointerDown",
                                                     "PointerUp", "TextInput"};
    return intent.index() < kNames.size()
               ? *std::next(kNames.begin(), static_cast<std::ptrdiff_t>(intent.index()))
               : "?";
}

/// One delivery: who received it, what, and aimed at whom.
struct Delivery {
    std::string_view receiver;
    std::string_view type;
    WidgetHandle target;

    friend bool operator==(const Delivery&, const Delivery&) = default;

    friend std::ostream& operator<<(std::ostream& os, const Delivery& delivery) {
        return os << "{" << delivery.receiver << ", " << delivery.type << "}";
    }
};

using Log = std::vector<Delivery>;

/// Records every intent it receives and answers with a fixed reply, after running an optional
/// action.
class Recorder final : public Widget {
public:
    Recorder(UiContext& ui, std::string_view name, Log& log, Reply reply)
        : Widget(ui)
        , m_name{name}
        , m_log{&log}
        , m_reply{reply} {}

    void setAction(std::function<void()> action) { m_action = std::move(action); }

    [[nodiscard]] Reply onIntent(const RoutedIntent& event) override {
        if (std::holds_alternative<PointerEnter>(event.intent()) ||
            std::holds_alternative<PointerLeave>(event.intent())) {
            return Reply::unhandled(); // Hover is SPEC-0043's concern, not this test's.
        }
        m_log->push_back(
            Delivery{.receiver = m_name, .type = typeOf(event.intent()), .target = event.target()});
        const Reply reply = m_reply;
        if (m_action) {
            // May destroy this widget: nothing of it is touched afterwards.
            const std::function<void()> action = m_action;
            action();
        }
        return reply;
    }

private:
    std::string_view m_name;
    Log* m_log;
    Reply m_reply;
    std::function<void()> m_action;
};

Size dims(float width, float height) {
    return Size{.width = width, .height = height};
}

Point at(float x, float y) {
    return Point{.x = x, .y = y};
}

Intent down(Point position) {
    return PointerDown{
        .window = {}, .pointer = {}, .button = PointerButton::Primary, .position = position};
}

Intent up(Point position) {
    return PointerUp{
        .window = {}, .pointer = {}, .button = PointerButton::Primary, .position = position};
}

Intent move(Point position) {
    return PointerMove{.window = {}, .pointer = {}, .position = position};
}

Intent scroll(Point position) {
    return Scroll{.window = {}, .position = position, .deltaX = 0.0F, .deltaY = 1.0F};
}

/// center() then size(width x height).
ModifierChain centered(float width, float height) {
    return ModifierChain{}.then(center()).then(coil::layout::size(dims(width, height)));
}

/// A Recorder child of `parent`, with `chain`.
Recorder& addRecorder(Widget& parent, UiContext& ui, std::string_view name, Log& log, Reply reply,
                      ModifierChain chain = {}) {
    Recorder& child = parent.addChild(std::make_unique<Recorder>(ui, name, log, reply));
    const Expected<void> result = child.setModifiers(std::move(chain));
    EXPECT_TRUE(result.has_value()) << "setModifiers failed";
    return child;
}

/// Lays out `root` at 200 x 100, failing the test on error.
void layOut(Widget& root) {
    const Expected<void> result = layoutRoot(root, dims(200.0F, 100.0F));
    EXPECT_TRUE(result.has_value()) << "layoutRoot failed";
}

// In the nested trees below, P is centred at 100 x 50 and A inside it at 40 x 20, so (100, 50)
// hits A.
constexpr Point kOverA{.x = 100.0F, .y = 50.0F};

TEST(IntentRouting, AC1_HitWidgetReceivesIntent) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    const Recorder& a = addRecorder(root, ui, "A", log, Reply::handled(), centered(100.0F, 50.0F));
    layOut(root);
    IntentRouter router{ui, root.handle()};
    EXPECT_EQ(router.route(down(kOverA)), Reply::handled());
    EXPECT_EQ(log, (Log{{.receiver = "A", .type = "PointerDown", .target = a.handle()}}));
}

TEST(IntentRouting, AC2_BubblesUntilHandled) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    Recorder& p = addRecorder(root, ui, "P", log, Reply::handled(), centered(100.0F, 50.0F));
    const Recorder& a = addRecorder(p, ui, "A", log, Reply::unhandled(), centered(40.0F, 20.0F));
    layOut(root);
    IntentRouter router{ui, root.handle()};
    EXPECT_EQ(router.route(down(kOverA)), Reply::handled());
    EXPECT_EQ(log, (Log{{.receiver = "A", .type = "PointerDown", .target = a.handle()},
                        {.receiver = "P", .type = "PointerDown", .target = a.handle()}}));
}

TEST(IntentRouting, AC3_UnhandledReachesRootOnly) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    Recorder& p = addRecorder(root, ui, "P", log, Reply::unhandled(), centered(100.0F, 50.0F));
    const Recorder& a = addRecorder(p, ui, "A", log, Reply::unhandled(), centered(40.0F, 20.0F));
    static_cast<void>(addRecorder(root, ui, "S", log, Reply::handled(),
                                  ModifierChain{}
                                      .then(align(Alignment::topStart()))
                                      .then(coil::layout::size(dims(20.0F, 20.0F)))));
    layOut(root);
    IntentRouter router{ui, root.handle()};
    EXPECT_EQ(router.route(up(kOverA)), Reply::unhandled());
    EXPECT_EQ(log, (Log{{.receiver = "A", .type = "PointerUp", .target = a.handle()},
                        {.receiver = "P", .type = "PointerUp", .target = a.handle()},
                        {.receiver = "R", .type = "PointerUp", .target = a.handle()}}));
}

TEST(IntentRouting, AC4_AllPositionalIntents) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    const Recorder& a = addRecorder(root, ui, "A", log, Reply::handled(), centered(100.0F, 50.0F));
    layOut(root);
    IntentRouter router{ui, root.handle()};
    EXPECT_EQ(router.route(move(kOverA)), Reply::handled());
    EXPECT_EQ(router.route(down(kOverA)), Reply::handled());
    EXPECT_EQ(router.route(up(kOverA)), Reply::handled());
    EXPECT_EQ(router.route(scroll(kOverA)), Reply::handled());
    EXPECT_EQ(log, (Log{{.receiver = "A", .type = "PointerMove", .target = a.handle()},
                        {.receiver = "A", .type = "PointerDown", .target = a.handle()},
                        {.receiver = "A", .type = "PointerUp", .target = a.handle()},
                        {.receiver = "A", .type = "Scroll", .target = a.handle()}}));

    log.clear();
    EXPECT_EQ(router.route(down(at(500.0F, 500.0F))), Reply::unhandled());
    EXPECT_TRUE(log.empty());
}

TEST(IntentRouting, AC5_NonPositionalIntentsAreUnhandled) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::handled()};
    static_cast<void>(addRecorder(root, ui, "A", log, Reply::handled(), centered(100.0F, 50.0F)));
    layOut(root);
    IntentRouter router{ui, root.handle()};
    // Control: positional intents are delivered, so a router that delivers nothing can't pass.
    ASSERT_EQ(router.route(down(kOverA)), Reply::handled());
    ASSERT_EQ(log.size(), 1U);

    log.clear();
    EXPECT_EQ(router.route(Activate{.window = {}}), Reply::unhandled());
    EXPECT_EQ(router.route(TextInput{.window = {}, .text = "x"}), Reply::unhandled());
    EXPECT_TRUE(log.empty());
}

TEST(IntentRouting, AC6_DestroyedWidgetsAreSkipped) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    Recorder& p = addRecorder(root, ui, "P", log, Reply::handled(), centered(100.0F, 50.0F));
    Recorder& a = addRecorder(p, ui, "A", log, Reply::unhandled(), centered(40.0F, 20.0F));
    const WidgetHandle aHandle = a.handle();
    a.setAction([&root, &p] { root.removeChild(p); });
    layOut(root);
    IntentRouter router{ui, root.handle()};
    EXPECT_EQ(router.route(down(kOverA)), Reply::unhandled());
    EXPECT_EQ(log, (Log{{.receiver = "A", .type = "PointerDown", .target = aHandle},
                        {.receiver = "R", .type = "PointerDown", .target = aHandle}}));
    EXPECT_EQ(root.childCount(), 0U);
}

TEST(IntentRouting, AC7_StaleRootIsUnhandled) {
    Log log;
    UiContext ui;
    auto root = std::make_unique<Recorder>(ui, "R", log, Reply::handled());
    layOut(*root);
    IntentRouter router{ui, root->handle()};
    // Control: the living root handles it, so a router that delivers nothing can't pass.
    ASSERT_EQ(router.route(down(kOverA)), Reply::handled());

    root.reset();
    log.clear();
    EXPECT_EQ(router.route(down(kOverA)), Reply::unhandled());
    EXPECT_TRUE(log.empty());
}

TEST(IntentRoutingDeathTest, AC8_OffThreadRouteDies) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            Log log;
            UiContext ui;
            const Recorder root(ui, "R", log, Reply::handled());
            IntentRouter router(ui, root.handle());
            bool handled = false;
            std::thread other{[&] { handled = router.route(down(kOverA)).isHandled(); }};
            other.join();
        },
        "precondition failed");
}

} // namespace
