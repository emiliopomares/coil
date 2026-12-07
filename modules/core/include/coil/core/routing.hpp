#pragma once

#include <coil/core/intent.hpp>
#include <coil/core/widget_handle.hpp>

namespace coil::core {

class UiContext;

/// A widget's answer to an intent (ADR-0007, SPEC-0041). Spec 3 of EPIC-016 adds pointer capture
/// requests.
class Reply {
public:
    [[nodiscard]] static constexpr Reply handled() noexcept { return Reply{true}; }

    [[nodiscard]] static constexpr Reply unhandled() noexcept { return Reply{false}; }

    [[nodiscard]] constexpr bool isHandled() const noexcept { return m_handled; }

    friend constexpr bool operator==(Reply, Reply) noexcept = default;

private:
    explicit constexpr Reply(bool handled) noexcept
        : m_handled{handled} {}

    bool m_handled;
};

/// An intent on its way through the tree (SPEC-0041).
class RoutedIntent {
public:
    RoutedIntent(const Intent& intent, WidgetHandle target) noexcept
        : m_intent{&intent}
        , m_target{target} {}

    /// The intent itself.
    [[nodiscard]] const Intent& intent() const noexcept { return *m_intent; }

    /// The widget the intent was aimed at (the hit widget): the receiver itself, or a descendant
    /// when the intent is bubbling.
    [[nodiscard]] WidgetHandle target() const noexcept { return m_target; }

private:
    const Intent* m_intent;
    WidgetHandle m_target;
};

/// Delivers intents into one widget tree (ADR-0007, SPEC-0041). Not copyable or movable.
class IntentRouter {
public:
    /// Routes into the tree whose root is `root` (resolved in `context` at every call). `context`
    /// must outlive the router.
    IntentRouter(UiContext& context, WidgetHandle root) noexcept
        : m_context{&context}
        , m_root{root} {}

    IntentRouter(const IntentRouter&) = delete;
    IntentRouter& operator=(const IntentRouter&) = delete;
    IntentRouter(IntentRouter&&) = delete;
    IntentRouter& operator=(IntentRouter&&) = delete;
    ~IntentRouter() = default;

    /// Delivers `intent` and returns the reply that stopped it, or unhandled (SPEC-0041 rules
    /// 2-7). Precondition: on the UI thread.
    [[nodiscard]] Reply route(const Intent& intent);

private:
    UiContext* m_context;
    WidgetHandle m_root;
};

} // namespace coil::core
