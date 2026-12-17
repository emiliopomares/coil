#pragma once

#include "color_grade.hpp"
#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace video_editor {

/// What the histogram shows: one luma curve, or a curve per channel.
enum class HistogramMode : std::uint8_t { Compound, Rgb };

/// "Compound" or "RGB".
[[nodiscard]] std::string_view nameOf(HistogramMode mode) noexcept;

/// A histogram scope: each curve is a filled area over the 256 levels (dark on the left), scaled
/// so the fullest level shown reaches the top, with its outline stroked on top. Compound shows the
/// luma in white; RGB overlays red, green and blue translucently. Quarter lines are dashed.
/// A child covers it, so that a tone curve can lie over the levels.
class HistogramView final : public coil::core::Widget {
public:
    /// Between the edges and the levels.
    static constexpr float kInset = 6.0F;

    explicit HistogramView(coil::core::UiContext& context);

    void setHistogram(const Histogram& histogram);

    [[nodiscard]] const Histogram& histogram() const noexcept { return m_histogram; }

    void setMode(HistogramMode mode);

    [[nodiscard]] HistogramMode mode() const noexcept { return m_mode; }

    /// The outline of `counts` as drawn in `area` against `peak` (the count reaching the top):
    /// from the bottom-left corner along the levels to the bottom-right corner, closed.
    [[nodiscard]] static coil::render::Path curve(const std::array<std::uint32_t, 256>& counts,
                                                  std::uint32_t peak, coil::foundation::Rect area);

protected:
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    Histogram m_histogram;
    HistogramMode m_mode = HistogramMode::Compound;
};

/// A row of segments, one chosen: pressing a segment chooses it. When focused, Navigate Left and
/// Right move the choice. Each change made by the user calls onChanged with the new index.
/// Automation: role List, value the chosen segment's label.
class ModeSwitch final : public coil::core::Widget {
public:
    static constexpr float kHeight = 26.0F;

    ModeSwitch(coil::core::UiContext& context, const TextCache& text,
               std::vector<std::string> labels);

    [[nodiscard]] std::size_t selected() const noexcept { return m_selected; }

    /// Chooses segment `index` (ignored when out of range); invalidates. Does not call onChanged.
    void setSelected(std::size_t index);
    void setOnChanged(std::function<void(std::size_t)> onChanged);
    /// Segment `index`'s rectangle from the last layout (root coordinates, DIPs).
    [[nodiscard]] coil::foundation::Rect segmentBounds(std::size_t index) const noexcept;

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

protected:
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    void choose(std::size_t index);

    const TextCache* m_text;
    std::vector<std::string> m_labels;
    std::size_t m_selected = 0;
    bool m_focused = false;
    std::function<void(std::size_t)> m_onChanged;
};

} // namespace video_editor
