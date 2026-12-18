#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>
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
                          std::is_same_v<T, PointerUp> || std::is_same_v<T, Scroll> ||
                          std::is_same_v<T, OpenContextMenu> || std::is_same_v<T, DropFiles>) {
                return value.position;
            } else {
                return std::nullopt;
            }
        },
        intent);
}

/// `intent` with its position in `receiver`'s own coordinates; nullopt if that changes nothing.
std::optional<Intent> inCoordinatesOf(const Widget& receiver, const Intent& intent) {
    std::optional<Intent> own;
    std::visit(
        [&](const auto& value) {
            if constexpr (requires { value.position; }) {
                if (const Point at = receiver.fromRoot(value.position); at != value.position) {
                    auto moved = value;
                    moved.position = at;
                    own = std::move(moved);
                }
            }
        },
        intent);
    return own;
}

/// The window, pointer and position of a pointer intent (SPEC-0042 rule 1, SPEC-0043 rule 1).
struct PointerContext {
    platform::WindowId window;
    platform::PointerId pointer;
    Point position;
};

/// The context of a pointer intent, or nothing for the others.
std::optional<PointerContext> pointerContext(const Intent& intent) {
    return std::visit(
        [](const auto& value) -> std::optional<PointerContext> {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, PointerMove> || std::is_same_v<T, PointerDown> ||
                          std::is_same_v<T, PointerUp>) {
                return PointerContext{
                    .window = value.window, .pointer = value.pointer, .position = value.position};
            } else {
                return std::nullopt;
            }
        },
        intent);
}

/// Whether `path` holds `handle`.
bool holds(const std::vector<WidgetHandle>& path, WidgetHandle handle) {
    return std::ranges::find(path, handle) != path.end();
}

/// The entry of a per-pointer table for `pointer`, or its end.
template <typename Captures>
auto findCapture(Captures& captures, platform::PointerId pointer) {
    return std::ranges::find_if(captures,
                                [pointer](const auto& entry) { return entry.first == pointer; });
}

/// `start` and its ancestors up to `root` (or the top), as handles.
std::vector<WidgetHandle> pathFrom(const Widget& start, const Widget& root) {
    std::vector<WidgetHandle> path;
    for (const Widget* widget = &start; widget != nullptr; widget = widget->parent()) {
        path.push_back(widget->handle());
        if (widget == &root) {
            break;
        }
    }
    return path;
}

/// Whether `intent` is a keyboard intent (SPEC-0044 rule 1).
bool isKeyboard(const Intent& intent) {
    return std::holds_alternative<Activate>(intent) || std::holds_alternative<Cancel>(intent) ||
           std::holds_alternative<Navigate>(intent) || std::holds_alternative<TextInput>(intent) ||
           std::holds_alternative<Edit>(intent) || std::holds_alternative<ComposeText>(intent);
}

/// The tab order of `root`'s tree: its focusable widgets in depth-first pre-order (SPEC-0044
/// rule 1).
std::vector<WidgetHandle> tabOrder(const Widget& root) {
    std::vector<WidgetHandle> order;
    std::vector<const Widget*> pending{&root};
    while (!pending.empty()) {
        const Widget* const widget = pending.back();
        pending.pop_back();
        if (widget->isFocusable()) {
            order.push_back(widget->handle());
        }
        for (std::size_t index = widget->childCount(); index > 0; --index) {
            pending.push_back(&widget->childAt(index - 1));
        }
    }
    return order;
}

/// The widget after (or before) `current` in `order`, wrapping; the first (or last) when
/// `current` isn't in it (SPEC-0044 rule 5). Precondition: `order` is not empty.
WidgetHandle neighbour(const std::vector<WidgetHandle>& order, WidgetHandle current, bool forward) {
    const auto at = std::ranges::find(order, current);
    if (at == order.end()) {
        return forward ? order.front() : order.back();
    }
    if (forward) {
        return std::next(at) == order.end() ? order.front() : *std::next(at);
    }
    return at == order.begin() ? order.back() : *std::prev(at);
}

} // namespace

