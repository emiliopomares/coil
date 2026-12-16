#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/image_view.hpp>

#include <algorithm>
#include <string>
#include <utility>

namespace coil::widgets {

using foundation::Rect;
using foundation::Size;

void drawPicture(render::Painter& painter, const Picture& picture, Rect area, ImageFit fit,
                 render::SurfaceView view) {
    const Size natural = picture.naturalSize();
    if (picture.size.isEmpty() || area.size.width <= 0.0F || area.size.height <= 0.0F) {
        return;
    }
    const float across = area.size.width / natural.width;
    const float down = area.size.height / natural.height;
    Size shown = area.size;
    switch (fit) {
    case ImageFit::Contain:
    case ImageFit::Cover: {
        const float scale =
            fit == ImageFit::Contain ? std::min(across, down) : std::max(across, down);
        shown = Size{.width = natural.width * scale, .height = natural.height * scale};
        break;
    }
    case ImageFit::Natural:
        shown = natural;
        break;
    case ImageFit::Stretch:
        break;
    }
    view.part = {};
    painter.pushClip(area);
    painter.drawSurface(
        Rect{.origin = {.x = area.left() + ((area.size.width - shown.width) / 2.0F),
                        .y = area.top() + ((area.size.height - shown.height) / 2.0F)},
             .size = shown},
        picture.surface, view);
    painter.popClip();
}

ImageView::ImageView(core::UiContext& context, std::string description, ImageViewStyle style)
    : Widget(context)
    , m_description{std::move(description)}
    , m_style{style} {}

void ImageView::setPicture(Picture picture) {
    COIL_EXPECTS(picture.pixelsPerDip > 0.0F);
    m_picture = picture;
    invalidate();
}

Size ImageView::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(m_picture.naturalSize());
}

void ImageView::paint(render::Painter& painter) const {
    render::SurfaceView view{.part = {}, .tint = m_style.tint, .smooth = m_style.smooth};
    if (!isEnabled()) {
        view.tint.a *= m_style.disabledOpacity;
    }
    drawPicture(painter, m_picture, contentBounds(), m_style.fit, view);
}

core::AutomationInfo ImageView::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::Image, .name = m_description, .state = {}, .actions = {}};
}

} // namespace coil::widgets
