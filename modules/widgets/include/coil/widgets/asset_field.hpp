#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/text_cache.hpp>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace coil::widgets {

struct AssetFieldStyle {
    TextStyle text;
    /// Of "None", when nothing is set.
    render::Color noneText = render::Color::fromHex(0x9A9AA6FFU);
    render::Color background = render::Color::fromHex(0x1B1B21FFU);
    render::Color border = render::Color::fromHex(0x4A4A56FFU);
    /// Around it while something it would take is dragged over it.
    render::Color accepting = render::Color::fromHex(0x4C9AFFFFU);
    float acceptingWidth = 2.0F;
    /// The cross that clears it, and its box while the pointer is over it.
    render::Color clear = render::Color::fromHex(0x9A9AA6FFU);
    render::Color clearHovered = render::Color::fromHex(0x3A3A44FFU);
    float cornerRadius = 4.0F;
    foundation::Insets padding{.left = 8.0F, .top = 4.0F, .right = 4.0F, .bottom = 4.0F};
};

/// A reference to something of the application's, such as an asset or an object, in the style of
/// an engine's object field: its name, or "None" dimmed, in a box. Something dragged onto it (a
/// core::DragPayload) that `accepts` takes is set through `onDrop`, the box ringed in the accent
/// colour while it is over it. With `onClear`, a cross at the right end of a set field clears it
/// (a primary press on it). It shows what setShown() says: the application sets it again after a
/// drop or a clear. Automation: role Label, name = what it shows ("None" when nothing), described
/// "asset field", with a "clear" Button part while it can be cleared. UI thread only. Borrows the
/// shaper, which must outlive it.
class AssetField final : public core::Widget {
public:
    AssetField(core::UiContext& context, const render::TextShaper& shaper, AssetFieldStyle style);

    /// What it refers to now, by name; empty for nothing.
    void setShown(std::string name);

    [[nodiscard]] const std::string& shown() const noexcept { return m_shown; }

    /// Whether it would take `payload`; nothing is taken without it.
    void setAccepts(std::function<bool(const core::DragPayload&)> accepts);
    /// Takes `payload`, which `accepts` took. Called inside the drop: the tree must not change.
    void setOnDrop(std::function<void(const core::DragPayload&)> onDrop);
    /// Clears it; without it there is no cross. Called inside event handling.
    void setOnClear(std::function<void()> onClear);

    /// Whether something it would take is dragged over it now.
    [[nodiscard]] bool isAccepting() const noexcept { return m_accepting; }

    /// The cross's box (own coordinates), if there is one now.
    [[nodiscard]] std::optional<foundation::Rect> clearBounds() const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;
    [[nodiscard]] bool dragOver(const core::DragEvent& event) override;
    void dragLeft() override;
    void takeDrop(const core::DragEvent& event) override;

protected:
    /// One line of text and the cross, padded; as wide as it may be.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;
    [[nodiscard]] std::vector<core::AutomationPart> automationParts() const override;

private:
    [[nodiscard]] float lineHeight() const;
    void setAccepting(bool accepting);

    AssetFieldStyle m_style;
    TextCache m_texts;
    std::string m_shown;
    std::function<bool(const core::DragPayload&)> m_accepts;
    std::function<void(const core::DragPayload&)> m_onDrop;
    std::function<void()> m_onClear;
    bool m_accepting = false;
    bool m_clearHovered = false;
};

} // namespace coil::widgets
