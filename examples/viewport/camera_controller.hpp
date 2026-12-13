#pragma once

#include "orbit_camera.hpp"

#include <coil/core/routing.hpp>
#include <coil/foundation/geometry.hpp>

#include <cstdint>
#include <optional>

namespace viewport_demo {

/// What a drag in the view does.
enum class DragMode : std::uint8_t { Orbit, Pan };

/// Turns the intents a viewport receives into camera moves, trackpad-friendly:
/// - primary drag orbits; secondary or middle drag, or Shift + primary drag, pans;
/// - scrolling (wheel or two-finger trackpad) zooms towards the ground point under the pointer.
/// A drag captures its pointer, and ends when that pointer's button goes up.
class CameraController {
public:
    explicit CameraController(OrbitCamera camera) noexcept
        : m_camera{camera}
        , m_home{camera} {}

    /// The result of handle(): the viewport's reply, and whether the camera moved.
    struct Outcome {
        coil::core::Reply reply = coil::core::Reply::unhandled();
        bool moved = false;
    };

    /// Handles `event`, delivered to a viewport whose content covers `view` (root DIPs).
    [[nodiscard]] Outcome handle(const coil::core::RoutedIntent& event,
                                 coil::foundation::Rect view);

    [[nodiscard]] const OrbitCamera& camera() const noexcept { return m_camera; }

    /// The drag in progress, if any.
    [[nodiscard]] std::optional<DragMode> dragging() const noexcept;

    /// Back to the camera the controller was made with; ends any drag.
    void reset() noexcept;

    /// Zooms by `steps` wheel steps (positive: in) towards the middle of a view `size` DIPs big,
    /// as the wheel would with the pointer there.
    void zoom(float steps, coil::foundation::Size size) noexcept;

private:
    struct Drag {
        coil::platform::PointerId pointer;
        DragMode mode = DragMode::Orbit;
        coil::foundation::Point last;
    };

    OrbitCamera m_camera;
    OrbitCamera m_home;
    std::optional<Drag> m_drag;
};

} // namespace viewport_demo
