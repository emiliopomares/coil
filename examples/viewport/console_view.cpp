#include "console_view.hpp"

#include "content_browser.hpp"
#include "event_log.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace viewport_demo {

namespace {

constexpr coil::render::Color kConsoleFill = coil::render::Color::fromHex(0x141418FFU);
constexpr float kConsolePadding = 8.0F;
constexpr float kRowGap = 3.0F;

} // namespace

ConsoleView::ConsoleView(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                         coil::widgets::TextStyle style, EventLog& log, ReportError reportError)
    : Widget(context)
    , m_shaper{&shaper}
    , m_style{style}
    , m_log{&log}
    , m_reportError{std::move(reportError)} {
    for (const LogLine& line : log.lines()) {
        heard(line, false);
    }
    log.setListener([this](const LogLine& line, bool replacedLast) { heard(line, replacedLast); });
}

ConsoleView::~ConsoleView() {
    m_log->setListener({});
}

void ConsoleView::heard(const LogLine& line, bool replacedLast) {
    std::string text = line.display();
    coil::foundation::Expected<coil::render::MeasuredText> measured =
        coil::render::measureText(*m_shaper, m_style.font, m_style.size, text);
    if (!measured) {
        if (m_reportError) {
            m_reportError(measured.error());
        }
        return;
    }
    Row row{.text = std::move(text), .measured = std::move(*measured)};
    if (replacedLast && !m_rows.empty()) {
        m_rows.back() = std::move(row);
    } else {
        m_rows.push_back(std::move(row));
        if (m_rows.size() > m_log->capacity()) {
            m_rows.pop_front();
        }
        // Scrolled back, the view stays on the lines it shows.
        if (m_fromBottom > 0) {
            m_fromBottom = std::min(m_fromBottom + 1, maxFromBottom());
        }
    }
    invalidate();
}

float ConsoleView::rowHeight() const noexcept {
    return m_rows.empty() ? 0.0F : m_rows.front().measured.size.height + kRowGap;
}

std::size_t ConsoleView::rowsThatFit() const noexcept {
    const float height = rowHeight();
    const float room = contentBounds().size.height - (2.0F * kConsolePadding);
    if (height <= 0.0F || room <= 0.0F) {
        return 0;
    }
    return static_cast<std::size_t>(std::floor(room / height));
}

std::size_t ConsoleView::maxFromBottom() const noexcept {
    const std::size_t fit = rowsThatFit();
    return m_rows.size() > fit ? m_rows.size() - fit : 0;
}

std::pair<std::size_t, std::size_t> ConsoleView::shownRange() const noexcept {
    const std::size_t end = m_rows.size() - std::min(m_fromBottom, m_rows.size());
    const std::size_t begin = end - std::min(end, rowsThatFit());
    return {begin, end - begin};
}

std::vector<std::string> ConsoleView::visibleLines() const {
    const auto [begin, count] = shownRange();
    std::vector<std::string> lines;
    lines.reserve(count);
    const auto first = std::next(m_rows.begin(), static_cast<std::ptrdiff_t>(begin));
    std::transform(first, std::next(first, static_cast<std::ptrdiff_t>(count)),
                   std::back_inserter(lines), [](const Row& row) { return row.text; });
    return lines;
}

coil::core::Reply ConsoleView::onIntent(const coil::core::RoutedIntent& event) {
    const auto* scroll = std::get_if<coil::core::Scroll>(&event.intent());
    if (scroll == nullptr) {
        return coil::core::Reply::unhandled();
    }
    const auto steps = std::lround(scroll->deltaY * kConsoleLinesPerStep);
    const auto target = static_cast<long>(m_fromBottom) + steps;
    const std::size_t clamped =
        std::min(static_cast<std::size_t>(std::max(target, 0L)), maxFromBottom());
    if (clamped != m_fromBottom) {
        m_fromBottom = clamped;
        invalidate();
    }
    return coil::core::Reply::handled();
}

void ConsoleView::paint(coil::render::Painter& painter) const {
    const coil::foundation::Rect content = contentBounds();
    painter.fillRect(content, kConsoleFill);
    const auto [begin, count] = shownRange();
    const float height = rowHeight();
    const float left = content.left() + kConsolePadding;
    // Bottom-anchored: the newest shown row sits on the bottom padding.
    float top = content.top() + content.size.height - kConsolePadding -
                (static_cast<float>(count) * height);
    painter.pushClip(content);
    const auto first = std::next(m_rows.begin(), static_cast<std::ptrdiff_t>(begin));
    for (auto row = first; row != std::next(first, static_cast<std::ptrdiff_t>(count)); ++row) {
        painter.drawGlyphRun(coil::foundation::Point{.x = left, .y = top + row->measured.baseline},
                             row->measured.run, m_style.color);
        top += height;
    }
    painter.popClip();
}

} // namespace viewport_demo
