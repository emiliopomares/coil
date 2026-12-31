#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/panels.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numeric>
#include <utility>
#include <vector>

namespace coil::widgets {

namespace {

using foundation::Point;
using foundation::Rect;
using foundation::Size;
using layout::BoxConstraints;

bool isLength(float value) {
    return std::isfinite(value) && value >= 0.0F;
}

/// Constraints from 0 (or exactly `width`) up to `maxWidth`, with no limit on the height.
BoxConstraints widthUpTo(float minWidth, float maxWidth) {
    return BoxConstraints::create(minWidth, maxWidth, 0.0F, layout::kUnbounded)
        .value_or(BoxConstraints{});
}

float gaps(float spacing, std::size_t count) {
    return count > 1 ? spacing * static_cast<float>(count - 1) : 0.0F;
}

float sum(const std::vector<float>& values) {
    return std::accumulate(values.begin(), values.end(), 0.0F);
}

} // namespace

Panel::Panel(core::UiContext& context, PanelStyle style)
    : Widget(context)
    , m_style(style) {}

void Panel::setStyle(PanelStyle style) {
    m_style = style;
    invalidate();
}

void Panel::paint(render::Painter& painter) const {
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    const Rect r = frameBounds();
    if (m_style.background) {
        painter.fillRoundedRect(r, radii, *m_style.background);
    }
    if (m_style.border) {
        painter.strokeBorder(r, radii, m_style.borderWidth, *m_style.border);
    }
}

bool Panel::hitTest(Point position) const {
    return m_style.background.has_value() && Widget::hitTest(position);
}

ScaleBox::ScaleBox(core::UiContext& context, PanelStyle style)
    : Panel(context, style) {}

void ScaleBox::setScale(float scale) {
    COIL_EXPECTS(std::isfinite(scale) && scale > 0.0F);
    if (scale != m_scale) {
        m_scale = scale;
        invalidate();
    }
}

Size ScaleBox::measureContent(const BoxConstraints& constraints) {
    const Size size = Panel::measureContent(
        BoxConstraints::create(constraints.minWidth() / m_scale, constraints.maxWidth() / m_scale,
                               constraints.minHeight() / m_scale, constraints.maxHeight() / m_scale)
            .value_or(BoxConstraints{}));
    return constraints.constrain({.width = size.width * m_scale, .height = size.height * m_scale});
}

void ScaleBox::arrangeContent(Rect contentBounds) {
    for (std::size_t index = 0; index < childCount(); ++index) {
        childAt(index).setRenderScale(m_scale);
    }
    Panel::arrangeContent({.origin = contentBounds.origin,
                           .size = {.width = contentBounds.size.width / m_scale,
                                    .height = contentBounds.size.height / m_scale}});
}

LinearPanel::LinearPanel(core::UiContext& context, layout::Axis axis,
                         layout::LinearLayoutOptions options, PanelStyle style)
    : Panel(context, style)
    , m_axis(axis)
    , m_options(options) {
    COIL_EXPECTS(layout::validate(options).has_value());
}

Expected<void> LinearPanel::setOptions(layout::LinearLayoutOptions options) {
    if (Expected<void> valid = layout::validate(options); !valid) {
        return valid;
    }
    m_options = options;
    invalidate();
    return {};
}

std::vector<layout::LayoutElement*> LinearPanel::elements() const {
    std::vector<layout::LayoutElement*> children;
    children.reserve(childCount());
    for (std::size_t index = 0; index < childCount(); ++index) {
        children.push_back(&childAt(index));
    }
    return children;
}

Size LinearPanel::measureContent(const BoxConstraints& constraints) {
    return constraints.constrain(layout::measureLinear(m_axis, m_options, elements(), constraints));
}

void LinearPanel::arrangeContent(Rect contentBounds) {
    layout::arrangeLinear(m_axis, m_options, elements(), contentBounds);
}

std::unique_ptr<LinearPanel> makeRow(core::UiContext& context, layout::LinearLayoutOptions options,
                                     PanelStyle style) {
    return std::make_unique<LinearPanel>(context, layout::Axis::Horizontal, options, style);
}

std::unique_ptr<LinearPanel> makeColumn(core::UiContext& context,
                                        layout::LinearLayoutOptions options, PanelStyle style) {
    return std::make_unique<LinearPanel>(context, layout::Axis::Vertical, options, style);
}

Expected<std::unique_ptr<GridPanel>> GridPanel::create(core::UiContext& context,
                                                       GridOptions options, PanelStyle style) {
    const bool columnsFit = std::ranges::all_of(options.columns, [](const GridColumn& column) {
        return column.kind == GridColumn::Kind::Content ||
               (isLength(column.value) &&
                (column.kind == GridColumn::Kind::Fixed || column.value > 0.0F));
    });
    if (options.columns.empty() || !columnsFit || !isLength(options.columnSpacing) ||
        !isLength(options.rowSpacing)) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "a grid needs columns, with finite widths and spacings >= 0");
    }
    return std::make_unique<GridPanel>(ConstructionKey{}, context, std::move(options), style);
}

GridPanel::GridPanel(ConstructionKey /*key*/, core::UiContext& context, GridOptions options,
                     PanelStyle style)
    : Panel(context, style)
    , m_options(std::move(options)) {}

