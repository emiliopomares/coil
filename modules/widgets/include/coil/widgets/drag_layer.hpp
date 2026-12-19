#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <optional>
#include <string>

namespace coil::widgets {

struct DragLayerStyle {
    TextStyle text;
    render::Color background = render::Color::fromRgba8(0x24, 0x24, 0x2C, 0xCC);
    render::Color border = render::Color::fromRgba8(0x6A, 0x6A, 0x7A);
    /// Where the payload would be taken.
    render::Color acceptedBorder = render::Color::fromRgba8(0x4C, 0x9A, 0xFF);
    float cornerRadius = 4.0F;
    foundation::Insets padding{.left = 8.0F, .top = 4.0F, .right = 8.0F, .bottom = 4.0F};
    float maxTextWidth = 240.0F;
    /// From the pointer to the box's top-left corner.
    foundation::Point distance{.x = 10.0F, .y = 10.0F};
    /// Under it; none by default.
    render::Shadow shadow;
};

/// Shows the label of what is dragged beside the pointer; nothing for a payload with an empty
/// label, whose source shows a preview of its own. Make it a child of a stacking root that covers
/// the window, over everything else, and call follow() after each batch of input. Never takes
/// input. Automation: role Label, name = the label. UI thread only. Borrows the shaper, which must
/// outlive it.
class DragLayer final : public core::Widget {
public:
    DragLayer(core::UiContext& context, const render::TextShaper& shaper, DragLayerStyle style);

    /// Takes the drag that `router` has now, and asks for a frame when that changes something.
    void follow(const core::IntentRouter& router);

    /// The box on show (from the last layout and drag), or nullopt.
    [[nodiscard]] std::optional<foundation::Rect> boxBounds() const;

protected:
    void paint(render::Painter& painter) const override;
    [[nodiscard]] bool hitTest(foundation::Point position) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// What is on show.
    struct Shown {
        std::string label;
        foundation::Point position;
        bool accepted = false;

        friend bool operator==(const Shown&, const Shown&) = default;
    };

    const render::TextShaper* m_shaper;
    DragLayerStyle m_style;
    std::optional<Shown> m_shown;
    render::TextLayout m_lines; ///< Its label.
};

} // namespace coil::widgets
