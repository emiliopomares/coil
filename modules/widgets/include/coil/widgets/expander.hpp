#pragma once

#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/transition.hpp>

#include <concepts>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace coil::widgets {

struct ExpanderStyle {
    TextStyle title;
    render::Color header = render::Color::fromRgba8(0x2E, 0x2E, 0x36);
    render::Color hoveredHeader = render::Color::fromRgba8(0x3A, 0x3A, 0x44);
    render::Color arrow = render::Color::fromRgba8(0x9A, 0x9A, 0xA6);
    render::Color focusRing = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    float headerHeight = 24.0F;
    /// Left of the arrow, and between it and the title.
    float padding = 8.0F;
    /// How long its content takes to fold or unfold when the user asks for it.
    platform::Clock::Duration duration{};
};

/// A header with a title over some content, which a click on the header folds away and shows
/// again. As wide as its place, and as high as what it shows. Automation: the header has role
/// Button, name = the title, and says whether it is expanded. UI thread only. Borrows `shaper`,
/// which must outlive it.
class Expander final : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Unfolded, and empty. Fails as Label::create does.
    [[nodiscard]] static foundation::Expected<std::unique_ptr<Expander>>
    create(core::UiContext& context, const render::TextShaper& shaper, const ExpanderStyle& style,
           const std::string& title);

    class Header;

    /// For create() only (passkey).
    Expander(ConstructionKey key, core::UiContext& context, const ExpanderStyle& style);

    /// Puts `content` under the header, replacing any earlier content.
    template <std::derived_from<core::Widget> W>
    W& setContent(std::unique_ptr<W> content) {
        W& added = *content;
        adopt(std::move(content));
        return added;
    }

    [[nodiscard]] bool isExpanded() const noexcept { return m_expanded; }

    /// Does not call onToggle.
    void setExpanded(bool expanded);

    /// The user folded (false) or unfolded (true) it. Runs inside event handling: it must not
    /// destroy the expander.
    void setOnToggle(std::function<void(bool)> onToggle) { m_onToggle = std::move(onToggle); }

    /// Where to click (from the last layout).
    [[nodiscard]] foundation::Rect headerBounds() const;

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;

private:
    void adopt(std::unique_ptr<core::Widget> content);
    void toggle();

    ExpanderStyle m_style;
    Header* m_header = nullptr;        ///< A child.
    core::Widget* m_content = nullptr; ///< A child, if there is one.
    /// How much of the content shows now, from 0 to 1.
    [[nodiscard]] float openShare() const;

    bool m_expanded = true;
    Transition m_open{1.0F};
    float m_contentHeight = 0.0F; ///< Unfolded.
    std::function<void(bool)> m_onToggle;
};

} // namespace coil::widgets
