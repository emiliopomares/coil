#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>

#include <cstddef>
#include <memory>
#include <utility>

namespace coil::core {

Widget::Widget(UiContext& context)
    : m_context{&context}
    , m_handle{context.add(*this, WidgetRegistration{})} {}

// Red stub (SPEC-0036): children destroyed first to last, before unregistering.
Widget::~Widget() {
    for (std::unique_ptr<Widget>& child : m_children) {
        child.reset();
    }
    m_context->remove(m_handle, WidgetRegistration{});
}

WidgetHandle Widget::handle() const noexcept {
    return m_handle;
}

UiContext& Widget::context() const noexcept {
    return *m_context;
}

// Red stubs (SPEC-0036): children are owned but not ordered, parented or checked.
void Widget::insertOwned(std::size_t /*index*/, std::unique_ptr<Widget> child) {
    m_children.push_back(std::move(child));
}

void Widget::removeChild(Widget& /*child*/) {}

std::unique_ptr<Widget> Widget::takeChild(Widget& /*child*/) {
    return nullptr;
}

Widget* Widget::parent() const noexcept {
    return m_parent;
}

std::size_t Widget::childCount() const noexcept {
    return 0;
}

Widget& Widget::childAt(std::size_t /*index*/) const {
    return *m_context->resolve(m_handle);
}

} // namespace coil::core
