#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/surface.hpp>
#include <coil/widgets/viewport.hpp>

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

namespace coil::widgets {

namespace {

/// ceil(side x scale) in pixels; 0 if that is not finite, negative or too large.
std::uint32_t pixels(float side, float scale) {
    const float value = std::ceil(side * scale);
    if (!std::isfinite(value) || value <= 0.0F ||
        value > static_cast<float>(std::numeric_limits<std::uint32_t>::max()) / 2.0F) {
        return 0;
    }
    return static_cast<std::uint32_t>(value);
}

} // namespace

std::unique_ptr<Viewport> Viewport::create(core::UiContext& context) {
    return std::make_unique<Viewport>(ConstructionKey{}, context);
}

Viewport::Viewport(ConstructionKey /*key*/, core::UiContext& context)
    : Widget(context) {}

void Viewport::setSurface(std::optional<render::SurfaceId> surface) {
    if (surface != m_surface) {
        m_surface = surface;
        invalidate();
    }
}

void Viewport::setBackground(render::Color background) {
    m_background = background;
    invalidate();
}

render::SurfaceSize Viewport::pixelSize(float scale) const noexcept {
    return render::SurfaceSize{.width = pixels(contentBounds().size.width, scale),
                               .height = pixels(contentBounds().size.height, scale)};
}

void Viewport::setOnInput(std::function<core::Reply(const core::RoutedIntent&)> onInput) {
    m_onInput = std::move(onInput);
}

core::Reply Viewport::onIntent(const core::RoutedIntent& event) {
    return m_onInput ? m_onInput(event) : core::Reply::unhandled();
}

void Viewport::setDrop(std::function<bool(const core::DragEvent&)> accepts,
                       std::function<void(const core::DragEvent&)> onDrop,
                       std::function<void()> onLeave) {
    m_accepts = std::move(accepts);
    m_onDrop = std::move(onDrop);
    m_onLeave = std::move(onLeave);
}

bool Viewport::dragOver(const core::DragEvent& event) {
    return m_accepts && m_onDrop && m_accepts(event);
}

void Viewport::dragLeft() {
    if (m_onLeave) {
        m_onLeave();
    }
}

void Viewport::takeDrop(const core::DragEvent& event) {
    m_onDrop(event);
}

void Viewport::paint(render::Painter& painter) const {
    if (m_surface) {
        painter.drawSurface(contentBounds(), *m_surface);
    } else {
        painter.fillRect(contentBounds(), m_background);
    }
}

core::AutomationInfo Viewport::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Viewport};
}

} // namespace coil::widgets
