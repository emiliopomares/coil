#pragma once

#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/line_editor.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace coil::widgets {

/// A LineEditor for text of any kind, on one line or several: every edit calls onChange, and each
/// commit onCommit.
class TextField : public LineEditor {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// A field showing `text`. Fails as Label::create does.
    [[nodiscard]] static Expected<std::unique_ptr<TextField>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           platform::Clipboard* clipboard, TextFieldStyle style, std::string_view text = {});

    /// A field of several lines, `rows` of which show, the text wrapped at its width. Fails as
    /// create() does. Precondition: `rows` > 0.
    [[nodiscard]] static Expected<std::unique_ptr<TextField>>
    createMultiLine(core::UiContext& context, const render::TextShaper& shaper,
                    platform::Clipboard* clipboard, TextFieldStyle style, std::size_t rows,
                    std::string_view text = {});

    /// For create() and createMultiLine() only (passkey). `rows` 0 for one line.
    TextField(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
              platform::Clipboard* clipboard, TextFieldStyle style, std::size_t rows = 0);

    /// Replaces the text, as if it had been committed, without calling back. Fails as create()
    /// does, changing nothing.
    [[nodiscard]] Expected<void> setText(std::string_view text) { return showText(text); }

    /// Shown, dimmed, while the text is empty. Fails as create() does, changing nothing.
    [[nodiscard]] Expected<void> setPlaceholder(std::string_view placeholder) {
        return showPlaceholder(placeholder);
    }

    /// Whether the text means something to the application (default true): drawn only.
    using LineEditor::setValid;

    /// Called with the text after each edit, on the UI thread.
    void setOnChange(std::function<void(const std::string&)> onChange);
    /// Called with the text when it is committed, on the UI thread.
    void setOnCommit(std::function<void(const std::string&)> onCommit);

protected:
    void textChanged() override;
    void textCommitted() override;

private:
    std::function<void(const std::string&)> m_onChange;
    std::function<void(const std::string&)> m_onCommit;
};

} // namespace coil::widgets
