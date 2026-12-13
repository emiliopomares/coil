#pragma once

#include "node_canvas.hpp"
#include "node_graph.hpp"

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>

namespace viewport_demo {

/// Palette geometry, in DIPs.
inline constexpr float kPalettePadding = 10.0F;
inline constexpr float kPaletteRow = 30.0F;
inline constexpr float kPaletteGap = 6.0F;
/// How far the pointer moves with a row held before the row is dragged.
inline constexpr float kPaletteDragThreshold = 4.0F;

/// The node editor's palette: a heading, then one row per node kind ("Source node", "Add node",
/// "Result node"). A row dragged with the primary button shows a preview on `canvas` and, released
/// over it, adds a node of its kind there. UI thread only.
class NodePalette final : public coil::core::Widget {
public:
    /// Fails as measureText does. `canvas` must outlive the palette.
    [[nodiscard]] static coil::foundation::Expected<std::unique_ptr<NodePalette>>
    create(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
           coil::render::FontId font, float fontSize, NodeCanvas& canvas);

    NodePalette(coil::core::UiContext& context, NodeCanvas& canvas,
                coil::render::MeasuredText heading,
                std::array<coil::render::MeasuredText, kNodeKinds.size()> rows);

    /// Row `index`'s rectangle (window DIPs) from the last layout. Precondition: `index` <
    /// kNodeKinds.size().
    [[nodiscard]] coil::foundation::Rect rowBounds(std::size_t index) const;

    /// The kind being dragged, once the pointer has moved far enough.
    [[nodiscard]] std::optional<NodeKind> dragging() const;

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

protected:
    /// As wide as the widest row; all the height it is given.
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void paint(coil::render::Painter& painter) const override;

private:
    struct Press {
        std::size_t row = 0;
        coil::foundation::Point at;
        bool dragging = false;
    };

    [[nodiscard]] std::optional<std::size_t> rowAt(coil::foundation::Point position) const;

    NodeCanvas* m_canvas;
    coil::render::MeasuredText m_heading;
    std::array<coil::render::MeasuredText, kNodeKinds.size()> m_rows;
    std::optional<Press> m_press;
};

} // namespace viewport_demo
