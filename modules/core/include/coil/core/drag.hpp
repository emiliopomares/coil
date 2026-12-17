#pragma once

#include <coil/core/widget_handle.hpp>
#include <coil/foundation/geometry.hpp>

#include <any>
#include <concepts>
#include <memory>
#include <string>
#include <utility>

namespace coil::core {

/// What is dragged from one widget to another: any value, which the target asks for by its type,
/// and a few words that stand for it at the pointer. Copies share the value.
class DragPayload {
public:
    template <std::copy_constructible T>
    DragPayload(std::string label, T value)
        : m_label{std::move(label)}
        , m_value{std::make_shared<const std::any>(std::move(value))} {}

    [[nodiscard]] const std::string& label() const noexcept { return m_label; }

    /// The value if it is a T, else nullptr.
    template <typename T>
    [[nodiscard]] const T* get() const noexcept {
        return std::any_cast<T>(m_value.get());
    }

private:
    std::string m_label;
    std::shared_ptr<const std::any> m_value;
};

/// A payload over a widget that may take it.
struct DragEvent {
    DragPayload payload;
    foundation::Point position; ///< Of the pointer (DIPs, the widget's own coordinates).
};

/// A drag under way.
struct ActiveDrag {
    DragPayload payload;
    foundation::Point position; ///< Of the pointer (root coordinates, DIPs).
    WidgetHandle source;
    /// The widget that would take it here, or the null handle.
    WidgetHandle target;
};

} // namespace coil::core