Reply IntentRouter::route(const Intent& intent) {
    COIL_EXPECTS(m_context->isUiThread());
    Widget* const root = m_context->resolve(m_root);
    const std::optional<Point> position = positionOf(intent);
    if (root == nullptr) {
        m_hover.clear(); // SPEC-0043 §4.3: nothing living to hover.
        m_drag.reset();
        return Reply::unhandled(); // SPEC-0041 rule 7.
    }
    if (m_drag && routeDrag(intent, *root)) {
        return Reply::handled();
    }
    if (isKeyboard(intent)) {
        return routeKeyboard(intent, *root); // SPEC-0044 rules 3-5.
    }
    if (!position.has_value()) {
        return Reply::unhandled(); // SPEC-0043 rule 7, SPEC-0044 rule 8.
    }
    const std::optional<PointerContext> context = pointerContext(intent);
    // SPEC-0042 rule 3: a living captor replaces the hit test.
    const Widget* start = context.has_value() ? livingCaptor(context->pointer) : nullptr;
    const WidgetHandle captor = start != nullptr ? start->handle() : WidgetHandle{};
    if (const auto* const move = std::get_if<PointerMove>(&intent);
        move != nullptr && start == nullptr && beginDrag(*move)) {
        moveDrag(move->position, *root);
        return Reply::handled();
    }
    if (start == nullptr) {
        start = hitAt(*position, *root);
    }
    if (start == nullptr) {
        if (context.has_value()) {
            updateHover(context->window, context->pointer, context->position, {});
            m_lastPointer = std::pair{context->pointer, context->position};
            m_pressedOn = {};
        }
        m_cursor = platform::CursorShape::Arrow; // SPEC-0051 rule 5.
        return Reply::unhandled();               // SPEC-0041 rule 2.
    }
    // SPEC-0041 rule 3: the route, fixed as handles before anything is delivered.
    const std::vector<WidgetHandle> route = pathFrom(*start, *root);
    // Taken now: hover handlers below may destroy `start`.
    const RoutedIntent event{intent, start->handle()};
    if (context.has_value()) {
        // SPEC-0043 rules 1-2: the route is the new hover path.
        updateHover(context->window, context->pointer, context->position, route);
    }
    if (const auto* const pressed = std::get_if<PointerDown>(&intent); pressed != nullptr) {
        focusOnRoute(route, pressed->window); // SPEC-0044 rule 6.
    }
    if (context.has_value()) {
        m_lastPointer = std::pair{context->pointer, context->position};
        if (std::holds_alternative<PointerDown>(intent)) {
            m_pressedOn = route.front();
        } else if (m_pressedOn != route.front()) {
            m_pressedOn = {};
        }
    }
    const auto [reply, receiver] = deliverAlong(event, route, captor);
    applyFocus(reply, std::visit([](const auto& value) { return value.window; }, intent));
    if (reply.isHandled()) {
        if (context.has_value()) {
            updateCapture(context->pointer, receiver, reply.captureRequest(),
                          std::holds_alternative<PointerUp>(intent));
        }
    } else if (context.has_value() && std::holds_alternative<PointerUp>(intent)) {
        updateCapture(context->pointer, {}, CaptureRequest::None, true); // SPEC-0042 rule 5.
    }
    notePress(intent, route);
    m_cursor = cursorAlong(route, *position); // SPEC-0051 rule 5: asked after delivery.
    return reply;
}

void IntentRouter::notePress(const Intent& intent, const std::vector<WidgetHandle>& route) {
    const auto* const down = std::get_if<PointerDown>(&intent);
    if (down != nullptr && down->button == platform::PointerButton::Primary &&
        captor(down->pointer).isNull()) {
        m_press = Press{.pointer = down->pointer, .position = down->position, .route = route};
    } else if (down != nullptr || std::holds_alternative<PointerUp>(intent)) {
        m_press.reset();
    }
}

