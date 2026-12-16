#pragma once

#include <coil/core/intent.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>

#include <cstdint>
#include <utility>
#include <vector>

namespace coil::core {

class UiContext;
class Widget;

/// What a reply asks of the pointer that produced its intent (SPEC-0042).
enum class CaptureRequest : std::uint8_t { None, Capture, Release };

/// A widget's answer to an intent (ADR-0007, SPEC-0041), optionally carrying a pointer capture
/// request (SPEC-0042).
class Reply {
public:
    [[nodiscard]] static constexpr Reply handled() noexcept { return Reply{true}; }

    [[nodiscard]] static constexpr Reply unhandled() noexcept { return Reply{false}; }

    [[nodiscard]] constexpr bool isHandled() const noexcept { return m_handled; }

    /// This reply, also asking the router to capture the intent's pointer for the widget that
    /// returns it (SPEC-0042 rule 2). Replaces any earlier request on the reply.
    [[nodiscard]] constexpr Reply capturePointer() const noexcept {
        return Reply{m_handled, CaptureRequest::Capture};
    }

    /// This reply, also asking the router to end the capture of the intent's pointer (SPEC-0042
    /// rule 4). Replaces any earlier request on the reply.
    [[nodiscard]] constexpr Reply releasePointer() const noexcept {
        return Reply{m_handled, CaptureRequest::Release};
    }

    /// The capture request this reply carries.
    [[nodiscard]] constexpr CaptureRequest captureRequest() const noexcept { return m_capture; }

    friend constexpr bool operator==(Reply, Reply) noexcept = default;

private:
    explicit constexpr Reply(bool handled, CaptureRequest capture = CaptureRequest::None) noexcept
        : m_handled{handled}
        , m_capture{capture} {}

    bool m_handled;
    CaptureRequest m_capture;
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
    /// 2-7), honoring pointer capture (SPEC-0042) and delivering hover changes
    /// first (SPEC-0043). Precondition: on the UI thread.
    [[nodiscard]] Reply route(const Intent& intent);

    /// Focuses `widget` (SPEC-0044 rule 2). Errors: NotFound if the handle doesn't resolve;
    /// InvalidArgument if the widget isn't focusable or isn't in this router's tree. Precondition:
    /// on the UI thread.
    [[nodiscard]] Expected<void> setFocus(WidgetHandle widget);

    /// Clears focus (SPEC-0044 rule 2). Precondition: on the UI thread.
    void clearFocus();

    /// The focused widget, or the null handle (SPEC-0044 rules 2, 7). A focused widget that is
    /// hidden counts as none until it shows again. Precondition: on the UI
    /// thread.
    [[nodiscard]] WidgetHandle focused() const;

    /// The widget that has captured `pointer`, or the null handle (SPEC-0042 rules 2-6). A handle
    /// whose widget has been destroyed is reported as null. Precondition: on the UI thread.
    [[nodiscard]] WidgetHandle captor(platform::PointerId pointer) const;

    /// The mouse cursor for the last routed intent that had a pointer position (SPEC-0051 rule 5):
    /// the first shape wanted along that intent's route, deepest widget first, asked after
    /// delivery; Arrow if no widget wants one, or nothing was hit, or before any such intent.
    /// Precondition: on the UI thread.
    [[nodiscard]] platform::CursorShape cursor() const;

private:
    /// Routes a keyboard intent along the focus route, then moves focus on an unhandled
    /// Navigate Next/Previous (SPEC-0044 rules 3-5).
    [[nodiscard]] Reply routeKeyboard(const Intent& intent, const Widget& root);

    /// Focuses the first living focusable widget of `route`, if any (SPEC-0044 rule 6).
    void focusOnRoute(const std::vector<WidgetHandle>& route, platform::WindowId window);

    /// Moves focus to `to` (null clears it), notifying the loser then the gainer (SPEC-0044
    /// rule 2).
    void changeFocus(WidgetHandle to, platform::WindowId window);

    /// Delivers `event` along `route` until handled (SPEC-0041 rules 4-5): the stopping reply and
    /// its receiver, or unhandled and the null handle. Skips disabled widgets, except `captor`.
    [[nodiscard]] std::pair<Reply, WidgetHandle>
    deliverAlong(const RoutedIntent& event, const std::vector<WidgetHandle>& route,
                 WidgetHandle captor);

    /// The first cursor wanted along `route` (deepest first) at `position`, skipping widgets that
    /// no longer live; Arrow if none wants one (SPEC-0051 rule 5).
    [[nodiscard]] platform::CursorShape cursorAlong(const std::vector<WidgetHandle>& route,
                                                    Point position) const;

    /// Delivers `intent` to `handle`'s widget alone, if it lives, ignoring the reply.
    void deliverTo(WidgetHandle handle, const Intent& intent);

    /// The living captor of `pointer`, or null; erases a capture whose captor has been destroyed
    /// (SPEC-0042 rules 3, 6).
    [[nodiscard]] const Widget* livingCaptor(platform::PointerId pointer);

    /// Applies the capture request of the reply that stopped an intent of `pointer` at `receiver`
    /// (SPEC-0042 rules 2, 4, 5).
    void updateCapture(platform::PointerId pointer, WidgetHandle receiver, CaptureRequest request,
                       bool pointerUp);

    /// Delivers the leaves and enters between `pointer`'s stored hover path and `path` (deepest
    /// first), then stores `path` (SPEC-0043 rules 2, 3, 6).
    void updateHover(platform::WindowId window, platform::PointerId pointer, Point position,
                     const std::vector<WidgetHandle>& path);

    UiContext* m_context;
    WidgetHandle m_root;
    /// Each captured pointer and its captor (SPEC-0042).
    std::vector<std::pair<platform::PointerId, WidgetHandle>> m_captures;
    /// Each pointer over the tree and its hover path, deepest first (SPEC-0043).
    std::vector<std::pair<platform::PointerId, std::vector<WidgetHandle>>> m_hover;
    /// The focused widget, possibly stale (SPEC-0044).
    WidgetHandle m_focused;
    /// See cursor() (SPEC-0051).
    platform::CursorShape m_cursor = platform::CursorShape::Arrow;
};

} // namespace coil::core
