#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/testing/recording_widget.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace coil::core::testing {

namespace {

/// The pointer id an intent carries, or 0 (rule 1).
std::uint64_t pointerOf(const Intent& intent) {
    return std::visit(
        [](const auto& value) -> std::uint64_t {
            if constexpr (requires { value.pointer; }) {
                return value.pointer.value;
            } else {
                return 0;
            }
        },
        intent);
}

} // namespace

std::string_view intentName(const Intent& intent) {
    return *std::next(kIntentNames.begin(), static_cast<std::ptrdiff_t>(intent.index())); // Rule 5.
}

std::ostream& operator<<(std::ostream& os, const Delivery& delivery) {
    return os << "{" << delivery.receiver << ", " << delivery.type << ", P" << delivery.pointer
              << "}"; // Rule 7.
}

RecordingWidget::RecordingWidget(UiContext& context, std::string name, DeliveryLog& log)
    : Widget(context)
    , m_name{std::move(name)}
    , m_log{&log} {}

void RecordingWidget::setDefaultReply(Reply reply) {
    m_default = reply;
}

void RecordingWidget::setReplyAt(std::size_t index, Reply reply) {
    m_replies.at(index) = reply;
}

void RecordingWidget::setActionAt(std::size_t index, std::function<void()> action) {
    m_actions.at(index) = std::move(action);
}

void RecordingWidget::ignoreAt(std::size_t index) {
    m_ignored.at(index) = true;
}

Reply RecordingWidget::onIntent(const RoutedIntent& event) {
    const std::size_t index = event.intent().index();
    if (m_ignored.at(index)) {
        return Reply::unhandled(); // Rule 4.
    }
    m_log->push_back(Delivery{.receiver = m_name,
                              .type = intentName(event.intent()),
                              .pointer = pointerOf(event.intent()),
                              .target = event.target()});        // Rule 1.
    const Reply reply = m_replies.at(index).value_or(m_default); // Rule 2.
    if (m_actions.at(index)) {
        // Rule 3: the action may destroy this widget; run a copy and touch nothing afterwards.
        const std::function<void()> action = m_actions.at(index);
        action();
    }
    return reply;
}

RecordingWidget& addRecordingChild(Widget& parent, std::string name, DeliveryLog& log,
                                   layout::ModifierChain chain) {
    RecordingWidget& child =
        parent.addChild(std::make_unique<RecordingWidget>(parent.context(), std::move(name), log));
    const Expected<void> result = child.setModifiers(std::move(chain));
    COIL_EXPECTS(result.has_value());
    return child;
}

Intent pointerMove(platform::PointerId pointer, Point position) {
    return PointerMove{.window = {}, .pointer = pointer, .position = position};
}

Intent pointerDown(platform::PointerId pointer, Point position) {
    return PointerDown{.window = {},
                       .pointer = pointer,
                       .button = platform::PointerButton::Primary,
                       .position = position};
}

Intent pointerUp(platform::PointerId pointer, Point position) {
    return PointerUp{.window = {},
                     .pointer = pointer,
                     .button = platform::PointerButton::Primary,
                     .position = position};
}

Intent scrollAt(Point position) {
    return Scroll{.window = {}, .position = position, .deltaX = 0.0F, .deltaY = 1.0F};
}

} // namespace coil::core::testing
