#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <chrono>
#include <optional>
#include <string>

namespace coil::widgets {

struct TooltipStyle {
    TextStyle text;
    render::Color background = render::Color::fromRgba8(0x32, 0x32, 0x3C);
    render::Color border = render::Color::fromRgba8(0x55, 0x55, 0x64);
    float cornerRadius = 4.0F;
    foundation::Insets padding{.left = 8.0F, .top = 4.0F, .right = 8.0F, .bottom = 4.0F};
    /// Longer text goes on in more lines.
    float maxTextWidth = 320.0F;
    /// From the pointer to the box's top-left corner.
    foundation::Point distance{.x = 12.0F, .y = 18.0F};
    /// How long the pointer rests on a widget before its tooltip shows.
    platform::Clock::Duration delay = std::chrono::milliseconds{500};
    /// Under it; none by default.
    render::Shadow shadow;
};

/// Shows the tooltip of the widget under the pointer (Widget::setTooltip) once the pointer has been
/// on it for a while. Make it the last child of a stacking root that covers the window, and call
/// follow() after each batch of input. Pressing a button or leaving the widget hides the tooltip;
/// moving straight on to another widget shows that one's at once. Never takes input. Automation:
/// role Label, name = the text shown. UI thread only. Borrows the shaper and the clock, which must
/// outlive it.
class TooltipLayer : public core::Widget {
public:
    TooltipLayer(core::UiContext& context, const render::TextShaper& shaper,
                 const platform::Clock& clock, TooltipStyle style);

    /// Takes the tooltip that `router` has now, and asks for a frame when that changes something.
    void follow(const core::IntentRouter& router);

    /// The text on show, or empty.
    [[nodiscard]] std::string shownText() const;

    /// The box on show (from the last layout), or nullopt.
    [[nodiscard]] std::optional<foundation::Rect> boxBounds() const;

protected:
    /// Decides whether the tooltip's time has come, once per frame.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] bool hitTest(foundation::Point position) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    const render::TextShaper* m_shaper;
    const platform::Clock* m_clock;
    TooltipStyle m_style;
    std::optional<core::HoveredTooltip> m_target;
    render::TextLayout m_lines; ///< m_target's text.
    platform::Clock::TimePoint m_showAt;
    bool m_shown = false;
};

} // namespace coil::widgets
