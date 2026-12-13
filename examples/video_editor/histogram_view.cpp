#include "histogram_view.hpp"

#include "color_grade.hpp"
#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace video_editor {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;

constexpr float kInset = 6.0F;
constexpr coil::render::CornerRadii kRounding = coil::render::CornerRadii::all(6.0F);

Color withAlpha(Color color, float alpha) {
    color.a = alpha;
    return color;
}

std::uint32_t peakOf(const std::array<std::uint32_t, 256>& counts) {
    return *std::ranges::max_element(counts);
}

} // namespace

std::string_view nameOf(HistogramMode mode) noexcept {
    return mode == HistogramMode::Compound ? "Compound" : "RGB";
}

HistogramView::HistogramView(coil::core::UiContext& context)
    : Widget(context) {}

void HistogramView::setHistogram(const Histogram& histogram) {
    if (histogram != m_histogram) {
        m_histogram = histogram;
        invalidate();
    }
}

void HistogramView::setMode(HistogramMode mode) {
    if (mode != m_mode) {
        m_mode = mode;
        invalidate();
    }
}

coil::render::Path HistogramView::curve(const std::array<std::uint32_t, 256>& counts,
                                        std::uint32_t peak, Rect area) {
    coil::render::Path path;
    path.moveTo({.x = area.left(), .y = area.bottom()});
    const float top = static_cast<float>(std::max<std::uint32_t>(peak, 1));
    for (std::size_t level = 0; level < counts.size(); ++level) {
        const float x = area.left() + (area.size.width * static_cast<float>(level) / 255.0F);
        const float fill = std::min(1.0F, static_cast<float>(counts.at(level)) / top);
        path.lineTo({.x = x, .y = area.bottom() - (fill * area.size.height)});
    }
    path.lineTo({.x = area.right(), .y = area.bottom()});
    return path.close();
}

coil::foundation::Size
HistogramView::measureContent(const coil::layout::BoxConstraints& constraints) {
    return constraints.constrain(coil::foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 256.0F,
        .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 140.0F});
}

void HistogramView::paint(coil::render::Painter& painter) const {
    const Rect bounds = contentBounds();
    painter.fillRoundedRect(bounds, kRounding, theme::kBlack);
    const Rect area{.origin = {.x = bounds.left() + kInset, .y = bounds.top() + kInset},
                    .size = {.width = std::max(0.0F, bounds.size.width - (2.0F * kInset)),
                             .height = std::max(0.0F, bounds.size.height - (2.0F * kInset))}};
    coil::render::StrokeStyle dashed{.width = 1.0F};
    dashed.dashes = {3.0F, 3.0F};
    for (const float quarter : {0.25F, 0.5F, 0.75F}) {
        coil::render::Path line;
        const float x = area.left() + (area.size.width * quarter);
        line.moveTo({.x = x, .y = area.top()}).lineTo({.x = x, .y = area.bottom()});
        painter.strokePath(line, dashed, withAlpha(theme::kDimText, 0.35F));
    }
    if (m_histogram.pixels == 0) {
        return;
    }
    const coil::render::StrokeStyle outline{.width = 1.25F, .join = coil::render::LineJoin::Round};
    if (m_mode == HistogramMode::Compound) {
        const coil::render::Path path = curve(m_histogram.luma, peakOf(m_histogram.luma), area);
        painter.fillPath(
            path, coil::render::LinearGradient{
                      .start = {.x = area.left(), .y = area.top()},
                      .end = {.x = area.left(), .y = area.bottom()},
                      .stops = {{.offset = 0.0F, .color = withAlpha(theme::kWhite, 0.7F)},
                                {.offset = 1.0F, .color = withAlpha(theme::kWhite, 0.15F)}}});
        painter.strokePath(path, outline, theme::kWhite);
        return;
    }
    const std::uint32_t peak =
        std::max({peakOf(m_histogram.red), peakOf(m_histogram.green), peakOf(m_histogram.blue)});
    const std::array<std::pair<const std::array<std::uint32_t, 256>*, Color>, 3> channels{
        std::pair{&m_histogram.red, Color::fromHex(0xFF4040FFU)},
        std::pair{&m_histogram.green, Color::fromHex(0x40E060FFU)},
        std::pair{&m_histogram.blue, Color::fromHex(0x4C7DFFFFU)}};
    for (const auto& [counts, color] : channels) {
        const coil::render::Path path = curve(*counts, peak, area);
        painter.fillPath(path, withAlpha(color, 0.3F));
        painter.strokePath(path, outline, color);
    }
}

