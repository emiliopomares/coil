#pragma once

#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/surface.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace video_editor {

/// The program monitor: the current frame (a surface) letterboxed in black at its aspect ratio,
/// with dashed rule-of-thirds guides and a title-safe frame, and the timecode in a corner.
class PreviewView final : public coil::core::Widget {
public:
    PreviewView(coil::core::UiContext& context, const TextCache& text);

    /// Shows `surface`, a frame of `size` pixels (nullopt: black).
    void setFrame(std::optional<coil::render::SurfaceId> surface, coil::render::SurfaceSize size);
    void setTimecode(std::string timecode);

    [[nodiscard]] const std::string& timecode() const noexcept { return m_timecode; }

    /// Where the frame is drawn, from the last layout (root coordinates, DIPs): the largest
    /// rectangle of the frame's aspect ratio centred in the content.
    [[nodiscard]] coil::foundation::Rect frameBounds() const noexcept;

protected:
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    const TextCache* m_text;
    std::optional<coil::render::SurfaceId> m_surface;
    coil::render::SurfaceSize m_size{.width = 16, .height = 9};
    std::string m_timecode = "00:00:00";
};

/// What an IconButton shows.
enum class Icon : std::uint8_t { ToStart, Play, Pause, ToEnd };

/// A round button with an icon drawn from paths. A primary press and release on it calls onClick;
/// when focused, Activate does too. Automation: role Button, name the action ("Play", ...).
class IconButton final : public coil::core::Widget {
public:
    static constexpr float kSize = 36.0F;

    IconButton(coil::core::UiContext& context, Icon icon);

    [[nodiscard]] Icon icon() const noexcept { return m_icon; }

    void setIcon(Icon icon);
    void setOnClick(std::function<void()> onClick);

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

protected:
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    Icon m_icon;
    bool m_pressed = false;
    bool m_hovered = false;
    bool m_focused = false;
    std::function<void()> m_onClick;
};

/// "Go to start", "Play", "Pause" or "Go to end".
[[nodiscard]] std::string_view nameOf(Icon icon) noexcept;

} // namespace video_editor
