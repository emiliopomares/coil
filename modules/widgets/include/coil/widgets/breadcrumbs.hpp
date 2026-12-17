#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace coil::widgets {

struct BreadcrumbsStyle {
    TextStyle text;
    /// Of the last part, where the user is.
    render::Color current = render::Color::fromRgba8(0xE8, 0xE8, 0xEC);
    render::Color hoveredPart = render::Color::fromRgba8(0x3A, 0x3A, 0x44);
    render::Color arrow = render::Color::fromRgba8(0x6A, 0x6A, 0x7A);
    render::Color focusRing = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    float cornerRadius = 4.0F;
    float height = 24.0F;
    /// On both sides of each part.
    float padding = 6.0F;
    /// The room for the arrow between two parts.
    float arrowRoom = 12.0F;
};

/// The way from the outermost place to where the user is, e.g. the folders around a folder. A click
/// on a part goes there. When there is no room for all, the outer ones give way to a "…", which
/// goes to the innermost of them. While focused, Left and Right choose a part and Activate goes to
/// it. Automation: role List, name = the parts with "/" between them. UI thread only. Borrows
/// `shaper`, which must outlive it.
class Breadcrumbs final : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Fails as Label::create does.
    [[nodiscard]] static foundation::Expected<std::unique_ptr<Breadcrumbs>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           const BreadcrumbsStyle& style, std::vector<std::string> parts = {});

    /// For create() only (passkey).
    Breadcrumbs(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
                const BreadcrumbsStyle& style);

    /// Fails as create() does, changing nothing.
    [[nodiscard]] foundation::Expected<void> setParts(std::vector<std::string> parts);

    [[nodiscard]] const std::vector<std::string>& parts() const noexcept { return m_parts; }

    /// The user chose the part with this index; never the last one. Runs inside event handling.
    void setOnSelect(std::function<void(std::size_t)> onSelect) {
        m_onSelect = std::move(onSelect);
    }

    /// Where part `index` is (from the last layout), or nullopt if it had to give way.
    [[nodiscard]] std::optional<foundation::Rect> partBounds(std::size_t index) const;
    /// Where the "…" is, or nullopt if all parts show.
    [[nodiscard]] std::optional<foundation::Rect> restBounds() const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect area) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// The part at `position`, with the "…" for the last one it stands for.
    [[nodiscard]] std::optional<std::size_t> partAt(foundation::Point position) const;
    [[nodiscard]] float widthOf(const render::MeasuredText& text) const;
    void setHovered(std::optional<std::size_t> part);
    void choose(std::size_t part) const;
    [[nodiscard]] core::Reply onKey(const core::Intent& intent);

    const render::TextShaper* m_shaper;
    BreadcrumbsStyle m_style;
    std::vector<std::string> m_parts;
    std::vector<render::MeasuredText> m_texts;
    render::MeasuredText m_rest;            ///< "…"
    std::size_t m_first = 0;                ///< The first part that shows.
    std::vector<foundation::Rect> m_places; ///< Of the parts from m_first on.
    std::optional<foundation::Rect> m_restPlace;
    std::optional<std::size_t> m_hovered;
    std::optional<std::size_t> m_pressed;
    std::size_t m_marked = 0; ///< Chosen with the keys.
    bool m_focused = false;
    std::function<void(std::size_t)> m_onSelect;
};

} // namespace coil::widgets