coil::core::AutomationInfo HistogramView::automationInfo() const {
    coil::core::AutomationInfo info;
    info.role = coil::core::AutomationRole::Group;
    info.name = "Histogram";
    info.value = std::string{nameOf(m_mode)};
    return info;
}

ModeSwitch::ModeSwitch(coil::core::UiContext& context, const TextCache& text,
                       std::vector<std::string> labels)
    : Widget(context)
    , m_text(&text)
    , m_labels(std::move(labels)) {
    setFocusable(true);
}

void ModeSwitch::setSelected(std::size_t index) {
    if (index < m_labels.size() && index != m_selected) {
        m_selected = index;
        invalidate();
    }
}

void ModeSwitch::setOnChanged(std::function<void(std::size_t)> onChanged) {
    m_onChanged = std::move(onChanged);
}

void ModeSwitch::choose(std::size_t index) {
    const std::size_t before = m_selected;
    setSelected(index);
    if (m_selected != before && m_onChanged) {
        m_onChanged(m_selected);
    }
}

Rect ModeSwitch::segmentBounds(std::size_t index) const noexcept {
    const Rect area = contentBounds();
    if (m_labels.empty()) {
        return Rect{};
    }
    const float width = area.size.width / static_cast<float>(m_labels.size());
    return Rect{.origin = {.x = area.left() + (width * static_cast<float>(index)), .y = area.top()},
                .size = {.width = width, .height = area.size.height}};
}

coil::core::Reply ModeSwitch::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        if (down->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        for (std::size_t index = 0; index < m_labels.size(); ++index) {
            const Rect segment = segmentBounds(index);
            if (down->position.x >= segment.left() && down->position.x < segment.right()) {
                choose(index);
            }
        }
        return coil::core::Reply::handled();
    }
    if (const auto* navigate = std::get_if<coil::core::Navigate>(&intent)) {
        using coil::core::NavigationDirection;
        if (navigate->direction == NavigationDirection::Left && m_selected > 0) {
            choose(m_selected - 1);
            return coil::core::Reply::handled();
        }
        if (navigate->direction == NavigationDirection::Right && m_selected + 1 < m_labels.size()) {
            choose(m_selected + 1);
            return coil::core::Reply::handled();
        }
        return coil::core::Reply::unhandled();
    }
    if (std::holds_alternative<coil::core::FocusGained>(intent) ||
        std::holds_alternative<coil::core::FocusLost>(intent)) {
        m_focused = std::holds_alternative<coil::core::FocusGained>(intent);
        invalidate();
        return coil::core::Reply::handled();
    }
    return coil::core::Reply::unhandled();
}

coil::foundation::Size ModeSwitch::measureContent(const coil::layout::BoxConstraints& constraints) {
    return constraints.constrain(coil::foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 200.0F,
        .height = kHeight});
}

void ModeSwitch::paint(coil::render::Painter& painter) const {
    const Rect area = contentBounds();
    const auto radius = coil::render::CornerRadii::all(area.size.height / 2.0F);
    painter.fillRoundedRect(area, radius, theme::kPanelRaised);
    if (!m_labels.empty()) {
        const Rect chosen = segmentBounds(m_selected);
        const Rect inset{.origin = {.x = chosen.left() + 2.0F, .y = chosen.top() + 2.0F},
                         .size = {.width = std::max(0.0F, chosen.size.width - 4.0F),
                                  .height = std::max(0.0F, chosen.size.height - 4.0F)}};
        painter.fillRoundedRect(inset, coil::render::CornerRadii::all(inset.size.height / 2.0F),
                                theme::kAccent);
    }
    for (std::size_t index = 0; index < m_labels.size(); ++index) {
        const coil::render::MeasuredText* label = m_text->text(m_labels.at(index));
        if (label == nullptr) {
            continue;
        }
        const Rect segment = segmentBounds(index);
        painter.drawGlyphRun(
            Point{.x = segment.left() + ((segment.size.width - label->size.width) / 2.0F),
                  .y = segment.top() + ((segment.size.height - label->size.height) / 2.0F) +
                       label->baseline},
            label->run, index == m_selected ? theme::kWhite : theme::kDimText);
    }
    if (m_focused) {
        painter.strokeBorder(area, radius, 1.5F, theme::kText);
    }
}

coil::core::AutomationInfo ModeSwitch::automationInfo() const {
    coil::core::AutomationInfo info;
    info.role = coil::core::AutomationRole::List;
    info.name = "Histogram mode";
    if (m_selected < m_labels.size()) {
        info.value = m_labels.at(m_selected);
    }
    info.state.focused = m_focused;
    return info;
}

} // namespace video_editor
