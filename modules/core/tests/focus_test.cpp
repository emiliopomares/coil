// SPEC-0044: focus and keyboard-intent routing.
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

using coil::core::Activate;
using coil::core::Cancel;
using coil::core::FocusGained;
using coil::core::FocusLost;
using coil::core::Intent;
using coil::core::IntentRouter;
using coil::core::Navigate;
using coil::core::NavigationDirection;
using coil::core::PointerDown;
using coil::core::PointerEnter;
using coil::core::PointerLeave;
using coil::core::PointerMove;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::TextInput;
using coil::core::UiContext;
using coil::core::Widget;
using coil::core::WidgetHandle;
using coil::foundation::ErrorCode;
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
    constexpr std::array<std::string_view, 12> kNames{
        "Activate",  "Cancel",    "Navigate",     "Scroll",       "PointerMove", "PointerDown",
        "PointerUp", "TextInput", "PointerEnter", "PointerLeave", "FocusGained", "FocusLost"};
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

/// Records every intent it receives, except hover (SPEC-0043's concern), and answers with the
/// reply configured for its type, or the default.
class Recorder final : public Widget {
public:
    Recorder(UiContext& ui, std::string_view name, Log& log, bool focusable)
        : Widget(ui)
        , m_name{name}
        , m_log{&log} {
        setFocusable(focusable);
    }

    /// Answers intents of type `type` (as named by typeOf) with `reply`.
    void setReply(std::string_view type, Reply reply) { m_replies.emplace_back(type, reply); }

    [[nodiscard]] Reply onIntent(const RoutedIntent& event) override {
        if (std::holds_alternative<PointerEnter>(event.intent()) ||
            std::holds_alternative<PointerLeave>(event.intent())) {
            return Reply::unhandled();
        }
        const std::string_view type = typeOf(event.intent());
        m_log->push_back(Delivery{.receiver = m_name, .type = type, .target = event.target()});
        for (const auto& entry : m_replies) {
            if (entry.first == type) {
                return entry.second;
            }
        }
        return Reply::unhandled();
    }

private:
    std::string_view m_name;
    Log* m_log;
    std::vector<std::pair<std::string_view, Reply>> m_replies;
};

Size dims(float width, float height) {
    return Size{.width = width, .height = height};
}

/// align(`alignment`) then size(20 x 20).
ModifierChain corner(Alignment alignment) {
    return ModifierChain{}.then(align(alignment)).then(coil::layout::size(dims(20.0F, 20.0F)));
}

/// A Recorder child of `parent`, with `chain`.
Recorder& addRecorder(Widget& parent, UiContext& ui, std::string_view name, Log& log,
                      bool focusable, ModifierChain chain = {}) {
    Recorder& child = parent.addChild(std::make_unique<Recorder>(ui, name, log, focusable));
    const Expected<void> result = child.setModifiers(std::move(chain));
    EXPECT_TRUE(result.has_value()) << "setModifiers failed";
    return child;
}

/// R ⊃ F1, G, F3, with G ⊃ F2; F1, F2, F3 focusable. Laid out at 200 x 100: F1 at the top-left
/// corner (covers (5, 5)), G centred 100 x 50 and filled by F2 (covers (100, 50)), F3 at the
/// top-right corner; only R at (5, 95).
struct Tree {
    Tree()
        : root{ui, "R", log, false}
        , f1{addRecorder(root, ui, "F1", log, true, corner(Alignment::topStart()))}
        , g{addRecorder(
              root, ui, "G", log, false,
              ModifierChain{}.then(center()).then(coil::layout::size(dims(100.0F, 50.0F))))}
        , f2{addRecorder(g, ui, "F2", log, true)}
        , f3{addRecorder(root, ui, "F3", log, true, corner(Alignment::topEnd()))}
        , router{ui, root.handle()} {
        const Expected<void> result = layoutRoot(root, dims(200.0F, 100.0F));
        EXPECT_TRUE(result.has_value()) << "layoutRoot failed";
    }

    Log log;
    UiContext ui;
    Recorder root;
    Recorder& f1;
    Recorder& g;
    Recorder& f2;
    Recorder& f3;
    IntentRouter router;
};

/// A delivery of `type` to `receiver`, aimed at `target` (the receiver by default).
Delivery to(std::string_view name, const Widget& receiver, std::string_view type,
            const Widget* target = nullptr) {
    return Delivery{.receiver = name,
                    .type = type,
                    .target = (target != nullptr ? *target : receiver).handle()};
}

