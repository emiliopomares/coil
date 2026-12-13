// SPEC-0042: pointer capture.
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
#include <iterator>
#include <memory>
#include <ostream>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::DropFiles;
using coil::core::Intent;
using coil::core::IntentRouter;
using coil::core::OpenContextMenu;
using coil::core::PointerDown;
using coil::core::PointerEnter;
using coil::core::PointerLeave;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::Scroll;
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
using coil::platform::PointerId;

constexpr PointerId kP1{.value = 1};
constexpr PointerId kP2{.value = 2};

/// The name of an intent's type, for readable logs.
std::string_view typeOf(const Intent& intent) {
    constexpr std::array<std::string_view, 8> kNames{"Activate",  "Cancel",      "Navigate",
                                                     "Scroll",    "PointerMove", "PointerDown",
                                                     "PointerUp", "TextInput"};
    if (std::holds_alternative<OpenContextMenu>(intent)) {
        return "OpenContextMenu";
    }
    if (std::holds_alternative<DropFiles>(intent)) {
        return "DropFiles";
    }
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

/// Records every intent it receives and answers with the reply configured for its type, or the
/// default reply.
class Recorder final : public Widget {
public:
    Recorder(UiContext& ui, std::string_view name, Log& log, Reply reply)
        : Widget(ui)
        , m_name{name}
        , m_log{&log}
        , m_default{reply} {}

    /// Answers intents of type `type` (as named by typeOf) with `reply`.
    void setReply(std::string_view type, Reply reply) {
        for (auto& entry : m_replies) {
            if (entry.first == type) {
                entry.second = reply;
                return;
            }
        }
        m_replies.emplace_back(type, reply);
    }

    [[nodiscard]] Reply onIntent(const RoutedIntent& event) override {
        if (std::holds_alternative<PointerEnter>(event.intent()) ||
            std::holds_alternative<PointerLeave>(event.intent())) {
            return Reply::unhandled(); // Hover is SPEC-0043's concern, not this test's.
        }
        const std::string_view type = typeOf(event.intent());
        m_log->push_back(Delivery{.receiver = m_name, .type = type, .target = event.target()});
        for (const auto& entry : m_replies) {
            if (entry.first == type) {
                return entry.second;
            }
        }
        return m_default;
    }

private:
    std::string_view m_name;
    Log* m_log;
    Reply m_default;
    std::vector<std::pair<std::string_view, Reply>> m_replies;
};

Size dims(float width, float height) {
    return Size{.width = width, .height = height};
}

Point at(float x, float y) {
    return Point{.x = x, .y = y};
}

Intent down(PointerId pointer, Point position) {
    return PointerDown{
        .window = {}, .pointer = pointer, .button = PointerButton::Primary, .position = position};
}

Intent up(PointerId pointer, Point position) {
    return PointerUp{
        .window = {}, .pointer = pointer, .button = PointerButton::Primary, .position = position};
}

Intent move(PointerId pointer, Point position) {
    return PointerMove{.window = {}, .pointer = pointer, .position = position};
}

Intent scroll(Point position) {
    return Scroll{.window = {}, .position = position, .deltaX = 0.0F, .deltaY = 1.0F};
}

/// center() then size(width x height).
ModifierChain centered(float width, float height) {
    return ModifierChain{}.then(center()).then(coil::layout::size(dims(width, height)));
}

/// align(topStart) then size(20 x 20): covers (5, 5).
ModifierChain topLeftCorner() {
    return ModifierChain{}
        .then(align(Alignment::topStart()))
        .then(coil::layout::size(dims(20.0F, 20.0F)));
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

// C (or A) is centred at 40 x 20 (directly, or inside P centred at 100 x 50), so (100, 50) hits
// it; (5, 5) is outside both.
constexpr Point kOverC{.x = 100.0F, .y = 50.0F};
constexpr Point kCorner{.x = 5.0F, .y = 5.0F};

TEST(PointerCapture, AC1_CaptorReceivesMovesAnywhere) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::handled()};
    Recorder& c = addRecorder(root, ui, "C", log, Reply::handled(), centered(40.0F, 20.0F));
    c.setReply("PointerDown", Reply::handled().capturePointer());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    EXPECT_EQ(router.route(down(kP1, kOverC)), Reply::handled().capturePointer());
    EXPECT_EQ(router.captor(kP1), c.handle());

    log.clear();
    EXPECT_EQ(router.route(move(kP1, kCorner)), Reply::handled());
    EXPECT_EQ(router.route(move(kP1, at(500.0F, 500.0F))), Reply::handled());
    EXPECT_EQ(log, (Log{{.receiver = "C", .type = "PointerMove", .target = c.handle()},
                        {.receiver = "C", .type = "PointerMove", .target = c.handle()}}));
}

