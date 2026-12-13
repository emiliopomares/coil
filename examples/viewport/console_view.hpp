#pragma once

#include "content_browser.hpp"
#include "event_log.hpp"

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <cstddef>
#include <deque>
#include <string>
#include <vector>

namespace viewport_demo {

/// Wheel steps scroll the console by this many lines each.
inline constexpr std::size_t kConsoleLinesPerStep = 3;

/// The "Console log" panel: an event log's lines, newest at the bottom. It follows new lines while
/// scrolled to the bottom; the wheel scrolls back through older ones, and there it stays on the
/// same lines as new ones arrive. Keeps up with the log while it is out of the tree. Text that
/// cannot be shaped is reported. UI thread only. Borrows `shaper` and `log`, which must outlive it.
class ConsoleView final : public coil::core::Widget {
public:
    ConsoleView(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                coil::widgets::TextStyle style, EventLog& log, ReportError reportError);
    ConsoleView(const ConsoleView&) = delete;
    ConsoleView& operator=(const ConsoleView&) = delete;
    ConsoleView(ConsoleView&&) = delete;
    ConsoleView& operator=(ConsoleView&&) = delete;
    /// Stops listening to the log.
    ~ConsoleView() override;

    /// The lines shown, top to bottom, from the last layout and the log now.
    [[nodiscard]] std::vector<std::string> visibleLines() const;

    /// How many lines the view is scrolled up from the newest (0: following).
    [[nodiscard]] std::size_t linesFromBottom() const noexcept { return m_fromBottom; }

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

protected:
    void paint(coil::render::Painter& painter) const override;

private:
    /// One shaped log line.
    struct Row {
        std::string text;
        coil::render::MeasuredText measured;
    };

    void heard(const LogLine& line, bool replacedLast);
    /// How many rows fit in the content bounds.
    [[nodiscard]] std::size_t rowsThatFit() const noexcept;
    /// The most the view can be scrolled up.
    [[nodiscard]] std::size_t maxFromBottom() const noexcept;
    /// The index of the first row shown and how many are shown.
    [[nodiscard]] std::pair<std::size_t, std::size_t> shownRange() const noexcept;
    [[nodiscard]] float rowHeight() const noexcept;

    const coil::render::TextShaper* m_shaper;
    coil::widgets::TextStyle m_style;
    EventLog* m_log;
    ReportError m_reportError;
    std::deque<Row> m_rows;
    std::size_t m_fromBottom = 0;
};

} // namespace viewport_demo
