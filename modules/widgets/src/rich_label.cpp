#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/rich_text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/rich_label.hpp>

#include <cstddef>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::widgets {

namespace {

constexpr std::string_view kClose = "</>";

render::TextSpan spanOf(std::string text, const TextStyle& style) {
    return render::TextSpan{
        .text = std::move(text), .font = style.font, .size = style.size, .color = style.color};
}

} // namespace

std::vector<render::TextSpan> parseMarkup(std::string_view markup, const TextStyle& base,
                                          const RichStyles& styles) {
    std::vector<render::TextSpan> spans;
    const TextStyle* style = &base;
    std::string text;
    const auto flush = [&spans, &text, &style] {
        if (!text.empty()) {
            spans.push_back(spanOf(std::exchange(text, {}), *style));
        }
    };
    std::size_t at = 0;
    while (at < markup.size()) {
        const std::string_view rest = markup.substr(at);
        if (rest.starts_with(kClose) && style != &base) {
            flush();
            style = &base;
            at += kClose.size();
            continue;
        }
        if (const std::size_t end = rest.find('>');
            rest.starts_with('<') && end != std::string_view::npos) {
            if (const auto named = styles.find(rest.substr(1, end - 1)); named != styles.end()) {
                flush();
                style = &named->second;
                at += end + 1;
                continue;
            }
        }
        text += markup.at(at);
        ++at;
    }
    flush();
    return spans;
}

Expected<std::unique_ptr<RichLabel>> RichLabel::create(core::UiContext& context,
                                                       const render::TextShaper& shaper,
                                                       TextStyle base, RichStyles styles,
                                                       std::string_view markup) {
    auto label =
        std::make_unique<RichLabel>(ConstructionKey{}, context, shaper, base, std::move(styles));
    if (Expected<void> shown = label->setMarkup(markup); !shown) {
        return std::unexpected{shown.error()};
    }
    return label;
}

RichLabel::RichLabel(ConstructionKey /*key*/, core::UiContext& context,
                     const render::TextShaper& shaper, TextStyle base, RichStyles styles)
    : Widget(context)
    , m_shaper{&shaper}
    , m_base{base}
    , m_styles{std::move(styles)} {}

Expected<void> RichLabel::setMarkup(std::string_view markup) {
    std::vector<render::TextSpan> spans = parseMarkup(markup, m_base, m_styles);
    Expected<render::RichTextLayout> lines = render::layoutRichText(*m_shaper, spans, m_width);
    if (!lines) {
        return std::unexpected{lines.error()};
    }
    m_spans = std::move(spans);
    m_lines = std::move(*lines);
    invalidate();
    return {};
}

std::string RichLabel::text() const {
    std::string text;
    for (const render::TextSpan& span : m_spans) {
        text += span.text;
    }
    return text;
}

void RichLabel::setAlignment(TextAlignment alignment) {
    m_alignment = alignment;
    invalidate();
}

void RichLabel::wrapAt(float maxWidth) {
    m_width = maxWidth;
    Expected<render::RichTextLayout> lines = render::layoutRichText(*m_shaper, m_spans, maxWidth);
    COIL_EXPECTS(lines.has_value()); // The same spans were laid out before.
    m_lines = std::move(*lines);
}

foundation::Size RichLabel::measureContent(const layout::BoxConstraints& constraints) {
    if (constraints.maxWidth() != m_width) {
        wrapAt(constraints.maxWidth());
    }
    return constraints.constrain(m_lines.size);
}

void RichLabel::arrangeContent(foundation::Rect contentBounds) {
    if (contentBounds.size.width < m_lines.size.width) {
        wrapAt(contentBounds.size.width);
    }
}

void RichLabel::paint(render::Painter& painter) const {
    float align = 0.0F;
    if (m_alignment != TextAlignment::Start) {
        align = m_alignment == TextAlignment::Center ? 0.5F : 1.0F;
    }
    foundation::Rect area = contentBounds();
    area.origin.y += (area.size.height - m_lines.size.height) / 2.0F;
    render::drawRichText(painter, area, m_lines, align);
}

core::AutomationInfo RichLabel::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Label, .name = text()};
}

} // namespace coil::widgets
