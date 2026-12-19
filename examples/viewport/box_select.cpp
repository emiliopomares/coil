#include "box_select.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>

#include <algorithm>
#include <optional>
#include <variant>

namespace viewport_demo {

namespace {

using coil::core::Reply;
using coil::foundation::Point;
using coil::foundation::Rect;

[[nodiscard]] bool holdsCommand(coil::platform::KeyModifiers held) noexcept {
    const coil::platform::KeyModifiers command = coil::platform::commandModifier();
    return (command.super && held.super) || (command.control && held.control);
}

/// The rectangle with corners `a` and `b`.
[[nodiscard]] Rect spanning(Point a, Point b) noexcept {
    const float left = std::min(a.x, b.x);
    const float top = std::min(a.y, b.y);
    return Rect{.origin = {.x = left, .y = top},
                .size = {.width = std::max(a.x, b.x) - left, .height = std::max(a.y, b.y) - top}};
}

} // namespace

BoxSelect::Outcome BoxSelect::handle(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        if (m_drag || down->button != coil::platform::PointerButton::Primary ||
            !holdsCommand(down->modifiers)) {
            return {};
        }
        m_drag = Drag{.pointer = down->pointer,
                      .from = down->position,
                      .to = down->position,
                      .adds = down->modifiers.shift};
        return {.reply = Reply::handled().capturePointer()};
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        if (!m_drag || move->pointer != m_drag->pointer) {
            return {};
        }
        m_drag->to = move->position;
        return {.reply = Reply::handled()};
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent)) {
        if (!m_drag || up->pointer != m_drag->pointer) {
            return {};
        }
        const Drag done = *m_drag;
        m_drag.reset();
        return {.reply = Reply::handled().releasePointer(),
                .finished = spanning(done.from, up->position),
                .adds = done.adds};
    }
    return {};
}

std::optional<Rect> BoxSelect::rect() const noexcept {
    if (!m_drag) {
        return std::nullopt;
    }
    return spanning(m_drag->from, m_drag->to);
}

} // namespace viewport_demo
