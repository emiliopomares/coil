#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>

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

} // namespace

Reply IntentRouter::route(const Intent& intent) {
    COIL_EXPECTS(m_context->isUiThread());
    Widget* const root = m_context->resolve(m_root);
    const std::optional<Point> position = positionOf(intent);
    if (root == nullptr || !position.has_value()) {
        return Reply::unhandled(); // Rules 6, 7.
    }
    const Widget* const hit = root->findWidgetAt(*position);
    if (hit == nullptr) {
        return Reply::unhandled(); // Rule 2.
    }
    // Rule 3: the route, fixed as handles before anything is delivered.
    std::vector<WidgetHandle> route;
    for (const Widget* widget = hit; widget != nullptr; widget = widget->parent()) {
        route.push_back(widget->handle());
        if (widget == root) {
            break;
        }
    }
    // Rules 4-5: deliver in order, skipping widgets destroyed on the way.
    const RoutedIntent event{intent, hit->handle()};
    for (const WidgetHandle handle : route) {
        Widget* const receiver = m_context->resolve(handle);
        if (receiver == nullptr) {
            continue;
        }
        if (const Reply reply = receiver->onIntent(event); reply.isHandled()) {
            return reply;
        }
    }
    return Reply::unhandled();
}

WidgetHandle IntentRouter::captor(platform::PointerId pointer) const {
    // Red stub (SPEC-0042): no capture yet.
    static_cast<void>(pointer);
    static_cast<void>(m_captures);
    return {};
}

} // namespace coil::core
