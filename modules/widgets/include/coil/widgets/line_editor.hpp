#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/text_buffer.hpp>

#include <chrono>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace coil::widgets {

struct TextFieldStyle {
    TextStyle text;
    render::Color placeholder = render::Color::fromRgba8(0x6A, 0x6A, 0x7A);
    render::Color disabledText = render::Color::fromRgba8(0x6A, 0x6A, 0x7A);
    render::Color background = render::Color::fromRgba8(0x1B, 0x1B, 0x21);
    render::Color border = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    render::Color focusedBorder = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    /// While setValid(false).
    render::Color invalidBorder = render::Color::fromRgba8(0xE5, 0x53, 0x4B);
    render::Color selection = render::Color::fromRgba8(0x2B, 0x4F, 0x86);
    float cornerRadius = 4.0F;
    foundation::Insets padding{.left = 8.0F, .top = 4.0F, .right = 8.0F, .bottom = 4.0F};
    /// How wide it is where nothing else decides.
    float width = 160.0F;
    /// How long the caret shows, and then hides, while nothing is typed. 0: it always shows.
    platform::Clock::Duration blink = std::chrono::milliseconds{500};
};

/// The base of widgets with text the user can edit: typing, the keys of EditAction, a caret placed
/// and a selection dragged with the pointer, a word selected with a double click and everything
/// with a triple one, undo and the clipboard. Undo and Redo work on what was typed since the
/// last commit; with nothing typed, or nothing left to undo or redo, they are left unhandled for
/// the application's own undo, e.g. of what was committed.
///
/// With one line (the default), text wider than the widget scrolls with the caret, and line breaks
/// and tabs that are typed or pasted become spaces. With several, lines wrap at the widget's width
/// and scroll up and down with the caret and the wheel; Enter starts a new line, Up and Down move
/// by lines, Home and End go to the start and end of a line, Page Up and Down by as many lines as
/// show; tabs become spaces.
///
/// Text composed with an input method (ComposeText) shows underlined in place of the selection,
/// the part being converted more thickly, until it is entered or dropped. Meanwhile the keys and
/// the pointer belong to the input method: other intents are taken and do nothing.
///
/// The text is committed by Enter (with one line) and when focus leaves, if it changed since the
/// last commit; Escape goes back to the last committed text. Taking focus selects everything.
/// Automation: role TextField, value = the text. UI thread only. Borrows the shaper and the
/// clipboard, which must outlive it; without a clipboard (nullptr), Cut, Copy and Paste do nothing.
class LineEditor : public core::Widget {
public:
    /// The text as it is being edited.
    [[nodiscard]] const std::string& text() const noexcept { return m_buffer.text(); }

    /// The text with its caret and selection.
    [[nodiscard]] const TextBuffer& buffer() const noexcept { return m_buffer; }

    [[nodiscard]] bool isFocused() const noexcept { return m_focused; }

    void selectAll();

    /// Where a caret at byte `position` is drawn (from the last layout).
    [[nodiscard]] foundation::Rect caretBounds(std::size_t position) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

    [[nodiscard]] bool takesText() const override { return true; }

    /// The caret while focused and enabled, or the start of the text being composed.
    [[nodiscard]] std::optional<foundation::Rect> textInputArea() const override;

    /// The text being composed with an input method, empty for none.
    [[nodiscard]] const std::string& composition() const noexcept { return m_composing; }

    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point position) const override;

