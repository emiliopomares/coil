#include <coil/core/ui_context.hpp>
#include <coil/core/widget_handle.hpp>

#include <cstddef>

namespace coil::core {

class Widget;

// Red stubs (SPEC-0035): an always-empty registry with no checks.
UiContext::UiContext() = default;

UiContext::~UiContext() = default;

Widget* UiContext::resolve(WidgetHandle /*handle*/) const {
    return nullptr;
}

std::size_t UiContext::widgetCount() const {
    return 0;
}

} // namespace coil::core
