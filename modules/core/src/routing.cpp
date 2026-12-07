#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>

#include <algorithm>
#include <optional>
#include <type_traits>
#include <variant>
#include <vector>

namespace coil::core {

namespace {

/// The position of a positional intent (SPEC-0041 rule 2), or nothing for the others (rule 6).
std::optional<Point> positionOf(const Intent& intent) {
    return std::visit(
        [](const auto& value) -> std::optional<Point> {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, PointerMove> || std::is_same_v<T, PointerDown> ||
                          std::is_same_v<T, PointerUp> || std::is_same_v<T, Scroll>) {
                return value.position;
            } else {
                return std::nullopt;
            }
        },
        intent);
}

/// The pointer of a pointer intent (SPEC-0042 rule 1), or nothing for the others.
std::optional<platform::PointerId> pointerOf(const Intent& intent) {
    return std::visit(
        [](const auto& value) -> std::optional<platform::PointerId> {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, PointerMove> || std::is_same_v<T, PointerDown> ||
                          std::is_same_v<T, PointerUp>) {
                return value.pointer;
            } else {
                return std::nullopt;
            }
        },
        intent);
}

/// The entry of `captures` for `pointer`, or `captures.end()`.
template <typename Captures>
auto findCapture(Captures& captures, platform::PointerId pointer) {
    return std::ranges::find_if(captures,
                                [pointer](const auto& entry) { return entry.first == pointer; });
}

} // namespace

Reply IntentRouter::route(const Intent& intent) {
    COIL_EXPECTS(m_context->isUiThread());
    Widget* const root = m_context->resolve(m_root);
    const std::optional<Point> position = positionOf(intent);
    if (root == nullptr || !position.has_value()) {
        return Reply::unhandled(); // SPEC-0041 rules 6, 7.
    }
    const std::optional<platform::PointerId> pointer = pointerOf(intent);
    const auto capture = pointer.has_value() ? findCapture(m_captures, *pointer) : m_captures.end();
    const bool captured = capture != m_captures.end();

    // SPEC-0042 rule 3: a living captor replaces the hit test; rule 6: a dead one ends the capture.
    const Widget* start = nullptr;
    if (captured) {
        start = m_context->resolve(capture->second);
        if (start == nullptr) {
            m_captures.erase(capture);
        }
    }
    const bool viaCaptor = start != nullptr;
    if (!viaCaptor) {
        start = root->findWidgetAt(*position);
        if (start == nullptr) {
            return Reply::unhandled(); // SPEC-0041 rule 2.
        }
    }
    // SPEC-0041 rule 3: the route, fixed as handles before anything is delivered.
    std::vector<WidgetHandle> route;
    for (const Widget* widget = start; widget != nullptr; widget = widget->parent()) {
        route.push_back(widget->handle());
        if (widget == root) {
            break;
        }
    }
    // SPEC-0041 rules 4-5: deliver in order, skipping widgets destroyed on the way.
    const RoutedIntent event{intent, start->handle()};
    for (const WidgetHandle handle : route) {
        Widget* const receiver = m_context->resolve(handle);
        if (receiver == nullptr) {
            continue;
        }
        if (const Reply reply = receiver->onIntent(event); reply.isHandled()) {
            if (pointer.has_value()) {
                updateCapture(*pointer, handle, reply.captureRequest(),
                              std::holds_alternative<PointerUp>(intent));
            }
            return reply;
        }
    }
    if (pointer.has_value() && std::holds_alternative<PointerUp>(intent)) {
        updateCapture(*pointer, {}, CaptureRequest::None, true); // SPEC-0042 rule 5.
    }
    return Reply::unhandled();
}

void IntentRouter::updateCapture(platform::PointerId pointer, WidgetHandle receiver,
                                 CaptureRequest request, bool pointerUp) {
    const auto entry = findCapture(m_captures, pointer);
    if (request == CaptureRequest::Capture) { // Rule 2.
        if (entry != m_captures.end()) {
            entry->second = receiver;
        } else {
            m_captures.emplace_back(pointer, receiver);
        }
    } else if ((request == CaptureRequest::Release || pointerUp) && entry != m_captures.end()) {
        m_captures.erase(entry); // Rules 4, 5.
    }
}

WidgetHandle IntentRouter::captor(platform::PointerId pointer) const {
    static_cast<void>(m_hover); // Red stub (SPEC-0043): no hover yet.
    COIL_EXPECTS(m_context->isUiThread());
    const auto entry = findCapture(m_captures, pointer);
    if (entry == m_captures.end() || m_context->resolve(entry->second) == nullptr) {
        return {}; // Rule 6.
    }
    return entry->second;
}

} // namespace coil::core
