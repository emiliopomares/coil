#include "node_palette.hpp"

#include "node_canvas.hpp"
#include "node_graph.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace viewport_demo {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;

constexpr Color kFill = Color::fromHex(0x1E1E24FFU);
constexpr Color kHeadingText = Color::fromHex(0xE8E8ECFFU);
constexpr Color kRowText = Color::fromHex(0xD0D0D8FFU);
constexpr Color kRowFill = Color::fromHex(0x2A2A33FFU);
constexpr Color kRowPressed = Color::fromHex(0x3A3A48FFU);
constexpr std::array kSwatches{Color::fromHex(0x2E7D32FFU), Color::fromHex(0x1565C0FFU),
                               Color::fromHex(0x6A1B9AFFU)};
constexpr float kSwatchWidth = 4.0F;
constexpr float kRowRadius = 4.0F;
constexpr float kHeadingGap = 8.0F;

[[nodiscard]] bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.x < rect.right() && point.y >= rect.top() &&
           point.y < rect.bottom();
}

template <typename T>
[[nodiscard]] const T& at(const std::array<T, kNodeKinds.size()>& items, std::size_t index) {
    return *std::next(items.begin(), static_cast<std::ptrdiff_t>(index));
}

} // namespace

coil::foundation::Expected<std::unique_ptr<NodePalette>>
NodePalette::create(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                    coil::render::FontId font, float fontSize, NodeCanvas& canvas) {
    coil::foundation::Expected<coil::render::MeasuredText> heading =
        coil::render::measureText(shaper, font, fontSize, "Nodes: drag into the editor");
    if (!heading) {
        return std::unexpected{heading.error()};
    }
    std::array<coil::render::MeasuredText, kNodeKinds.size()> rows;
    for (std::size_t i = 0; i < kNodeKinds.size(); ++i) {
        const std::string text = std::format("{} node", nodeSpec(at(kNodeKinds, i)).title);
        coil::foundation::Expected<coil::render::MeasuredText> row =
            coil::render::measureText(shaper, font, fontSize, text);
        if (!row) {
            return std::unexpected{row.error()};
        }
        *std::next(rows.begin(), static_cast<std::ptrdiff_t>(i)) = std::move(*row);
    }
    return std::make_unique<NodePalette>(context, canvas, std::move(*heading), std::move(rows));
}

NodePalette::NodePalette(coil::core::UiContext& context, NodeCanvas& canvas,
                         coil::render::MeasuredText heading,
                         std::array<coil::render::MeasuredText, kNodeKinds.size()> rows)
    : Widget(context)
    , m_canvas{&canvas}
    , m_heading{std::move(heading)}
    , m_rows{std::move(rows)} {}

Rect NodePalette::rowBounds(std::size_t index) const {
    COIL_EXPECTS(index < kNodeKinds.size());
    const Rect area = contentBounds();
    const float top = area.top() + kPalettePadding + m_heading.size.height + kHeadingGap +
                      (static_cast<float>(index) * (kPaletteRow + kPaletteGap));
    return Rect{.origin = {.x = area.left() + kPalettePadding, .y = top},
                .size = {.width = std::max(area.size.width - (2.0F * kPalettePadding), 0.0F),
                         .height = kPaletteRow}};
}

std::optional<NodeKind> NodePalette::dragging() const {
    if (!m_press || !m_press->dragging) {
        return std::nullopt;
    }
    return at(kNodeKinds, m_press->row);
}

coil::core::Reply NodePalette::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent);
        down != nullptr && down->button == coil::platform::PointerButton::Primary) {
        const std::optional<std::size_t> row = rowAt(down->position);
        if (!row) {
            return coil::core::Reply::unhandled();
        }
        m_press = Press{.row = *row, .at = down->position, .dragging = false};
        invalidate();
        return coil::core::Reply::handled().capturePointer();
    }
    if (!m_press) {
        return coil::core::Reply::unhandled();
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        m_press->dragging = m_press->dragging ||
                            std::hypot(move->position.x - m_press->at.x,
                                       move->position.y - m_press->at.y) >= kPaletteDragThreshold;
        if (m_press->dragging) {
            m_canvas->previewDrop(at(kNodeKinds, m_press->row), move->position);
        }
        return coil::core::Reply::handled();
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent);
        up != nullptr && up->button == coil::platform::PointerButton::Primary) {
        if (m_press->dragging) {
            static_cast<void>(m_canvas->drop(at(kNodeKinds, m_press->row), up->position));
        }
        m_canvas->endPreview();
        m_press.reset();
        invalidate();
        return coil::core::Reply::handled().releasePointer();
    }
    return coil::core::Reply::unhandled();
}

coil::foundation::Size
NodePalette::measureContent(const coil::layout::BoxConstraints& constraints) {
    float widest = m_heading.size.width;
    for (const coil::render::MeasuredText& row : m_rows) {
        widest = std::max(widest, row.size.width + (3.0F * kPalettePadding));
    }
    return constraints.constrain(coil::foundation::Size{
        .width = widest + (2.0F * kPalettePadding),
        .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 0.0F});
}

void NodePalette::paint(coil::render::Painter& painter) const {
    const Rect area = contentBounds();
    painter.fillRect(area, kFill);
    painter.drawGlyphRun(Point{.x = area.left() + kPalettePadding,
                               .y = area.top() + kPalettePadding + m_heading.baseline},
                         m_heading.run, kHeadingText);
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        const Rect row = rowBounds(i);
        const bool pressed = m_press && m_press->row == i;
        painter.fillRoundedRect(row, coil::render::CornerRadii::all(kRowRadius),
                                pressed ? kRowPressed : kRowFill);
        painter.fillRoundedRect(
            Rect{.origin = row.origin, .size = {.width = kSwatchWidth, .height = row.size.height}},
            coil::render::CornerRadii{.topLeft = kRowRadius, .bottomLeft = kRowRadius},
            at(kSwatches, i));
        const coil::render::MeasuredText& text = at(m_rows, i);
        painter.drawGlyphRun(
            Point{.x = row.left() + (2.0F * kPalettePadding),
                  .y = row.top() + ((row.size.height - text.size.height) / 2.0F) + text.baseline},
            text.run, kRowText);
    }
}

std::optional<std::size_t> NodePalette::rowAt(Point position) const {
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        if (contains(rowBounds(i), position)) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace viewport_demo