TEST(PointerCapture, AC2_CapturedIntentsBubbleFromCaptor) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    Recorder& p = addRecorder(root, ui, "P", log, Reply::unhandled(), centered(100.0F, 50.0F));
    p.setReply("PointerMove", Reply::handled());
    Recorder& c = addRecorder(p, ui, "C", log, Reply::unhandled(), centered(40.0F, 20.0F));
    c.setReply("PointerDown", Reply::handled().capturePointer());
    static_cast<void>(addRecorder(root, ui, "S", log, Reply::handled(), topLeftCorner()));
    layOut(root);
    IntentRouter router{ui, root.handle()};

    static_cast<void>(router.route(down(kP1, kOverC)));
    ASSERT_EQ(router.captor(kP1), c.handle()); // Control.

    log.clear();
    EXPECT_EQ(router.route(move(kP1, kCorner)), Reply::handled());
    EXPECT_EQ(log, (Log{{.receiver = "C", .type = "PointerMove", .target = c.handle()},
                        {.receiver = "P", .type = "PointerMove", .target = c.handle()}}));
}

TEST(PointerCapture, AC3_PointerUpEndsCapture) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    Recorder& c = addRecorder(root, ui, "C", log, Reply::handled(), centered(40.0F, 20.0F));
    c.setReply("PointerDown", Reply::handled().capturePointer());
    const Recorder& s = addRecorder(root, ui, "S", log, Reply::handled(), topLeftCorner());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    static_cast<void>(router.route(down(kP1, kOverC)));
    ASSERT_EQ(router.captor(kP1), c.handle()); // Control.

    log.clear();
    static_cast<void>(router.route(up(kP1, kCorner)));
    EXPECT_EQ(log, (Log{{.receiver = "C", .type = "PointerUp", .target = c.handle()}}));
    EXPECT_TRUE(router.captor(kP1).isNull());

    log.clear();
    static_cast<void>(router.route(move(kP1, kCorner)));
    EXPECT_EQ(log, (Log{{.receiver = "S", .type = "PointerMove", .target = s.handle()}}));
}

TEST(PointerCapture, AC4_ReleasePointerEndsCapture) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    Recorder& c = addRecorder(root, ui, "C", log, Reply::handled(), centered(40.0F, 20.0F));
    c.setReply("PointerDown", Reply::handled().capturePointer());
    c.setReply("PointerMove", Reply::handled().releasePointer());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    static_cast<void>(router.route(down(kP1, kOverC)));
    ASSERT_EQ(router.captor(kP1), c.handle()); // Control.

    log.clear();
    static_cast<void>(router.route(move(kP1, kCorner)));
    EXPECT_EQ(log, (Log{{.receiver = "C", .type = "PointerMove", .target = c.handle()}}));
    EXPECT_TRUE(router.captor(kP1).isNull());
}

TEST(PointerCapture, AC5_DestroyedCaptorEndsCapture) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::handled()};
    Recorder& c = addRecorder(root, ui, "C", log, Reply::handled(), centered(40.0F, 20.0F));
    c.setReply("PointerDown", Reply::handled().capturePointer());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    static_cast<void>(router.route(down(kP1, kOverC)));
    ASSERT_EQ(router.captor(kP1), c.handle()); // Control.

    root.removeChild(c);
    EXPECT_TRUE(router.captor(kP1).isNull());

    log.clear();
    EXPECT_EQ(router.route(move(kP1, kCorner)), Reply::handled());
    EXPECT_TRUE(router.captor(kP1).isNull());
    EXPECT_EQ(log, (Log{{.receiver = "R", .type = "PointerMove", .target = root.handle()}}));
}

