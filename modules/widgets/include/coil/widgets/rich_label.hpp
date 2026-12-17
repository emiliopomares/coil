#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/rich_text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace coil::widgets {

/// The styles that a RichLabel's markup names.
using RichStyles = std::map<std::string, TextStyle, std::less<>>;

/// The spans of `markup`: its text in `base`, except between "<name>" and "</>", where it is in the
/// style `styles` gives that name. A tag that names no style is text, and so is "</>" outside one.
/// Styles do not nest: a tag inside one ends it. Empty spans are left out.
[[nodiscard]] std::vector<render::TextSpan>
parseMarkup(std::string_view markup, const TextStyle& base, const RichStyles& styles);

/// Text to read in several styles, written as markup (parseMarkup), in lines that wrap at its
/// width. Measures as its lines; draws them aligned in its content rectangle and vertically
/// centred. Automation: role Label, name = its text without the tags. UI thread only. Borrows
/// `shaper`, which must outlive it.
class RichLabel : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// A label showing `markup`. Fails as Label::create does, for any of its spans.
    [[nodiscard]] static Expected<std::unique_ptr<RichLabel>>
    create(core::UiContext& context, const render::TextShaper& shaper, TextStyle base,
           RichStyles styles, std::string_view markup);

    /// For create() only (passkey).
    RichLabel(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
              TextStyle base, RichStyles styles);

    /// Replaces the text and invalidates. Fails as create() does, keeping the current text.
    [[nodiscard]] Expected<void> setMarkup(std::string_view markup);

    /// The text without its tags.
    [[nodiscard]] std::string text() const;

    /// The spans the markup made.
    [[nodiscard]] const std::vector<render::TextSpan>& spans() const noexcept { return m_spans; }

    /// Changes the alignment (default Start) and invalidates.
    void setAlignment(TextAlignment alignment);

    /// The lines as they are drawn (from the last layout).
    [[nodiscard]] const render::RichTextLayout& lines() const noexcept { return m_lines; }

protected:
    /// The size of its lines wrapped at the width `constraints` allow, constrained.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Wraps the lines again if they were measured for more room than this.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// Sets m_lines for `maxWidth`.
    void wrapAt(float maxWidth);

    const render::TextShaper* m_shaper;
    TextStyle m_base;
    RichStyles m_styles;
    std::vector<render::TextSpan> m_spans;
    render::RichTextLayout m_lines;
    float m_width = std::numeric_limits<float>::infinity(); ///< m_lines wraps at it.
    TextAlignment m_alignment = TextAlignment::Start;
};

} // namespace coil::widgets
