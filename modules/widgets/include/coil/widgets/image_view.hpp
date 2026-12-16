#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/surface.hpp>

#include <cstdint>
#include <string>

namespace coil::widgets {

/// How a picture fills a rectangle of another shape. All but Stretch keep its proportions.
enum class ImageFit : std::uint8_t {
    Contain, ///< As large as fits; centred.
    Cover,   ///< As small as covers everything; what sticks out is cut off evenly.
    Stretch, ///< Exactly the rectangle.
    Natural  ///< Its own size, centred, cut off where it is larger.
};

/// A picture as a widget draws it.
struct Picture {
    render::SurfaceId surface;
    render::SurfaceSize size;  ///< The surface's, in pixels.
    float pixelsPerDip = 1.0F; ///< E.g. the display scale it was made for. Greater than 0.

    [[nodiscard]] foundation::Size naturalSize() const noexcept {
        return {.width = static_cast<float>(size.width) / pixelsPerDip,
                .height = static_cast<float>(size.height) / pixelsPerDip};
    }
};

/// Draws `picture` in `area` as `fit` says, with the tint and smoothing of `view`, whose part is
/// not used. Draws nothing if the picture or the area is empty.
void drawPicture(render::Painter& painter, const Picture& picture, foundation::Rect area,
                 ImageFit fit, render::SurfaceView view = {});

struct ImageViewStyle {
    ImageFit fit = ImageFit::Contain;
    render::Color tint = render::Color::fromRgba8(255, 255, 255);
    bool smooth = true;
    /// How opaque it is while disabled.
    float disabledOpacity = 0.35F;
};

/// Shows a picture that the application keeps in a surface of the renderer. Asks for the picture's
/// own size. Automation: role Image, name = the description. UI thread only.
class ImageView : public core::Widget {
public:
    /// `description` says what the picture shows, for automation and screen readers.
    ImageView(core::UiContext& context, std::string description, ImageViewStyle style = {});

    /// The picture to show from now on. The default, an empty one, shows nothing.
    void setPicture(Picture picture);

    [[nodiscard]] const Picture& picture() const noexcept { return m_picture; }

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    std::string m_description;
    ImageViewStyle m_style;
    Picture m_picture;
};

} // namespace coil::widgets