TEST(PointerCapture, AC6_OtherPointersAndScrollAreNotCaptured) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    Recorder& c = addRecorder(root, ui, "C", log, Reply::handled(), centered(40.0F, 20.0F));
    c.setReply("PointerDown", Reply::handled().capturePointer());
    const Recorder& d = addRecorder(root, ui, "D", log, Reply::handled(), topLeftCorner());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    static_cast<void>(router.route(down(kP1, kOverC)));
    ASSERT_EQ(router.captor(kP1), c.handle()); // Control.

    log.clear();
    EXPECT_EQ(router.route(down(kP2, kCorner)), Reply::handled());
    EXPECT_EQ(router.route(scroll(kCorner)), Reply::handled());
    EXPECT_EQ(log, (Log{{.receiver = "D", .type = "PointerDown", .target = d.handle()},
                        {.receiver = "D", .type = "Scroll", .target = d.handle()}}));
    EXPECT_EQ(router.captor(kP1), c.handle());
    EXPECT_TRUE(router.captor(kP2).isNull());
}

TEST(PointerCapture, ContextMenuRequestsGoToTheWidgetUnderThemNotTheCaptor) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::handled()};
    Recorder& c = addRecorder(root, ui, "C", log, Reply::handled(), centered(40.0F, 20.0F));
    c.setReply("PointerDown", Reply::handled().capturePointer());
    const Recorder& d = addRecorder(root, ui, "D", log, Reply::unhandled(), topLeftCorner());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    static_cast<void>(router.route(down(kP1, kOverC)));
    ASSERT_EQ(router.captor(kP1), c.handle()); // Control.

    log.clear();
    EXPECT_EQ(router.route(OpenContextMenu{.window = {}, .position = kCorner}), Reply::handled());
    // Hit-tested like a positional intent, and bubbled from D, which ignores it, to R.
    EXPECT_EQ(log, (Log{{.receiver = "D", .type = "OpenContextMenu", .target = d.handle()},
                        {.receiver = "R", .type = "OpenContextMenu", .target = d.handle()}}));
    EXPECT_EQ(router.captor(kP1), c.handle());
}

TEST(PointerCapture, DroppedFilesGoToTheWidgetUnderThemNotTheCaptor) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::handled()};
    Recorder& c = addRecorder(root, ui, "C", log, Reply::handled(), centered(40.0F, 20.0F));
    c.setReply("PointerDown", Reply::handled().capturePointer());
    const Recorder& d = addRecorder(root, ui, "D", log, Reply::unhandled(), topLeftCorner());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    static_cast<void>(router.route(down(kP1, kOverC)));
    ASSERT_EQ(router.captor(kP1), c.handle()); // Control.

    log.clear();
    EXPECT_EQ(router.route(DropFiles{.window = {}, .position = kCorner, .paths = {"a.png"}}),
              Reply::handled());
    EXPECT_EQ(log, (Log{{.receiver = "D", .type = "DropFiles", .target = d.handle()},
                        {.receiver = "R", .type = "DropFiles", .target = d.handle()}}));
    EXPECT_EQ(router.captor(kP1), c.handle());
}

TEST(PointerCapture, AC7_IgnoredCaptureRequests) {
    Log log;
    UiContext ui;
    Recorder root{ui, "R", log, Reply::unhandled()};
    Recorder& c = addRecorder(root, ui, "C", log, Reply::handled(), centered(40.0F, 20.0F));
    c.setReply("PointerDown", Reply::unhandled().capturePointer());
    c.setReply("Scroll", Reply::handled().capturePointer());
    layOut(root);
    IntentRouter router{ui, root.handle()};

    static_cast<void>(router.route(down(kP1, kOverC)));
    static_cast<void>(router.route(scroll(kOverC)));
    EXPECT_TRUE(router.captor(kP1).isNull());
    EXPECT_TRUE(router.captor(PointerId{}).isNull());

    // Control: a handled capture request on PointerDown is honored.
    c.setReply("PointerDown", Reply::handled().capturePointer());
    static_cast<void>(router.route(down(kP1, kOverC)));
    EXPECT_EQ(router.captor(kP1), c.handle());
}

} // namespace
