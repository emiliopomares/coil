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
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>

#include <cstddef>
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

/// Where a label's lines sit horizontally when its content is wider than they are. Vertically
/// they are always centred.
enum class TextAlignment : std::uint8_t { Start, Center, End };

/// Text to read (EPIC-010), in a line for each line break in it, and as setFlow() says where it is
/// wider than its room. Measures as its lines; draws them aligned in its content rectangle, clipped
/// to its bounds (by paintTree). Automation: role Label, name = its text. UI thread only. Borrows
/// `shaper`, which must outlive the label.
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
          TextStyle style, std::string text, render::TextLayout lines);

    /// Replaces the text and invalidates. Fails as create() does, keeping the current text.
    [[nodiscard]] Expected<void> setText(std::string text);

    [[nodiscard]] const std::string& text() const noexcept { return m_text; }

    /// Changes the text colour and invalidates (no reshaping).
    void setColor(render::Color color);

    [[nodiscard]] const TextStyle& style() const noexcept { return m_style; }

    /// Changes the alignment (default Start) and invalidates.
    void setAlignment(TextAlignment alignment);

    [[nodiscard]] TextAlignment alignment() const noexcept { return m_alignment; }

    /// What happens to lines wider than the label's room (default Overflow: they are clipped), and
    /// how many lines there may be, 0 for any number; the last one then ends in "…".
    void setFlow(render::TextFlow flow, std::size_t maxLines = 0);

    /// The lines as they are drawn (from the last layout).
    [[nodiscard]] const render::TextLayout& lines() const noexcept { return m_lines; }

protected:
    /// The size of its lines in the room that `constraints` give, constrained.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Breaks the lines again if they were measured for more room than this.
    void arrangeContent(foundation::Rect contentBounds) override;
    /// The lines, aligned in contentBounds() and vertically centred.
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// Sets m_lines for `maxWidth`.
    void breakLines(float maxWidth);

    const render::TextShaper* m_shaper;
    TextStyle m_style;
    std::string m_text;
    render::TextLayout m_lines;
    render::TextLayoutOptions m_options;
    TextAlignment m_alignment = TextAlignment::Start;
};

} // namespace coil::widgets
