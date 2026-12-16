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
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/text_buffer.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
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
};

/// One line of text the user can edit: typing, the keys of EditAction, a caret placed and a
/// selection dragged with the pointer, a word selected with a double click and everything with a
/// triple one, undo and the clipboard. Text wider than the field scrolls with the caret. Line
/// breaks and tabs that are typed or pasted become spaces.
///
/// Every edit calls onChange. The text is committed, calling onCommit, by Enter and when focus
/// leaves, if it changed since the last commit; Escape goes back to the last committed text. Taking
/// focus with the keyboard selects everything. Automation: role TextField, value = the text. UI
/// thread only. Borrows the shaper and the clipboard, which must outlive it.
class TextField : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// A field showing `text`. Fails as Label::create does. Without a clipboard (nullptr), Cut,
    /// Copy and Paste do nothing.
    [[nodiscard]] static Expected<std::unique_ptr<TextField>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           platform::Clipboard* clipboard, TextFieldStyle style, std::string_view text = {});

    /// For create() only (passkey).
    TextField(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
              platform::Clipboard* clipboard, TextFieldStyle style);

    [[nodiscard]] const std::string& text() const noexcept { return m_buffer.text(); }

    /// Replaces the text, as if it had been committed, without calling back. Fails as create()
    /// does, changing nothing.
    [[nodiscard]] Expected<void> setText(std::string_view text);

    /// Shown, dimmed, while the text is empty. Fails as create() does, changing nothing.
    [[nodiscard]] Expected<void> setPlaceholder(std::string_view placeholder);

    /// Called with the text after each edit, on the UI thread.
    void setOnChange(std::function<void(const std::string&)> onChange);
    /// Called with the text when it is committed, on the UI thread.
    void setOnCommit(std::function<void(const std::string&)> onCommit);

    /// Whether the text means something to the application (default true): drawn only.
    void setValid(bool valid);

    [[nodiscard]] bool isFocused() const noexcept { return m_focused; }

    /// The text with its caret and selection.
    [[nodiscard]] const TextBuffer& buffer() const noexcept { return m_buffer; }

    void selectAll();

    /// Where a caret at byte `position` is drawn (from the last layout).
    [[nodiscard]] foundation::Rect caretBounds(std::size_t position) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

    [[nodiscard]] bool takesText() const override { return true; }

    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point position) const override;

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Scrolls so that the caret shows.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// Where a caret may be: a byte offset, and its x in the line.
    struct Stop {
        std::size_t position = 0;
        float x = 0.0F;
    };

    [[nodiscard]] Expected<render::MeasuredText> measured(std::string_view text) const;
    /// The stops of `line`, which shows `text`, from left to right.
    [[nodiscard]] static std::vector<Stop> stopsOf(const render::MeasuredText& line,
                                                   const TextBuffer& buffer);
    [[nodiscard]] foundation::Rect textArea() const;
    [[nodiscard]] float caretX(std::size_t position) const;
    [[nodiscard]] std::size_t positionAt(float x) const;
    /// Shows `edited` and calls onChange if its text differs. An edit whose text cannot be shaped
    /// (it is not valid UTF-8) is dropped.
    void take(TextBuffer edited);
    void insert(std::string_view text);
    void commit();
    [[nodiscard]] core::Reply onEdit(core::EditAction action);
    [[nodiscard]] core::Reply onKey(const core::Intent& intent);
    [[nodiscard]] core::Reply onPointerDown(const core::PointerDown& down);

    const render::TextShaper* m_shaper;
    platform::Clipboard* m_clipboard;
    TextFieldStyle m_style;
    TextBuffer m_buffer;
    render::MeasuredText m_line;
    std::vector<Stop> m_stops;
    render::MeasuredText m_placeholder;
    std::string m_committed;
    std::function<void(const std::string&)> m_onChange;
    std::function<void(const std::string&)> m_onCommit;
    float m_scroll = 0.0F;
    bool m_valid = true;
    bool m_focused = false;
    bool m_selecting = false; ///< The pointer drags the selection's end.
};

} // namespace coil::widgets
