#pragma once

#include <coil/core/widget_handle.hpp>

#include <cstddef>

namespace coil::core {

class Widget;

/// Owns the registry of live widgets (ADR-0005, SPEC-0035) and is bound to the thread that creates
/// it, its UI thread (ADR-0010). Neither copyable nor movable. Must outlive every widget registered
/// in it.
class UiContext {
public:
    UiContext();
    /// Precondition: no widget is registered.
    ~UiContext();
    UiContext(const UiContext&) = delete;
    UiContext& operator=(const UiContext&) = delete;
    UiContext(UiContext&&) = delete;
    UiContext& operator=(UiContext&&) = delete;

    /// The live widget `handle` refers to, or nullptr if the handle is null or stale. The pointer
    /// is valid only until the widget is destroyed: don't store it (ADR-0005). Precondition: called
    /// on the UI thread.
    [[nodiscard]] Widget* resolve(WidgetHandle handle) const;

    /// The number of live widgets registered in this context. Precondition: on the UI thread.
    [[nodiscard]] std::size_t widgetCount() const;
};

} // namespace coil::core
