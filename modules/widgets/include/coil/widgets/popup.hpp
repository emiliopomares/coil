#pragma once

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/transition.hpp>

#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace coil::widgets {

struct PopupStyle {
    render::Color background = render::Color::fromRgba8(0x26, 0x26, 0x2E);
    render::Color border = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    float cornerRadius = 6.0F;
    float padding = 10.0F;
    /// Between what it opens from and its box.
    float gap = 4.0F;
    /// Under it; none by default.
    render::Shadow shadow;
    /// How long it takes to appear.
    platform::Clock::Duration fade{};
};

/// A box over the other widgets with any content, next to what it was opened from, until a press
/// outside it or Cancel closes it. The press goes no further. Place it over the widgets the box may
/// cover, with bounds that cover them, e.g. as a child of a stacking root; closed, it draws nothing
/// and lets every point through. Where the box would cross the edge of its bounds and popup windows
/// are available (UiContext::popupWindowsAvailable), it goes past the edge in a popup window of its
/// own, with square corners and no shadow. UI thread only.
class Popup final : public core::Widget {
public:
    explicit Popup(core::UiContext& context, PopupStyle style = {});

    /// Puts `content` in the box, replacing any earlier content.
    template <std::derived_from<core::Widget> W>
    W& setContent(std::unique_ptr<W> content) {
        W& added = *content;
        adopt(std::move(content));
        return added;
    }

    /// Shows the box below `anchor` (root DIPs), or above it if there is more room, and within the
    /// popup's bounds. Open already, it moves there.
    void openAt(foundation::Rect anchor);

    /// Nothing while closed.
    void close();

    [[nodiscard]] bool isOpen() const noexcept { return m_anchor.has_value(); }

    /// Called when it closes, whatever closed it. Runs inside event handling.
    void setOnClose(std::function<void()> onClose) { m_onClose = std::move(onClose); }

    /// The box on show (from the last layout), or nullopt.
    [[nodiscard]] std::optional<foundation::Rect> boxBounds() const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// Takes no room of its own.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect area) override;
    void paint(render::Painter& painter) const override;
    /// While open, every point, so that presses outside the box close it.
    [[nodiscard]] bool hitTest(foundation::Point position) const override;

private:
    void adopt(std::unique_ptr<core::Widget> content);
    /// Arranges `content`, which wants `room`, in the box.
    void arrangeIn(core::Widget& content, foundation::Size room) const;

    PopupStyle m_style;
    std::optional<foundation::Rect> m_anchor; ///< While open.
    foundation::Rect m_box;
    Transition m_shown{1.0F}; ///< How opaque it is.
    std::function<void()> m_onClose;
};

} // namespace coil::widgets
