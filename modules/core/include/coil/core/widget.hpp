#pragma once

#include <coil/core/widget_handle.hpp>

namespace coil::core {

class UiContext;

/// Base class of every widget, built-in or custom (ADR-0005 Amendment 1, SPEC-0035). Construction
/// registers the widget in its context; destruction unregisters it. Neither copyable nor movable.
class Widget {
public:
    virtual ~Widget();
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;
    Widget(Widget&&) = delete;
    Widget& operator=(Widget&&) = delete;

    /// This widget's handle, issued at construction. Never null.
    [[nodiscard]] WidgetHandle handle() const noexcept;
    /// The context this widget is registered in.
    [[nodiscard]] UiContext& context() const noexcept;

protected:
    /// Registers this widget in `context`. Precondition: called on `context`'s UI thread.
    explicit Widget(UiContext& context);

private:
    UiContext* m_context;
    WidgetHandle m_handle;
};

} // namespace coil::core
