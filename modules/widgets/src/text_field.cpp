#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/text_field.hpp>

#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace coil::widgets {

Expected<std::unique_ptr<TextField>>
TextField::create(core::UiContext& context, const render::TextShaper& shaper,
                  platform::Clipboard* clipboard, TextFieldStyle style, std::string_view text) {
    auto field = std::make_unique<TextField>(ConstructionKey{}, context, shaper, clipboard, style);
    if (const Expected<void> shown = field->setText(text); !shown) {
        return std::unexpected{shown.error()};
    }
    return field;
}

TextField::TextField(ConstructionKey /*key*/, core::UiContext& context,
                     const render::TextShaper& shaper, platform::Clipboard* clipboard,
                     TextFieldStyle style)
    : LineEditor(context, shaper, clipboard, style) {}

void TextField::setOnChange(std::function<void(const std::string&)> onChange) {
    m_onChange = std::move(onChange);
}

void TextField::setOnCommit(std::function<void(const std::string&)> onCommit) {
    m_onCommit = std::move(onCommit);
}

void TextField::textChanged() {
    if (m_onChange) {
        m_onChange(text());
    }
}

void TextField::textCommitted() {
    if (m_onCommit) {
        m_onCommit(text());
    }
}

} // namespace coil::widgets