protected:
    /// With `rows` 0, one line; otherwise as many lines as `rows` show, the text wrapped.
    LineEditor(core::UiContext& context, const render::TextShaper& shaper,
               platform::Clipboard* clipboard, TextFieldStyle style, std::size_t rows = 0);

    [[nodiscard]] bool isMultiLine() const noexcept { return m_rows > 0; }

    /// Called after each edit.
    virtual void textChanged() {}

    /// Called when the text is committed.
    virtual void textCommitted() {}

    /// Replaces the text, as if it had been committed, without calling the hooks above. Fails as
    /// Label::create does, changing nothing.
    [[nodiscard]] Expected<void> showText(std::string_view text);
    /// Shown, dimmed, while the text is empty, and the field's automation name. Fails as showText
    /// does, changing nothing.
    [[nodiscard]] Expected<void> showPlaceholder(std::string_view placeholder);
    /// Commits the text if it changed since the last commit.
    void commit();
    /// Whether the text can be accepted (default true): drawn only.
    void setValid(bool valid);

    [[nodiscard]] const TextFieldStyle& style() const noexcept { return m_style; }

    /// `text` in the widget's font.
    [[nodiscard]] Expected<render::MeasuredText> measured(std::string_view text) const;

    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Scrolls so that the caret shows.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// Something changed: repaints, with the caret showing.
    void touch();
    /// How long ago that was; nullopt if the caret does not blink.
    [[nodiscard]] std::optional<platform::Clock::Duration> sinceTouched() const;

    /// Where a caret may be: a byte offset, its x in its line, and that line.
    struct Stop {
        std::size_t position = 0;
        float x = 0.0F;
        std::size_t line = 0;
    };

    /// The stops of `layout`, which shows `text`, line by line from left to right.
    [[nodiscard]] static std::vector<Stop> stopsOf(const render::TextLayout& layout,
                                                   std::string_view text);
    [[nodiscard]] foundation::Rect textArea() const;
    [[nodiscard]] float lineHeight() const;
    /// Where line `line` is drawn from (root coordinates).
    [[nodiscard]] float lineTop(std::size_t line) const;
    /// The rectangles, one per line, that the text from `from` to `to` takes.
    [[nodiscard]] std::vector<foundation::Rect> spansOf(std::size_t from, std::size_t to) const;
    /// The stop of a caret at `position`.
    [[nodiscard]] Stop stopAt(std::size_t position) const;
    /// The position nearest `x` (in the line) on line `line`.
    [[nodiscard]] std::size_t nearestOn(std::size_t line, float x) const;
    /// The position nearest `point` (root coordinates).
    [[nodiscard]] std::size_t positionAt(foundation::Point point) const;
    /// `text` laid out: on one line, or wrapped at the width of the text area.
    [[nodiscard]] Expected<render::TextLayout> layoutOf(std::string_view text) const;
    /// Lays out `shown` (the text as shown) into the lines and their stops; false (changing
    /// nothing) if it cannot be shaped.
    [[nodiscard]] bool relayout(std::string_view shown);
    /// Shows `edited` and calls textChanged if its text differs. An edit whose text cannot be
    /// shaped (it is not valid UTF-8) is dropped.
    void take(TextBuffer edited);
    void insert(std::string_view text);
    /// The text as shown: the buffer's, with `composing` in place of the selection if not empty.
    [[nodiscard]] std::string shownText(std::string_view composing) const;
    /// Where the caret is drawn in the text as shown.
    [[nodiscard]] std::size_t shownCaret() const;
    [[nodiscard]] core::Reply onCompose(const core::ComposeText& compose);
    /// Underlines the composition, line by line.
    void paintComposition(render::Painter& painter, render::Color ink) const;
    /// Underlines the text from `from` to `to`, `thickness` high, line by line.
    void underline(render::Painter& painter, std::size_t from, std::size_t to, float thickness,
                   render::Color ink) const;
    /// Drops the composition, if any.
    void dropComposition();
    [[nodiscard]] core::Reply onEdit(core::EditAction action);
    /// Moves the caret `lines` lines up (negative) or down, keeping to its x.
    [[nodiscard]] core::Reply moveLines(std::ptrdiff_t lines, bool select);
    /// Moves the caret to the start or the end of its line.
    [[nodiscard]] core::Reply moveToLineEdge(bool end, bool select);
    /// How many lines show at once.
    [[nodiscard]] std::ptrdiff_t page() const;
    /// The edit actions that work by lines, of a widget with several.
    [[nodiscard]] std::optional<core::Reply> onLineEdit(core::EditAction action);
    [[nodiscard]] core::Reply onKey(const core::Intent& intent);
    [[nodiscard]] core::Reply onNavigate(core::NavigationDirection direction);
    [[nodiscard]] core::Reply onPointerDown(const core::PointerDown& down);
    /// Keeps the caret in view.
    void scrollToCaret();

    const render::TextShaper* m_shaper;
    platform::Clipboard* m_clipboard;
    TextFieldStyle m_style;
    std::size_t m_rows; ///< 0 for one line.
    TextBuffer m_buffer;
    render::TextLayout m_layout; ///< The text as shown.
    std::vector<Stop> m_stops;
    render::MeasuredText m_placeholder;
    std::string m_placeholderText;
    std::string m_committed;
    float m_scroll = 0.0F;  ///< Across, with one line.
    float m_scrollY = 0.0F; ///< Down, with several.
    /// The width the lines wrap at; until the first layout, none.
    float m_wrapWidth = std::numeric_limits<float>::infinity();
    /// The x the caret keeps to while it moves up and down.
    std::optional<float> m_wantedX;
    platform::Clock::TimePoint m_touched;
    bool m_valid = true;
    bool m_focused = false;
    bool m_selecting = false;   ///< The pointer drags the selection's end.
    bool m_followCaret = false; ///< The next layout scrolls to the caret.
    std::string m_composing;    ///< ComposeText's text; m_layout shows it.
    std::size_t m_composeCursor = 0;
    std::size_t m_composeSelected = 0;
};

} // namespace coil::widgets
