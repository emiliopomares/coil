#include "panel_switcher.hpp"

#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/dropdown.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

namespace viewport_demo {

namespace {

constexpr coil::render::Color kHeaderFill = coil::render::Color::fromHex(0x1A1A20FFU);

/// Measures `widget` tightly at `rect`'s size and arranges it there.
void place(coil::core::Widget& widget, coil::foundation::Rect rect) {
    const coil::foundation::Expected<coil::layout::BoxConstraints> tight =
        coil::layout::BoxConstraints::tight(rect.size);
    COIL_EXPECTS(tight.has_value()); // sizes are finite and >= 0 by construction
    static_cast<void>(widget.measure(*tight));
    widget.arrange(rect);
}

} // namespace

PanelSwitcher::PanelSwitcher(coil::core::UiContext& context,
                             std::unique_ptr<coil::widgets::Dropdown> dropdown,
                             std::vector<std::unique_ptr<coil::core::Widget>> panels,
                             std::size_t shown)
    : Widget(context)
    , m_dropdown{nullptr}
    , m_panel{nullptr}
    , m_parked{std::move(panels)}
    , m_shown{shown} {
    COIL_EXPECTS(dropdown != nullptr && shown < m_parked.size());
    COIL_EXPECTS(
        std::ranges::none_of(m_parked, [](const auto& panel) { return panel == nullptr; }));
    m_dropdown = &addChild(std::move(dropdown));
    m_panel =
        &addChild(std::move(*std::next(m_parked.begin(), static_cast<std::ptrdiff_t>(shown))));
}

void PanelSwitcher::show(std::size_t index) {
    COIL_EXPECTS(index < m_parked.size());
    if (index == m_shown) {
        return;
    }
    auto& current = *std::next(m_parked.begin(), static_cast<std::ptrdiff_t>(m_shown));
    auto& next = *std::next(m_parked.begin(), static_cast<std::ptrdiff_t>(index));
    current = takeChild(*m_panel);
    m_panel = &addChild(std::move(next));
    m_shown = index;
}

coil::foundation::Size
PanelSwitcher::measureContent(const coil::layout::BoxConstraints& constraints) {
    static_cast<void>(m_dropdown->measure(coil::layout::BoxConstraints::unbounded()));
    return constraints.constrain(coil::foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 0.0F,
        .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 0.0F});
}

void PanelSwitcher::arrangeContent(coil::foundation::Rect contentBounds) {
    const coil::foundation::Size natural =
        m_dropdown->measure(coil::layout::BoxConstraints::unbounded());
    const float headerHeight =
        std::min(natural.height + (2.0F * kHeaderPadding), contentBounds.size.height);
    m_header =
        coil::foundation::Rect{.origin = contentBounds.origin,
                               .size = {.width = contentBounds.size.width, .height = headerHeight}};
    place(*m_dropdown,
          coil::foundation::Rect{
              .origin = {.x = contentBounds.left() + kHeaderPadding,
                         .y = contentBounds.top() + kHeaderPadding},
              .size = {.width = std::min(
                           natural.width,
                           std::max(contentBounds.size.width - (2.0F * kHeaderPadding), 0.0F)),
                       .height = std::max(headerHeight - (2.0F * kHeaderPadding), 0.0F)}});
    place(*m_panel,
          coil::foundation::Rect{
              .origin = {.x = contentBounds.left(), .y = contentBounds.top() + headerHeight},
              .size = {.width = contentBounds.size.width,
                       .height = contentBounds.size.height - headerHeight}});
}

void PanelSwitcher::paint(coil::render::Painter& painter) const {
    painter.fillRect(m_header, kHeaderFill);
}

} // namespace viewport_demo
