#pragma once

#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/dropdown.hpp>

#include <cstddef>
#include <memory>
#include <vector>

namespace viewport_demo {

/// Room around the dropdown in a panel switcher's header.
inline constexpr float kHeaderPadding = 6.0F;

/// A pane that shows one of several panels under a header holding a dropdown that picks it, e.g.
/// "File explorer" or "Console log". The panels not shown are kept out of the tree (they keep their
/// state). The owner wires the dropdown's onSelect to show(). UI thread only.
class PanelSwitcher final : public coil::core::Widget {
public:
    /// Shows panel `shown` of `panels` under `dropdown`. Precondition: `dropdown` is not null;
    /// `panels` is not empty and none is null; `shown` < panels.size().
    PanelSwitcher(coil::core::UiContext& context, std::unique_ptr<coil::widgets::Dropdown> dropdown,
                  std::vector<std::unique_ptr<coil::core::Widget>> panels, std::size_t shown);

    /// Shows panel `index` in place of the current one. Not from inside the shown panel's event
    /// handling (it leaves the tree). Precondition: `index` < panelCount().
    void show(std::size_t index);

    [[nodiscard]] std::size_t shown() const noexcept { return m_shown; }

    [[nodiscard]] std::size_t panelCount() const noexcept { return m_parked.size(); }

    [[nodiscard]] coil::widgets::Dropdown& dropdown() const noexcept { return *m_dropdown; }

    /// The panel shown now.
    [[nodiscard]] coil::core::Widget& panel() const noexcept { return *m_panel; }

    /// The header's rectangle from the last layout.
    [[nodiscard]] coil::foundation::Rect headerBounds() const noexcept { return m_header; }

protected:
    /// All the room it is given.
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    /// The header across the top, the dropdown at its natural size in it; the panel below.
    void arrangeContent(coil::foundation::Rect contentBounds) override;
    void paint(coil::render::Painter& painter) const override;

private:
    coil::widgets::Dropdown* m_dropdown; ///< Owned as a child.
    coil::core::Widget* m_panel;         ///< Owned as a child.
    /// One slot per panel: the panels not shown; the shown one's slot is empty.
    std::vector<std::unique_ptr<coil::core::Widget>> m_parked;
    std::size_t m_shown;
    coil::foundation::Rect m_header{};
};

} // namespace viewport_demo