std::vector<core::Widget*> GridPanel::cells() const {
    std::vector<core::Widget*> found;
    for (std::size_t index = 0; index < childCount(); ++index) {
        if (core::Widget& child = childAt(index); !child.isCollapsed()) {
            found.push_back(&child);
        }
    }
    return found;
}

void GridPanel::measureColumns(const std::vector<core::Widget*>& cells, float maxWidth) {
    const std::size_t count = m_options.columns.size();
    const bool shares = std::isfinite(maxWidth);
    m_widths.assign(count, 0.0F);
    float totalShare = 0.0F;
    for (std::size_t column = 0; column < count; ++column) {
        const GridColumn& spec = m_options.columns.at(column);
        if (spec.kind == GridColumn::Kind::Fixed) {
            m_widths.at(column) = spec.value;
        } else if (spec.kind == GridColumn::Kind::Share && shares) {
            totalShare += spec.value;
        } else {
            for (std::size_t cell = column; cell < cells.size(); cell += count) {
                m_widths.at(column) = std::max(
                    m_widths.at(column), cells.at(cell)->measure(widthUpTo(0.0F, maxWidth)).width);
            }
        }
    }
    if (totalShare <= 0.0F) {
        return;
    }
    const float left =
        std::max(maxWidth - sum(m_widths) - gaps(m_options.columnSpacing, count), 0.0F);
    for (std::size_t column = 0; column < count; ++column) {
        if (const GridColumn& spec = m_options.columns.at(column);
            spec.kind == GridColumn::Kind::Share) {
            m_widths.at(column) = left * spec.value / totalShare;
        }
    }
}

Size GridPanel::measureContent(const BoxConstraints& constraints) {
    const std::vector<core::Widget*> children = cells();
    const std::size_t count = m_options.columns.size();
    measureColumns(children, constraints.maxWidth());
    m_heights.assign((children.size() + count - 1) / count, 0.0F);
    for (std::size_t index = 0; index < children.size(); ++index) {
        const float width = m_widths.at(index % count);
        float& height = m_heights.at(index / count);
        height = std::max(height, children.at(index)->measure(widthUpTo(width, width)).height);
    }
    return constraints.constrain(
        Size{.width = sum(m_widths) + gaps(m_options.columnSpacing, count),
             .height = sum(m_heights) + gaps(m_options.rowSpacing, m_heights.size())});
}

void GridPanel::arrangeContent(Rect contentBounds) {
    const std::size_t count = m_options.columns.size();
    Point at = contentBounds.origin;
    std::size_t index = 0;
    for (core::Widget* const child : cells()) {
        const std::size_t column = index % count;
        const float height = m_heights.at(index / count);
        child->arrange(
            Rect{.origin = at, .size = {.width = m_widths.at(column), .height = height}});
        at.x += m_widths.at(column) + m_options.columnSpacing;
        if (column + 1 == count) {
            at = Point{.x = contentBounds.left(), .y = at.y + height + m_options.rowSpacing};
        }
        ++index;
    }
}

WrapPanel::WrapPanel(core::UiContext& context, float spacing, float lineSpacing, PanelStyle style)
    : Panel(context, style)
    , m_spacing(spacing)
    , m_lineSpacing(lineSpacing) {
    COIL_EXPECTS(isLength(spacing) && isLength(lineSpacing));
}

WrapPanel::Flow WrapPanel::flow(float maxWidth) const {
    Flow result;
    Point at;
    float lineHeight = 0.0F;
    for (std::size_t index = 0; index < childCount(); ++index) {
        const core::Widget& child = childAt(index);
        if (child.isCollapsed()) {
            continue;
        }
        const Size size = child.measuredSize();
        if (at.x > 0.0F && at.x + size.width > maxWidth) {
            at = Point{.x = 0.0F, .y = at.y + lineHeight + m_lineSpacing};
            lineHeight = 0.0F;
        }
        result.places.push_back(Rect{.origin = at, .size = size});
        lineHeight = std::max(lineHeight, size.height);
        result.size.width = std::max(result.size.width, at.x + size.width);
        result.size.height = at.y + lineHeight;
        at.x += size.width + m_spacing;
    }
    return result;
}

Size WrapPanel::measureContent(const BoxConstraints& constraints) {
    for (std::size_t index = 0; index < childCount(); ++index) {
        static_cast<void>(childAt(index).measure(widthUpTo(0.0F, constraints.maxWidth())));
    }
    return constraints.constrain(flow(constraints.maxWidth()).size);
}

void WrapPanel::arrangeContent(Rect contentBounds) {
    const Flow placed = flow(contentBounds.size.width);
    auto place = placed.places.begin();
    for (std::size_t index = 0; index < childCount(); ++index) {
        core::Widget& child = childAt(index);
        if (child.isCollapsed()) {
            continue;
        }
        child.arrange(Rect{.origin = {.x = contentBounds.left() + place->left(),
                                      .y = contentBounds.top() + place->top()},
                           .size = place->size});
        ++place;
    }
}

Switcher::Switcher(core::UiContext& context, PanelStyle style)
    : Panel(context, style) {}

void Switcher::show(std::size_t index) {
    COIL_EXPECTS(index < childCount());
    m_shown = index;
    for (std::size_t other = 0; other < childCount(); ++other) {
        childAt(other).setVisibility(other == index ? core::Visibility::Visible
                                                    : core::Visibility::Collapsed);
    }
}

} // namespace coil::widgets
