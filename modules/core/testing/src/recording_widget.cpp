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
#include <functional>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>

namespace coil::core::testing {

// Red stubs (SPEC-0045): everything below except the constructor and addRecordingChild.

std::string_view intentName(const Intent& intent) {
    static_cast<void>(intent);
    return {};
}

std::ostream& operator<<(std::ostream& os, const Delivery& delivery) {
    static_cast<void>(delivery);
    return os;
}

RecordingWidget::RecordingWidget(UiContext& context, std::string name, DeliveryLog& log)
    : Widget(context)
    , m_name{std::move(name)}
    , m_log{&log} {}

void RecordingWidget::setDefaultReply(Reply reply) {
    static_cast<void>(reply);
    static_cast<void>(m_default);
}

void RecordingWidget::setReplyAt(std::size_t index, Reply reply) {
    static_cast<void>(index);
    static_cast<void>(reply);
    static_cast<void>(m_replies);
}

void RecordingWidget::setActionAt(std::size_t index, std::function<void()> action) {
    static_cast<void>(index);
    const std::function<void()> discarded = std::move(action);
    static_cast<void>(m_actions);
}

void RecordingWidget::ignoreAt(std::size_t index) {
    static_cast<void>(index);
    static_cast<void>(m_ignored);
}

Reply RecordingWidget::onIntent(const RoutedIntent& event) {
    static_cast<void>(event);
    static_cast<void>(m_log);
    static_cast<void>(m_default);
    static_cast<void>(m_replies);
    static_cast<void>(m_actions);
    static_cast<void>(m_ignored);
    return Reply::unhandled();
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
    static_cast<void>(pointer);
    static_cast<void>(position);
    return Activate{.window = {}};
}

Intent pointerDown(platform::PointerId pointer, Point position) {
    static_cast<void>(pointer);
    static_cast<void>(position);
    return Activate{.window = {}};
}

Intent pointerUp(platform::PointerId pointer, Point position) {
    static_cast<void>(pointer);
    static_cast<void>(position);
    return Activate{.window = {}};
}

Intent scrollAt(Point position) {
    static_cast<void>(position);
    return Activate{.window = {}};
}

} // namespace coil::core::testing