bool IntentRouter::beginDrag(const PointerMove& move) {
    if (!m_press || m_press->pointer != move.pointer ||
        std::hypot(move.position.x - m_press->position.x, move.position.y - m_press->position.y) <
            kDragDistance) {
        return false;
    }
    const Press press = std::exchange(m_press, std::nullopt).value_or(Press{}); // Asked once.
    for (const WidgetHandle handle : press.route) {
        Widget* const widget = m_context->resolve(handle);
        if (widget == nullptr || !widget->isEnabled()) {
            continue;
        }
        if (std::optional<DragPayload> payload =
                widget->startDrag(widget->fromRoot(press.position))) {
            m_drag = ActiveDrag{.payload = std::move(*payload),
                                .position = move.position,
                                .source = handle,
                                .target = {}};
            m_dragPointer = move.pointer;
            // Nothing is hovered, pressed or explained during a drag.
            updateHover(move.window, move.pointer, move.position, {});
            return true;
        }
    }
    return false;
}

bool IntentRouter::routeDrag(const Intent& intent, Widget& root) {
    if (std::holds_alternative<Cancel>(intent)) {
        endDrag(false);
        return true;
    }
    const std::optional<PointerContext> context = pointerContext(intent);
    if (!context || context->pointer != m_dragPointer) {
        return false;
    }
    const auto* const up = std::get_if<PointerUp>(&intent);
    const bool ends = up != nullptr && up->button == platform::PointerButton::Primary;
    if (ends || std::holds_alternative<PointerMove>(intent)) {
        moveDrag(context->position, root);
    }
    if (ends) {
        m_lastPointer = std::pair{context->pointer, context->position};
        endDrag(true);
    }
    return true;
}

void IntentRouter::setOverlays(std::vector<Overlay> overlays) {
    COIL_EXPECTS(m_context->isUiThread());
    m_overlays = std::move(overlays);
}

Widget* IntentRouter::hitAt(Point position, Widget& root) const {
    for (const Overlay& overlay : std::views::reverse(m_overlays)) {
        if (Widget* const widget = m_context->resolve(overlay.widget);
            widget != nullptr && position.x >= overlay.area.left() &&
            position.x < overlay.area.right() && position.y >= overlay.area.top() &&
            position.y < overlay.area.bottom()) {
            if (Widget* const hit = widget->findWidgetAtWithin(position, overlay.area)) {
                return hit;
            }
        }
    }
    return root.findWidgetAt(position);
}

void IntentRouter::moveDrag(Point position, Widget& root) {
    if (!m_drag) {
        return;
    }
    m_drag->position = position;
    const ActiveDrag drag = *m_drag;
    WidgetHandle target;
    if (const Widget* const start = hitAt(position, root); start != nullptr) {
        for (const WidgetHandle handle : pathFrom(*start, root)) {
            Widget* const widget = m_context->resolve(handle);
            if (widget != nullptr && widget->isEnabled() &&
                widget->dragOver(
                    {.payload = drag.payload, .position = widget->fromRoot(position)})) {
                target = handle;
                break;
            }
        }
    }
    if (Widget* const left = m_context->resolve(drag.target);
        left != nullptr && target != drag.target) {
        left->dragLeft();
    }
    m_drag->target = target;
    m_cursor = target.isNull() ? platform::CursorShape::Arrow : platform::CursorShape::Move;
}

void IntentRouter::endDrag(bool drop) {
    const std::optional<ActiveDrag> drag = std::exchange(m_drag, std::nullopt);
    if (!drag) {
        return;
    }
    m_cursor = platform::CursorShape::Arrow;
    Widget* const target = m_context->resolve(drag->target);
    if (target != nullptr && drop) {
        target->takeDrop({.payload = drag->payload, .position = target->fromRoot(drag->position)});
    } else if (target != nullptr) {
        target->dragLeft();
    }
    if (Widget* const source = m_context->resolve(drag->source); source != nullptr) {
        source->dragEnded(drop && target != nullptr);
    }
}

const std::optional<ActiveDrag>& IntentRouter::drag() const {
    COIL_EXPECTS(m_context->isUiThread());
    return m_drag;
}

void IntentRouter::cancelDrag() {
    COIL_EXPECTS(m_context->isUiThread());
    endDrag(false);
}

platform::CursorShape IntentRouter::cursorAlong(const std::vector<WidgetHandle>& route,
                                                Point position) const {
    for (const WidgetHandle handle : route) {
        if (const Widget* const widget = m_context->resolve(handle); widget != nullptr) {
            if (const std::optional<platform::CursorShape> shape =
                    widget->cursor(widget->fromRoot(position))) {
                return *shape;
            }
        }
    }
    return platform::CursorShape::Arrow;
}

