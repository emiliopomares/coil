#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>

namespace coil::core {

Widget::Widget(UiContext& context)
    : m_context{&context}
    , m_handle{context.add(*this, WidgetRegistration{})} {}

Widget::~Widget() {
    m_context->remove(m_handle, WidgetRegistration{});
}

WidgetHandle Widget::handle() const noexcept {
    return m_handle;
}

UiContext& Widget::context() const noexcept {
    return *m_context;
}

} // namespace coil::core
