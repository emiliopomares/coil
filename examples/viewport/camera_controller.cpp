#include "camera_controller.hpp"

#include "orbit_camera.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>

#include <optional>
#include <variant>

namespace viewport_demo {

namespace {

using coil::core::Reply;
using coil::foundation::Point;
using coil::foundation::Rect;

/// The drag a press starts, or nullopt for a button that starts none.
[[nodiscard]] std::optional<DragMode> dragFor(const coil::core::PointerDown& down) noexcept {
    switch (down.button) {
    case coil::platform::PointerButton::Primary:
        return down.modifiers.shift ? DragMode::Pan : DragMode::Orbit;
    case coil::platform::PointerButton::Secondary:
    case coil::platform::PointerButton::Middle:
        return DragMode::Pan;
    case coil::platform::PointerButton::Back:
    case coil::platform::PointerButton::Forward:
        break;
    }
    return std::nullopt;
}

/// `position` (root DIPs) relative to the view's top-left corner.
[[nodiscard]] Point inView(Point position, Rect view) noexcept {
    return {.x = position.x - view.left(), .y = position.y - view.top()};
}

} // namespace

std::optional<DragMode> CameraController::dragging() const noexcept {
    return m_drag ? std::optional{m_drag->mode} : std::nullopt;
}

void CameraController::reset() noexcept {
    m_camera = m_home;
    m_drag.reset();
}

void CameraController::zoom(float steps, coil::foundation::Size size) noexcept {
    m_camera.zoomAt(steps, coil::foundation::Point{.x = size.width / 2.0F, .y = size.height / 2.0F},
                    size);
}

CameraController::Outcome CameraController::handle(const coil::core::RoutedIntent& event,
                                                   Rect view) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        const std::optional<DragMode> mode = dragFor(*down);
        if (!mode || m_drag) {
            return {};
        }
        m_drag = Drag{.pointer = down->pointer, .mode = *mode, .last = down->position};
        return {.reply = Reply::handled().capturePointer(), .moved = false};
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        if (!m_drag || move->pointer != m_drag->pointer) {
            return {};
        }
        const float dx = move->position.x - m_drag->last.x;
        const float dy = move->position.y - m_drag->last.y;
        m_drag->last = move->position;
        if (m_drag->mode == DragMode::Orbit) {
            m_camera.orbit(dx, dy);
        } else {
            m_camera.pan(dx, dy, view.size);
        }
        return {.reply = Reply::handled(), .moved = dx != 0.0F || dy != 0.0F};
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent)) {
        if (!m_drag || up->pointer != m_drag->pointer) {
            return {};
        }
        m_drag.reset();
        return {.reply = Reply::handled().releasePointer(), .moved = false};
    }
    if (const auto* scroll = std::get_if<coil::core::Scroll>(&intent)) {
        if (scroll->deltaY == 0.0F) {
            return {};
        }
        m_camera.zoomAt(scroll->deltaY, inView(scroll->position, view), view.size);
        return {.reply = Reply::handled(), .moved = true};
    }
    return {};
}

} // namespace viewport_demo
