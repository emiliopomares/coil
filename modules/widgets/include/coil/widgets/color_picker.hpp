#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/color_model.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/number_field.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/popup.hpp>
#include <coil/widgets/pressable.hpp>
#include <coil/widgets/text_field.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace coil::widgets {

struct ColorPickerStyle {
    TextFieldStyle field;
    render::Color border = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    render::Color focusRing = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    /// Of the area for saturation and value. The picker is as wide where nothing else decides.
    foundation::Size area{.width = 220.0F, .height = 140.0F};
    /// Of the strips for hue and alpha.
    float stripHeight = 14.0F;
    float spacing = 8.0F;
};

/// Chooses a colour: saturation to the right and value upwards in an area, strips for the hue and
/// the alpha, and fields for the same colour as "#RRGGBB" and as red, green and blue from 0 to 255.
/// The area and the strips are dragged, or moved with the arrow keys while focused; Escape during a
/// drag goes back. Calls onChange as the colour changes, and onCommit when a drag, a key or an edit
/// is done with it. UI thread only. Borrows the shaper and the clipboard, which must outlive it.
class ColorPicker final : public LinearPanel {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Without `hasAlpha`, there is no strip for the alpha, which stays as it is. Fails as
    /// Label::create does.
    [[nodiscard]] static foundation::Expected<std::unique_ptr<ColorPicker>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           platform::Clipboard* clipboard, const ColorPickerStyle& style, render::Color color,
           bool hasAlpha);

    class Track;
    class Swatch;

    /// For create() only (passkey).
    ColorPicker(ConstructionKey key, core::UiContext& context, const ColorPickerStyle& style,
                render::Color color, bool hasAlpha);

    [[nodiscard]] render::Color color() const noexcept { return toColor(m_hsv, m_alpha); }

    /// Hue and saturation too, which a grey colour() does not tell.
    [[nodiscard]] const Hsv& hsv() const noexcept { return m_hsv; }

    /// Shows `color`, without calling back. Ignored during a drag, and for a colour that is the one
    /// shown but for rounding.
    void setColor(render::Color color);

    void setOnChange(std::function<void(render::Color)> onChange) {
        m_onChange = std::move(onChange);
    }

    void setOnCommit(std::function<void(render::Color)> onCommit) {
        m_onCommit = std::move(onCommit);
    }

    /// Where to drag for saturation and value, the hue and the alpha (from the last layout).
    [[nodiscard]] foundation::Rect areaBounds() const;
    [[nodiscard]] foundation::Rect hueBounds() const;
    /// Nullopt without a strip for the alpha.
    [[nodiscard]] std::optional<foundation::Rect> alphaBounds() const;

protected:
    /// As wide as its area wants to be, though its fields would take more.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;

private:
    struct Choice {
        Hsv hsv;
        float alpha = 1.0F;
    };

    /// For the user: shows the choice and calls onChange.
    void choose(Choice choice);
    /// The user is done with what changed since `before`.
    void finish(const Choice& before);
    void take(render::Color color);
    /// Shows the colour in the fields.
    void showInFields();
    void connectFields();

    ColorPickerStyle m_style;
    Hsv m_hsv;
    float m_alpha;
    bool m_hasAlpha;
    bool m_isDragged = false;
    Track* m_area = nullptr;
    Track* m_hue = nullptr;
    Track* m_alphaStrip = nullptr;
    TextField* m_hex = nullptr;
    VectorField* m_rgb = nullptr;
    std::function<void(render::Color)> m_onChange;
    std::function<void(render::Color)> m_onCommit;
};

struct ColorFieldStyle {
    ColorPickerStyle picker;
    PopupStyle popup;
    render::Color border = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    render::Color hoveredBorder = render::Color::fromRgba8(0x9A, 0x9A, 0xA6);
    render::Color focusRing = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    float cornerRadius = 4.0F;
    foundation::Size size{.width = 48.0F, .height = 22.0F};
};

/// Shows a colour; a click opens a ColorPicker for it in a popup, which the owner places on top of
/// the other widgets. Automation: role Button, value = the colour as "#RRGGBBAA". UI thread only.
/// Borrows the shaper and the clipboard, which must outlive it and its popup.
class ColorField final : public Pressable {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Fails as ColorPicker::create does.
    [[nodiscard]] static foundation::Expected<std::unique_ptr<ColorField>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           platform::Clipboard* clipboard, const ColorFieldStyle& style, render::Color color,
           bool hasAlpha);

    /// For create() only (passkey).
    ColorField(ConstructionKey key, core::UiContext& context, const ColorFieldStyle& style,
               render::Color color);

    /// The popup with the picker, e.g. for a stacking root that covers the window. Either may be
    /// destroyed first. Precondition: called once.
    [[nodiscard]] std::unique_ptr<Popup> takePopup();

    [[nodiscard]] render::Color color() const noexcept { return m_color; }

    /// Does not call back.
    void setColor(render::Color color);

    /// Called as the user changes the colour.
    void setOnChange(std::function<void(render::Color)> onChange) {
        m_onChange = std::move(onChange);
    }

    /// Called when the user is done with a change.
    void setOnCommit(std::function<void(render::Color)> onCommit) {
        m_onCommit = std::move(onCommit);
    }

protected:
    void clicked() override;
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    ColorFieldStyle m_style;
    render::Color m_color;
    std::unique_ptr<Popup> m_untaken; ///< Until takePopup().
    core::WidgetHandle m_popup;
    core::WidgetHandle m_picker;
    std::function<void(render::Color)> m_onChange;
    std::function<void(render::Color)> m_onCommit;
};

} // namespace coil::widgets
