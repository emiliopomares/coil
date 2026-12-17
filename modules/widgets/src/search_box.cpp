#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/search_box.hpp>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace coil::widgets {

using foundation::Point;
using foundation::Rect;

namespace {

/// The room for the magnifier, and for the cross.
constexpr float kIconRoom = 24.0F;

char lower(char letter) noexcept {
    return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
}

bool hasWord(std::string_view text, std::string_view word) {
    return word.empty() || !std::ranges::search(text, word, {}, lower, lower).empty();
}

bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() && point.x < rect.right() &&
           point.y < rect.bottom();
}

TextFieldStyle withRoom(TextFieldStyle style) {
    style.padding.left = kIconRoom;
    style.padding.right = kIconRoom;
    return style;
}

} // namespace

bool matchesSearch(std::string_view text, std::string_view query) {
    while (!query.empty()) {
        const std::size_t end = std::min(query.find(' '), query.size());
        if (!hasWord(text, query.substr(0, end))) {
            return false;
        }
        query.remove_prefix(std::min(end + 1, query.size()));
    }
    return true;
}

foundation::Expected<std::unique_ptr<SearchBox>> SearchBox::create(core::UiContext& context,
                                                                   const render::TextShaper& shaper,
                                                                   platform::Clipboard* clipboard,
                                                                   const TextFieldStyle& style,
                                                                   std::string_view placeholder) {
    auto box = std::make_unique<SearchBox>(ConstructionKey{}, context, shaper, clipboard, style);
    foundation::Expected<void> shown = box->showText("");
    if (shown) {
        shown = box->showPlaceholder(placeholder);
    }
    if (!shown) {
        return std::unexpected{shown.error()};
    }
    return box;
}

SearchBox::SearchBox(ConstructionKey /*key*/, core::UiContext& context,
                     const render::TextShaper& shaper, platform::Clipboard* clipboard,
                     const TextFieldStyle& style)
    : LineEditor(context, shaper, clipboard, withRoom(style)) {}

void SearchBox::clear() {
    // The font showed this once already.
    if (!text().empty() && showText("").has_value()) {
        textChanged();
    }
}

void SearchBox::textChanged() {
    if (m_onChange) {
        m_onChange(text());
    }
}

std::optional<Rect> SearchBox::clearBounds() const {
    if (text().empty()) {
        return std::nullopt;
    }
    const Rect box = contentBounds();
    return Rect{.origin = {.x = box.right() - kIconRoom, .y = box.top()},
                .size = {.width = kIconRoom, .height = box.size.height}};
}

core::Reply SearchBox::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    const auto isOnCross = [this](Point position) {
        const std::optional<Rect> cross = clearBounds();
        return cross && contains(*cross, position);
    };
    if (const auto* down = std::get_if<core::PointerDown>(&intent);
        down != nullptr && down->button == platform::PointerButton::Primary &&
        isOnCross(down->position)) {
        m_pressedClear = true;
        return core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && std::exchange(m_pressedClear, false)) {
        if (isOnCross(up->position)) {
            clear();
        }
        return core::Reply::handled().releasePointer();
    }
    if (std::holds_alternative<core::Cancel>(intent) && !text().empty()) {
        clear();
        return core::Reply::handled();
    }
    return LineEditor::onIntent(event);
}

std::optional<platform::CursorShape> SearchBox::cursor(Point position) const {
    const std::optional<Rect> cross = clearBounds();
    return cross && contains(*cross, position) ? std::nullopt : LineEditor::cursor(position);
}

void SearchBox::paint(render::Painter& painter) const {
    LineEditor::paint(painter);
    const Rect box = contentBounds();
    const float middle = box.top() + (box.size.height / 2.0F);
    const render::Color ink = style().placeholder;
    constexpr render::StrokeStyle kStroke{.width = 1.5F};
    constexpr float kLens = 4.0F;
    const Point lens{.x = box.left() + 11.0F, .y = middle - 1.0F};
    painter.strokeBorder(Rect{.origin = {.x = lens.x - kLens, .y = lens.y - kLens},
                              .size = {.width = 2.0F * kLens, .height = 2.0F * kLens}},
                         render::CornerRadii::all(kLens), kStroke.width, ink);
    render::Path handle;
    handle.moveTo({.x = lens.x + 3.0F, .y = lens.y + 3.0F})
        .lineTo({.x = lens.x + 6.0F, .y = lens.y + 6.0F});
    painter.strokePath(handle, kStroke, ink);
    if (clearBounds()) {
        constexpr float kHalf = 3.5F;
        const float x = box.right() - (kIconRoom / 2.0F);
        render::Path cross;
        cross.moveTo({.x = x - kHalf, .y = middle - kHalf})
            .lineTo({.x = x + kHalf, .y = middle + kHalf})
            .moveTo({.x = x + kHalf, .y = middle - kHalf})
            .lineTo({.x = x - kHalf, .y = middle + kHalf});
        painter.strokePath(cross, kStroke, style().text.color);
    }
}

} // namespace coil::widgets
