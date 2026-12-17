#pragma once

#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace coil::widgets {

/// What a panel draws behind its children. The default draws nothing.
struct PanelStyle {
    std::optional<render::Color> background;
    std::optional<render::Color> border;
    float borderWidth = 1.0F;
    float cornerRadius = 0.0F;
};

/// Children on top of each other, each in the whole panel, over an optional background and border.
/// The base of the panels below. Lets the pointer through where it draws nothing and no child is.
class Panel : public core::Widget {
public:
    explicit Panel(core::UiContext& context, PanelStyle style = {});

    void setStyle(PanelStyle style);

    [[nodiscard]] const PanelStyle& style() const noexcept { return m_style; }

protected:
    void paint(render::Painter& painter) const override;
    [[nodiscard]] bool hitTest(foundation::Point position) const override;

private:
    PanelStyle m_style;
};

/// Children as in a Panel, all drawn larger or smaller than they are, e.g. to zoom, or to let the
/// user choose how large the interface is: put everything in one, popups and tooltips too. Text
/// stays sharp. The children get as much room as fits at that size.
class ScaleBox final : public Panel {
public:
    explicit ScaleBox(core::UiContext& context, PanelStyle style = {});

    /// Default 1. Takes effect with the next layout. Precondition: finite and above 0.
    void setScale(float scale);

    [[nodiscard]] float scale() const noexcept { return m_scale; }

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;

private:
    float m_scale = 1.0F;
};

/// Children one after another along an axis, with spacing, alignment and layout::weight, as
/// layout::Row and layout::Column do it. Collapsed children leave no gap.
class LinearPanel : public Panel {
public:
    /// Precondition: `options` passes layout::validate.
    LinearPanel(core::UiContext& context, layout::Axis axis, layout::LinearLayoutOptions options,
                PanelStyle style = {});

    /// Fails with InvalidArgument, keeping the current options, as layout::validate does.
    [[nodiscard]] Expected<void> setOptions(layout::LinearLayoutOptions options);

    [[nodiscard]] const layout::LinearLayoutOptions& options() const noexcept { return m_options; }

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;

private:
    [[nodiscard]] std::vector<layout::LayoutElement*> elements() const;

    layout::Axis m_axis;
    layout::LinearLayoutOptions m_options;
};

/// A LinearPanel with its children left to right. Precondition: as LinearPanel.
[[nodiscard]] std::unique_ptr<LinearPanel>
makeRow(core::UiContext& context, layout::LinearLayoutOptions options = {}, PanelStyle style = {});
/// A LinearPanel with its children top to bottom. Precondition: as LinearPanel.
[[nodiscard]] std::unique_ptr<LinearPanel> makeColumn(core::UiContext& context,
                                                      layout::LinearLayoutOptions options = {},
                                                      PanelStyle style = {});

/// How wide a grid column is.
struct GridColumn {
    enum class Kind : std::uint8_t {
        Content, ///< As wide as its widest cell; `value` is not used.
        Fixed,   ///< `value` DIPs.
        Share    ///< `value` parts of the width the other columns leave.
    };
    Kind kind = Kind::Content;
    float value = 1.0F;

    [[nodiscard]] static constexpr GridColumn content() noexcept { return {}; }

    [[nodiscard]] static constexpr GridColumn fixed(float width) noexcept {
        return {.kind = Kind::Fixed, .value = width};
    }

    [[nodiscard]] static constexpr GridColumn share(float parts) noexcept {
        return {.kind = Kind::Share, .value = parts};
    }
};

struct GridOptions {
    std::vector<GridColumn> columns;
    float columnSpacing = 0.0F;
    float rowSpacing = 0.0F;
};

/// Children in rows of as many cells as there are columns, filled left to right, then down. A row
/// is as high as its highest cell, and each child gets its whole cell. A hidden child keeps its
/// cell; a collapsed one gives it to the next child. With no limit on the width, Share columns are
/// as wide as their content.
class GridPanel : public Panel {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Fails with InvalidArgument if there are no columns, or a spacing, a Fixed width or a Share
    /// is not finite or negative, or a Share is 0.
    [[nodiscard]] static Expected<std::unique_ptr<GridPanel>>
    create(core::UiContext& context, GridOptions options, PanelStyle style = {});

    /// For create() only (passkey).
    GridPanel(ConstructionKey key, core::UiContext& context, GridOptions options, PanelStyle style);

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;

private:
    /// The children that take a cell, in order.
    [[nodiscard]] std::vector<core::Widget*> cells() const;
    /// Sets m_widths for `cells` in a grid at most `maxWidth` wide.
    void measureColumns(const std::vector<core::Widget*>& cells, float maxWidth);

    GridOptions m_options;
    std::vector<float> m_widths;  ///< Of each column, from the last measure.
    std::vector<float> m_heights; ///< Of each row, from the last measure.
};

/// Children left to right at their own sizes, continuing on a new line when the width runs out.
class WrapPanel : public Panel {
public:
    /// `spacing` is between neighbours, `lineSpacing` between lines. Preconditions: both are finite
    /// and >= 0.
    WrapPanel(core::UiContext& context, float spacing, float lineSpacing, PanelStyle style = {});

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;

private:
    /// Where each child that is not collapsed goes in a panel `maxWidth` wide, from (0, 0), and the
    /// size they cover.
    struct Flow {
        std::vector<foundation::Rect> places;
        foundation::Size size;
    };

    [[nodiscard]] Flow flow(float maxWidth) const;

    float m_spacing;
    float m_lineSpacing;
};

/// Shows one of its children at a time; the others are collapsed. It is as large as the child it
/// shows. Owns its children's visibility: set the shown child here, not on the children.
class Switcher : public Panel {
public:
    explicit Switcher(core::UiContext& context, PanelStyle style = {});

    /// Adds a child, shown only if it is the first one. Use it in place of addChild.
    template <std::derived_from<core::Widget> W>
    W& addPage(std::unique_ptr<W> page) {
        W& added = addChild(std::move(page));
        added.setVisibility(childCount() == 1 ? core::Visibility::Visible
                                              : core::Visibility::Collapsed);
        return added;
    }

    /// Shows the child at `index`. Precondition: `index < childCount()`.
    void show(std::size_t index);

    /// The index of the child that is shown (0 when there are none).
    [[nodiscard]] std::size_t shown() const noexcept { return m_shown; }

private:
    std::size_t m_shown = 0;
};

} // namespace coil::widgets
