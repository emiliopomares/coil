#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace coil::widgets {

/// How a label's text is styled.
struct TextStyle {
    render::FontId font;
    float size = 14.0F; ///< Font size in DIPs.
    render::Color color = render::Color::fromRgba8(255, 255, 255);

    friend bool operator==(const TextStyle&, const TextStyle&) = default;
};

/// Where a label's line sits horizontally when its content is wider than the text. Vertically
/// the line is always centred.
enum class TextAlignment : std::uint8_t { Start, Center, End };

/// One line of text (EPIC-010). Measures as its shaped line; draws it aligned in its content
/// rectangle, clipped to its bounds (by paintTree). Automation: role Label, name = its text.
/// UI thread only. Borrows `shaper`, which must outlive the label.
class Label : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// A label showing `text`. Fails with the shaper's error: NotFound for an unknown font,
    /// InvalidArgument for an invalid size or text that is not valid UTF-8. Precondition: on the
    /// context's UI thread.
    [[nodiscard]] static Expected<std::unique_ptr<Label>> create(core::UiContext& context,
                                                                 const render::TextShaper& shaper,
                                                                 TextStyle style, std::string text);

    /// For create() only (passkey).
    Label(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
          TextStyle style, std::string text, render::MeasuredText measured);

    /// Replaces the text and invalidates. Fails as create() does, keeping the current text.
    [[nodiscard]] Expected<void> setText(std::string text);

    [[nodiscard]] const std::string& text() const noexcept { return m_text; }

    /// Changes the text colour and invalidates (no reshaping).
    void setColor(render::Color color);

    [[nodiscard]] const TextStyle& style() const noexcept { return m_style; }

    /// Changes the alignment (default Start) and invalidates.
    void setAlignment(TextAlignment alignment);

    [[nodiscard]] TextAlignment alignment() const noexcept { return m_alignment; }

protected:
    /// The shaped line's size (advance x line height), constrained.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// The line, aligned in contentBounds(), baseline placed so the line is vertically centred.
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    const render::TextShaper* m_shaper;
    TextStyle m_style;
    std::string m_text;
    render::MeasuredText m_measured;
    TextAlignment m_alignment = TextAlignment::Start;
};

} // namespace coil::widgets