Intent navigate(NavigationDirection direction) {
    return Navigate{.window = {}, .direction = direction};
}

Intent textInput() {
    return TextInput{.window = {}, .text = "x"};
}

Intent down(Point position) {
    return PointerDown{
        .window = {}, .pointer = {}, .button = PointerButton::Primary, .position = position};
}

constexpr Point kOverF1{.x = 5.0F, .y = 5.0F};
constexpr Point kOverF2{.x = 100.0F, .y = 50.0F};
constexpr Point kOverRootOnly{.x = 5.0F, .y = 95.0F};

TEST(Focus, AC1_FocusChangesNotifyLoserThenGainer) {
    Tree tree;
    ASSERT_TRUE(tree.router.setFocus(tree.f1.handle()).has_value());
    EXPECT_EQ(tree.router.focused(), tree.f1.handle());
    EXPECT_EQ(tree.log, (Log{to("F1", tree.f1, "FocusGained")}));

    tree.log.clear();
    ASSERT_TRUE(tree.router.setFocus(tree.f2.handle()).has_value());
    EXPECT_EQ(tree.log, (Log{to("F1", tree.f1, "FocusLost"), to("F2", tree.f2, "FocusGained")}));

    tree.log.clear();
    ASSERT_TRUE(tree.router.setFocus(tree.f2.handle()).has_value());
    EXPECT_TRUE(tree.log.empty());

    tree.router.clearFocus();
    EXPECT_EQ(tree.log, (Log{to("F2", tree.f2, "FocusLost")}));
    EXPECT_TRUE(tree.router.focused().isNull());
}

TEST(Focus, AC2_InvalidSetFocusChangesNothing) {
    Tree tree;
    const Recorder other{tree.ui, "X", tree.log, true};
    const WidgetHandle destroyed = [&tree] {
        Recorder& gone = addRecorder(tree.root, tree.ui, "D", tree.log, true);
        const WidgetHandle handle = gone.handle();
        tree.root.removeChild(gone);
        return handle;
    }();
    ASSERT_TRUE(tree.router.setFocus(tree.f1.handle()).has_value());
    tree.log.clear();

    const auto expectFailure = [&tree](WidgetHandle widget, ErrorCode code) {
        const Expected<void> result = tree.router.setFocus(widget);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code(), code);
        EXPECT_EQ(tree.router.focused(), tree.f1.handle());
        EXPECT_TRUE(tree.log.empty());
    };
    expectFailure(tree.g.handle(), ErrorCode::InvalidArgument);
    expectFailure(other.handle(), ErrorCode::InvalidArgument);
    expectFailure(WidgetHandle{}, ErrorCode::NotFound);
    expectFailure(destroyed, ErrorCode::NotFound);
}

TEST(Focus, AC3_KeyboardIntentsBubbleFromFocused) {
    Tree tree;
    tree.g.setReply("Activate", Reply::handled());
    ASSERT_TRUE(tree.router.setFocus(tree.f2.handle()).has_value());

    tree.log.clear();
    EXPECT_EQ(tree.router.route(Activate{.window = {}}), Reply::handled());
    EXPECT_EQ(tree.log,
              (Log{to("F2", tree.f2, "Activate"), to("G", tree.g, "Activate", &tree.f2)}));

    tree.log.clear();
    EXPECT_EQ(tree.router.route(Cancel{.window = {}}), Reply::unhandled());
    EXPECT_EQ(tree.log, (Log{to("F2", tree.f2, "Cancel"), to("G", tree.g, "Cancel", &tree.f2),
                             to("R", tree.root, "Cancel", &tree.f2)}));

    tree.log.clear();
    EXPECT_EQ(tree.router.route(textInput()), Reply::unhandled());
    EXPECT_EQ(tree.log, (Log{to("F2", tree.f2, "TextInput"), to("G", tree.g, "TextInput", &tree.f2),
                             to("R", tree.root, "TextInput", &tree.f2)}));
}

TEST(Focus, AC4_NoFocusDeliversNothing) {
    Tree tree;
    EXPECT_EQ(tree.router.route(Activate{.window = {}}), Reply::unhandled());
    EXPECT_EQ(tree.router.route(Cancel{.window = {}}), Reply::unhandled());
    EXPECT_EQ(tree.router.route(textInput()), Reply::unhandled());
    EXPECT_EQ(tree.router.route(navigate(NavigationDirection::Left)), Reply::unhandled());
    EXPECT_TRUE(tree.log.empty());

    // Control: with focus, the same intent is delivered, so a router without focus can't pass.
    ASSERT_TRUE(tree.router.setFocus(tree.f1.handle()).has_value());
    tree.log.clear();
    static_cast<void>(tree.router.route(Activate{.window = {}}));
    EXPECT_EQ(tree.log,
              (Log{to("F1", tree.f1, "Activate"), to("R", tree.root, "Activate", &tree.f1)}));
}