platform::CursorShape IntentRouter::cursor() const {
    COIL_EXPECTS(m_context->isUiThread());
    return m_cursor;
}

const Widget* IntentRouter::livingCaptor(platform::PointerId pointer) {
    const auto capture = findCapture(m_captures, pointer);
    if (capture == m_captures.end()) {
        return nullptr;
    }
    const Widget* const captor = m_context->resolve(capture->second);
    if (captor == nullptr) {
        m_captures.erase(capture); // SPEC-0042 rule 6: a dead captor ends the capture.
    }
    return captor;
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

void IntentRouter::updateHover(platform::WindowId window, platform::PointerId pointer,
                               Point position, const std::vector<WidgetHandle>& path) {
    const auto entry = findCapture(m_hover, pointer);
    const std::vector<WidgetHandle> old =
        entry != m_hover.end() ? entry->second : std::vector<WidgetHandle>{};
    // Rule 2: leaves deepest first, then enters outermost first.
    const Intent leave = PointerLeave{.window = window, .pointer = pointer, .position = position};
    for (const WidgetHandle handle : old) {
        if (!holds(path, handle)) {
            deliverTo(handle, leave);
        }
    }
    const Intent enter = PointerEnter{.window = window, .pointer = pointer, .position = position};
    for (const WidgetHandle handle : std::views::reverse(path)) {
        if (!holds(old, handle)) {
            deliverTo(handle, enter);
        }
    }
    // Looked up again: the table is not touched by handlers, but stays correct if it were.
    if (const auto stored = findCapture(m_hover, pointer); stored != m_hover.end()) {
        if (path.empty()) {
            m_hover.erase(stored);
        } else {
            stored->second = path;
        }
    } else if (!path.empty()) {
        m_hover.emplace_back(pointer, path);
    }
}

Expected<void> IntentRouter::setFocus(WidgetHandle widget) {
    COIL_EXPECTS(m_context->isUiThread());
    const Widget* const target = m_context->resolve(widget);
    if (target == nullptr) {
        return makeUnexpected(ErrorCode::NotFound, "setFocus: the widget does not exist");
    }
    const Widget* const root = m_context->resolve(m_root);
    bool inTree = false;
    for (const Widget* ancestor = target; ancestor != nullptr && !inTree;
         ancestor = ancestor->parent()) {
        inTree = ancestor == root;
    }
    if (!target->isFocusable() || !inTree) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "setFocus: the widget is not focusable or not in this tree");
    }
    changeFocus(widget, {});
    return {};
}

void IntentRouter::applyFocus(Reply reply, platform::WindowId window) {
    if (reply.focusRequest().isNull()) {
        return;
    }
    const Widget* const target = m_context->resolve(reply.focusRequest());
    const Widget* const root = m_context->resolve(m_root);
    if (target != nullptr && root != nullptr && target->isFocusable() &&
        holds(pathFrom(*target, *root), m_root)) {
        changeFocus(reply.focusRequest(), window);
    }
}

std::optional<HoveredTooltip> IntentRouter::tooltip() const {
    COIL_EXPECTS(m_context->isUiThread());
    if (!m_lastPointer || !captor(m_lastPointer->first).isNull()) {
        return std::nullopt;
    }
    const auto hovered = findCapture(m_hover, m_lastPointer->first);
    if (hovered == m_hover.end() || hovered->second.front() == m_pressedOn) {
        return std::nullopt;
    }
    for (const WidgetHandle handle : hovered->second) {
        if (const Widget* const widget = m_context->resolve(handle); widget != nullptr) {
            if (std::string text = widget->tooltip(widget->fromRoot(m_lastPointer->second));
                !text.empty()) {
                return HoveredTooltip{
                    .widget = handle, .text = std::move(text), .position = m_lastPointer->second};
            }
        }
    }
    return std::nullopt;
}

void IntentRouter::clearFocus() {
    COIL_EXPECTS(m_context->isUiThread());
    changeFocus({}, {});
}

