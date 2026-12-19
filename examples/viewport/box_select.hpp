#pragma once

#include <coil/core/routing.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>

#include <optional>

namespace viewport_demo {

/// Drawing out a selection rectangle over the 3D view: a primary press with the platform's command
/// modifier (Command on macOS, Control elsewhere) starts it, moving that pointer stretches it from
/// the press, and releasing the button ends it. Shift held at the press asks to add what the
/// rectangle takes to the selection rather than replace it. A plain drag is left to the camera.
class BoxSelect {
public:
    struct Outcome {
        coil::core::Reply reply = coil::core::Reply::unhandled();
        /// Set on release: the rectangle drawn out (root DIPs).
        std::optional<coil::foundation::Rect> finished;
        bool adds = false; ///< With `finished`: Shift was held at the press.
    };

    /// Takes `event` if it starts, stretches or ends a rectangle; leaves anything else unhandled.
    [[nodiscard]] Outcome handle(const coil::core::RoutedIntent& event);

    /// The rectangle being drawn out, if any (root DIPs).
    [[nodiscard]] std::optional<coil::foundation::Rect> rect() const noexcept;

private:
    struct Drag {
        coil::platform::PointerId pointer;
        coil::foundation::Point from;
        coil::foundation::Point to;
        bool adds = false;
    };

    std::optional<Drag> m_drag;
};

} // namespace viewport_demo
