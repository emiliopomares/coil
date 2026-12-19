#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/asset_field.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

using foundation::Point;
using foundation::Rect;

constexpr std::string_view kNone = "None";
/// The cross's half size, and its stroke.
constexpr float kCrossHalf = 3.5F;
constexpr float kCrossWidth = 1.5F;

[[nodiscard]] bool inside(Rect area, Point point) noexcept {
    return point.x >= area.left() && point.x < area.right() && point.y >= area.top() &&
           point.y < area.bottom();
}

} // namespace

AssetField::AssetField(core::UiContext& context, const render::TextShaper& shaper,
                       AssetFieldStyle style)
    : Widget(context)
    , m_style{style}
    , m_texts{shaper, style.text.font, style.text.size} {}

void AssetField::setShown(std::string name) {
    if (name != m_shown) {
        m_shown = std::move(name);
        invalidate();
    }
}

void AssetField::setAccepts(std::function<bool(const core::DragPayload&)> accepts) {
    m_accepts = std::move(accepts);
}

void AssetField::setOnDrop(std::function<void(const core::DragPayload&)> onDrop) {
    m_onDrop = std::move(onDrop);
}

void AssetField::setOnClear(std::function<void()> onClear) {
    m_onClear = std::move(onClear);
    invalidate();
}

float AssetField::lineHeight() const {
    const render::MeasuredText* none = m_texts.text(kNone);
    return none != nullptr ? none->size.height : m_style.text.size;
}

std::optional<Rect> AssetField::clearBounds() const {
    if (!m_onClear || m_shown.empty()) {
        return std::nullopt;
    }
    const Rect content = contentBounds();
    const float side = content.size.height - m_style.padding.top - m_style.padding.bottom;
    return Rect{.origin = {.x = content.right() - m_style.padding.right - side,
                           .y = content.top() + m_style.padding.top},
                .size = {.width = side, .height = side}};
}

foundation::Size AssetField::measureContent(const layout::BoxConstraints& constraints) {
    const float height = m_style.padding.top + lineHeight() + m_style.padding.bottom;
    const render::MeasuredText* none = m_texts.text(kNone);
    const float least = m_style.padding.left + (none != nullptr ? none->size.width : 0.0F) +
                        m_style.padding.right + height;
    return constraints.constrain(
        {.width = constraints.hasBoundedWidth() ? constraints.maxWidth() : least,
         .height = height});
}

void AssetField::paint(render::Painter& painter) const {
    const Rect content = contentBounds();
    const render::CornerRadii corners = render::CornerRadii::all(m_style.cornerRadius);
    painter.fillRoundedRect(content, corners, m_style.background);
    if (m_accepting) {
        painter.strokeBorder(content, corners, m_style.acceptingWidth, m_style.accepting);
    } else {
        painter.strokeBorder(content, corners, 1.0F, m_style.border);
    }
    const std::optional<Rect> clear = clearBounds();
    const float textLeft = content.left() + m_style.padding.left;
    const float textRight = clear ? clear->left() - 2.0F : content.right() - m_style.padding.right;
    const bool none = m_shown.empty();
    if (const render::MeasuredText* text =
            m_texts.fitted(none ? kNone : std::string_view{m_shown}, textRight - textLeft)) {
        const float top = content.top() + ((content.size.height - text->size.height) / 2.0F);
        painter.drawGlyphRun({.x = textLeft, .y = top + text->baseline}, text->run,
                             none ? m_style.noneText : m_style.text.color);
    }
    if (clear) {
        if (m_clearHovered) {
            painter.fillRoundedRect(*clear, render::CornerRadii::all(m_style.cornerRadius),
                                    m_style.clearHovered);
        }
        const Point middle{.x = clear->left() + (clear->size.width / 2.0F),
                           .y = clear->top() + (clear->size.height / 2.0F)};
        render::Path cross;
        cross.moveTo({.x = middle.x - kCrossHalf, .y = middle.y - kCrossHalf})
            .lineTo({.x = middle.x + kCrossHalf, .y = middle.y + kCrossHalf});
        cross.moveTo({.x = middle.x + kCrossHalf, .y = middle.y - kCrossHalf})
            .lineTo({.x = middle.x - kCrossHalf, .y = middle.y + kCrossHalf});
        painter.strokePath(cross,
                           render::StrokeStyle{.width = kCrossWidth, .cap = render::LineCap::Round},
                           m_style.clear);
    }
}

core::Reply AssetField::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        const std::optional<Rect> clear = clearBounds();
        if (down->button == platform::PointerButton::Primary && clear &&
            inside(*clear, fromRoot(down->position))) {
            m_clearHovered = false;
            invalidate();
            m_onClear();
            return core::Reply::handled();
        }
        return core::Reply::unhandled();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        const std::optional<Rect> clear = clearBounds();
        const bool over = clear && inside(*clear, fromRoot(move->position));
        if (over != m_clearHovered) {
            m_clearHovered = over;
            invalidate();
        }
        return core::Reply::unhandled();
    }
    if (std::holds_alternative<core::PointerLeave>(intent) && m_clearHovered) {
        m_clearHovered = false;
        invalidate();
    }
    return core::Reply::unhandled();
}

void AssetField::setAccepting(bool accepting) {
    if (accepting != m_accepting) {
        m_accepting = accepting;
        invalidate();
    }
}

bool AssetField::dragOver(const core::DragEvent& event) {
    const bool takes = m_accepts && m_onDrop && m_accepts(event.payload);
    setAccepting(takes);
    return takes;
}

void AssetField::dragLeft() {
    setAccepting(false);
}

void AssetField::takeDrop(const core::DragEvent& event) {
    setAccepting(false);
    m_onDrop(event.payload);
}

core::AutomationInfo AssetField::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Label,
                                .name = m_shown.empty() ? std::string{kNone} : m_shown,
                                .description = "asset field",
                                .value = {},
                                .state = {},
                                .actions = {}};
}

std::vector<core::AutomationPart> AssetField::automationParts() const {
    const std::optional<Rect> clear = clearBounds();
    if (!clear) {
        return {};
    }
    return {core::AutomationPart{.segment = "clear",
                                 .info = {.role = core::AutomationRole::Button,
                                          .name = "Clear",
                                          .description = {},
                                          .value = {},
                                          .state = {},
                                          .actions = {"press"}},
                                 .bounds = *clear,
                                 .children = {}}};
}

} // namespace coil::widgets
