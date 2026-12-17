#pragma once

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/line_editor.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace coil::widgets {

/// Whether `text` has every word of `query`, in any order and in any letter case (of A to Z).
/// Without words, everything matches.
[[nodiscard]] bool matchesSearch(std::string_view text, std::string_view query);

/// A field for what to look for, with a magnifier, and a cross that empties it, as Escape does.
/// Every change calls onChange, so that results follow the typing. UI thread only.
class SearchBox final : public LineEditor {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// `placeholder` shows while it is empty. Fails as Label::create does.
    [[nodiscard]] static foundation::Expected<std::unique_ptr<SearchBox>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           platform::Clipboard* clipboard, const TextFieldStyle& style,
           std::string_view placeholder = {});

    /// For create() only (passkey).
    SearchBox(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
              platform::Clipboard* clipboard, const TextFieldStyle& style);

    /// Called with the text after each change by the user, on the UI thread.
    void setOnChange(std::function<void(const std::string&)> onChange) {
        m_onChange = std::move(onChange);
    }

    /// Empties it, calling onChange if it was not empty.
    void clear();

    /// Where to press to empty it (from the last layout); nullopt while it is empty.
    [[nodiscard]] std::optional<foundation::Rect> clearBounds() const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;
    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point position) const override;

protected:
    void textChanged() override;
    void paint(render::Painter& painter) const override;

private:
    std::function<void(const std::string&)> m_onChange;
    bool m_pressedClear = false;
};

} // namespace coil::widgets