TEST(Focus, AC5_NavigateMovesThroughTabOrder) {
    Tree tree;
    const std::array<const Recorder*, 4> expected{&tree.f1, &tree.f2, &tree.f3, &tree.f1};
    for (const Recorder* widget : expected) {
        EXPECT_EQ(tree.router.route(navigate(NavigationDirection::Next)), Reply::handled());
        EXPECT_EQ(tree.router.focused(), widget->handle());
    }
    EXPECT_EQ(tree.router.route(navigate(NavigationDirection::Previous)), Reply::handled());
    EXPECT_EQ(tree.router.focused(), tree.f3.handle());

    tree.router.clearFocus();
    EXPECT_EQ(tree.router.route(navigate(NavigationDirection::Previous)), Reply::handled());
    EXPECT_EQ(tree.router.focused(), tree.f3.handle());

    EXPECT_EQ(tree.router.route(navigate(NavigationDirection::Left)), Reply::unhandled());
    EXPECT_EQ(tree.router.focused(), tree.f3.handle());

    Log log;
    const Recorder lonely{tree.ui, "N", log, false};
    IntentRouter router{tree.ui, lonely.handle()};
    EXPECT_EQ(router.route(navigate(NavigationDirection::Next)), Reply::unhandled());
    EXPECT_TRUE(router.focused().isNull());
}

TEST(Focus, AC6_HandledNavigateKeepsFocus) {
    Tree tree;
    tree.f1.setReply("Navigate", Reply::handled());
    ASSERT_TRUE(tree.router.setFocus(tree.f1.handle()).has_value());

    tree.log.clear();
    EXPECT_EQ(tree.router.route(navigate(NavigationDirection::Next)), Reply::handled());
    EXPECT_EQ(tree.log, (Log{to("F1", tree.f1, "Navigate")}));
    EXPECT_EQ(tree.router.focused(), tree.f1.handle());
}

TEST(Focus, AC7_PointerDownFocusesFirstFocusableOnRoute) {
    Tree tree;
    ASSERT_TRUE(tree.router.setFocus(tree.f1.handle()).has_value());

    tree.log.clear();
    static_cast<void>(tree.router.route(down(kOverF2)));
    EXPECT_EQ(tree.log,
              (Log{to("F1", tree.f1, "FocusLost"), to("F2", tree.f2, "FocusGained"),
                   to("F2", tree.f2, "PointerDown"), to("G", tree.g, "PointerDown", &tree.f2),
                   to("R", tree.root, "PointerDown", &tree.f2)}));
    EXPECT_EQ(tree.router.focused(), tree.f2.handle());

    static_cast<void>(tree.router.route(down(kOverRootOnly)));
    EXPECT_EQ(tree.router.focused(), tree.f2.handle());

    static_cast<void>(
        tree.router.route(PointerMove{.window = {}, .pointer = {}, .position = kOverF1}));
    EXPECT_EQ(tree.router.focused(), tree.f2.handle());
}

TEST(Focus, AC8_DestroyedFocusAndInjectedFocusIntents) {
    Tree tree;
    ASSERT_TRUE(tree.router.setFocus(tree.f2.handle()).has_value());
    ASSERT_EQ(tree.router.focused(), tree.f2.handle()); // Control.

    tree.root.removeChild(tree.g);
    EXPECT_TRUE(tree.router.focused().isNull());

    tree.log.clear();
    EXPECT_EQ(tree.router.route(Activate{.window = {}}), Reply::unhandled());
    EXPECT_TRUE(tree.log.empty());

    EXPECT_EQ(tree.router.route(navigate(NavigationDirection::Next)), Reply::handled());
    EXPECT_EQ(tree.router.focused(), tree.f1.handle());
    EXPECT_EQ(tree.log, (Log{to("F1", tree.f1, "FocusGained")}));

    tree.log.clear();
    EXPECT_EQ(tree.router.route(FocusGained{.window = {}}), Reply::unhandled());
    EXPECT_EQ(tree.router.route(FocusLost{.window = {}}), Reply::unhandled());
    EXPECT_TRUE(tree.log.empty());
}

} // namespace