WidgetHandle IntentRouter::focused() const {
    COIL_EXPECTS(m_context->isUiThread());
    const Widget* const widget = m_context->resolve(m_focused);
    return widget != nullptr && widget->isVisible() ? m_focused : WidgetHandle{}; // Rule 7.
}

Reply IntentRouter::routeKeyboard(const Intent& intent, const Widget& root) {
    if (const Widget* const focus = m_context->resolve(focused()); focus != nullptr) {
        // Rule 3: the focus route, as for pointer intents.
        const RoutedIntent event{intent, m_focused};
        if (const auto [reply, receiver] = deliverAlong(event, pathFrom(*focus, root), {});
            reply.isHandled()) {
            applyFocus(reply, std::visit([](const auto& value) { return value.window; }, intent));
            return reply;
        }
    }
    // Rule 5: an unhandled Next/Previous moves focus through the tab order.
    const auto* const navigate = std::get_if<Navigate>(&intent);
    if (navigate == nullptr || (navigate->direction != NavigationDirection::Next &&
                                navigate->direction != NavigationDirection::Previous)) {
        return Reply::unhandled();
    }
    const Widget* const liveRoot = m_context->resolve(m_root); // Handlers may have destroyed it.
    const std::vector<WidgetHandle> order =
        liveRoot != nullptr ? tabOrder(*liveRoot) : std::vector<WidgetHandle>{};
    if (order.empty()) {
        return Reply::unhandled();
    }
    changeFocus(neighbour(order, focused(), navigate->direction == NavigationDirection::Next),
                navigate->window);
    return Reply::handled();
}

void IntentRouter::focusOnRoute(const std::vector<WidgetHandle>& route, platform::WindowId window) {
    for (const WidgetHandle handle : route) {
        if (const Widget* const widget = m_context->resolve(handle);
            widget != nullptr && widget->isFocusable()) {
            changeFocus(handle, window);
            return;
        }
    }
}

void IntentRouter::changeFocus(WidgetHandle to, platform::WindowId window) {
    // Rule 7: a destroyed focus is no focus. A hidden one still hears that it lost it.
    const WidgetHandle from = m_context->resolve(m_focused) != nullptr ? m_focused : WidgetHandle{};
    if (from == to) {
        return;
    }
    m_focused = to;
    // Rule 2: the loser, then the gainer.
    const Intent lost = FocusLost{.window = window};
    deliverTo(from, lost);
    const Intent gained = FocusGained{.window = window};
    deliverTo(to, gained);
}

std::pair<Reply, WidgetHandle> IntentRouter::deliverAlong(const RoutedIntent& event,
                                                          const std::vector<WidgetHandle>& route,
                                                          WidgetHandle captor) {
    // SPEC-0041 rules 4-5: in order, skipping widgets destroyed on the way.
    for (const WidgetHandle handle : route) {
        Widget* const receiver = m_context->resolve(handle);
        if (receiver == nullptr || (handle != captor && !receiver->isEnabled())) {
            continue;
        }
        const std::optional<Intent> own = inCoordinatesOf(*receiver, event.intent());
        const RoutedIntent delivered{own ? *own : event.intent(), event.target()};
        if (const Reply reply = receiver->onIntent(delivered); reply.isHandled()) {
            return {reply, handle};
        }
    }
    return {Reply::unhandled(), WidgetHandle{}};
}

void IntentRouter::deliverTo(WidgetHandle handle, const Intent& intent) {
    // SPEC-0043 rule 3, SPEC-0044 rule 2: one living receiver, reply ignored.
    if (Widget* const receiver = m_context->resolve(handle); receiver != nullptr) {
        const std::optional<Intent> own = inCoordinatesOf(*receiver, intent);
        static_cast<void>(receiver->onIntent(RoutedIntent{own ? *own : intent, handle}));
    }
}

WidgetHandle IntentRouter::captor(platform::PointerId pointer) const {
    COIL_EXPECTS(m_context->isUiThread());
    const auto entry = findCapture(m_captures, pointer);
    if (entry == m_captures.end() || m_context->resolve(entry->second) == nullptr) {
        return {}; // Rule 6.
    }
    return entry->second;
}

} // namespace coil::core
