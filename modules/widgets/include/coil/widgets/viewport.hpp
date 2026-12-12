#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/surface.hpp>

#include <functional>
#include <memory>
#include <optional>

namespace coil::widgets {

/// Shows a GPU surface that the application draws, such as a 3D scene view (ADR-0009 GpuSurface,
/// ADR-0020 slice 5). The viewport fills its content bounds with the surface (DrawSurface), or with
/// `background` while it has none. The application owns the surface: it creates it with the
/// renderer, keeps it at pixelSize() (e.g. from UiWindow::setAfterLayout) and draws into it through
/// the renderer's own API. Every intent that reaches the viewport (pointer, scroll, hover) goes to
/// the input handler, whose reply is the viewport's, so it can capture the pointer for a drag.
/// Automation: role Viewport. UI thread only.
class Viewport : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// A viewport without a surface. Precondition: on the context's UI thread.
    [[nodiscard]] static std::unique_ptr<Viewport> create(core::UiContext& context);

    /// For create() only (passkey).
    Viewport(ConstructionKey key, core::UiContext& context);

    /// The surface to show, or nullopt for none; invalidates if it changes.
    void setSurface(std::optional<render::SurfaceId> surface);

    [[nodiscard]] std::optional<render::SurfaceId> surface() const noexcept { return m_surface; }

    /// Filled in while there is no surface (default: opaque black).
    void setBackground(render::Color background);

    /// The size in pixels a surface needs to cover the content bounds of the last layout at display
    /// `scale` pixels per DIP: each side is ceil(side x scale), and 0 if that is not finite.
    [[nodiscard]] render::SurfaceSize pixelSize(float scale) const noexcept;

    /// Receives every intent delivered to the viewport (positions in root coordinates, DIPs), and
    /// returns the reply. Replaces any earlier handler; without one, intents are unhandled.
    void setOnInput(std::function<core::Reply(const core::RoutedIntent&)> onInput);

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    std::optional<render::SurfaceId> m_surface;
    render::Color m_background = render::Color::fromRgba8(0, 0, 0);
    std::function<core::Reply(const core::RoutedIntent&)> m_onInput;
};

} // namespace coil::widgets
