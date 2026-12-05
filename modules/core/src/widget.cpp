#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>

namespace coil::core {

// Red stub (SPEC-0035): not registered yet.
Widget::Widget(UiContext& context)
    : m_context{&context} {}

Widget::~Widget() = default;

WidgetHandle Widget::handle() const noexcept {
    return m_handle;
}

UiContext& Widget::context() const noexcept {
    return *m_context;
}

} // namespace coil::core
