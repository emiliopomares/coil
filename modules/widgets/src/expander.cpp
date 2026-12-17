#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/expander.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/pressable.hpp>

#include <algorithm>
#include <expected>
#include <memory>
#include <string>
#include <utility>

namespace coil::widgets {

namespace {

using foundation::Point;
using foundation::Rect;
using foundation::Size;
using layout::BoxConstraints;

constexpr float kArrow = 7.0F;

void place(core::Widget& widget, Rect area) {
    static_cast<void>(widget.measure(BoxConstraints::tight(area.size).value_or(BoxConstraints{})));
    widget.arrange(area);
}

} // namespace

/// The title and its arrow.
class Expander::Header final : public Pressable {
public:
    Header(Expander& owner, std::unique_ptr<Label> title)
        : Pressable(owner.context())
        , m_owner{&owner}
        , m_name{title->text()} {
        title->setFlow(render::TextFlow::Ellipsis);
        addChild(std::move(title));
    }

protected:
    void clicked() override { m_owner->toggle(); }

    void arrangeContent(Rect area) override {
        const float left = std::min((2.0F * m_owner->m_style.padding) + kArrow, area.size.width);
        place(childAt(0),
              Rect{.origin = {.x = area.left() + left, .y = area.top()},
                   .size = {.width = area.size.width - left, .height = area.size.height}});
    }

    void paint(render::Painter& painter) const override {
        const ExpanderStyle& style = m_owner->m_style;
        const Rect area = contentBounds();
        painter.fillRect(area, isHovered() ? style.hoveredHeader : style.header);
        if (isFocused()) {
            painter.strokeBorder(area, render::CornerRadii::all(0.0F), 1.0F, style.focusRing);
        }
        const Point middle{.x = area.left() + style.padding + (kArrow / 2.0F),
                           .y = area.top() + (area.size.height / 2.0F)};
        const float half = kArrow / 2.0F;
        render::Path arrow;
        if (m_owner->isExpanded()) { // Pointing down.
            arrow.moveTo({.x = middle.x - half, .y = middle.y - (half / 2.0F)})
                .lineTo({.x = middle.x + half, .y = middle.y - (half / 2.0F)})
                .lineTo({.x = middle.x, .y = middle.y + (half / 2.0F) + 1.0F})
                .close();
        } else { // Pointing right.
            arrow.moveTo({.x = middle.x - (half / 2.0F), .y = middle.y - half})
                .lineTo({.x = middle.x + (half / 2.0F) + 1.0F, .y = middle.y})
                .lineTo({.x = middle.x - (half / 2.0F), .y = middle.y + half})
                .close();
        }
        painter.fillPath(arrow, style.arrow);
    }

    [[nodiscard]] core::AutomationInfo automationInfo() const override {
        return core::AutomationInfo{
            .role = core::AutomationRole::Button,
            .name = m_name,
            .state = {.focused = isFocused(), .expanded = m_owner->isExpanded()},
            .actions = {"press"}};
    }

private:
    Expander* m_owner;
    std::string m_name;
};

foundation::Expected<std::unique_ptr<Expander>> Expander::create(core::UiContext& context,
                                                                 const render::TextShaper& shaper,
                                                                 const ExpanderStyle& style,
                                                                 const std::string& title) {
    foundation::Expected<std::unique_ptr<Label>> label =
        Label::create(context, shaper, style.title, title);
    if (!label) {
        return std::unexpected{label.error()};
    }
    auto expander = std::make_unique<Expander>(ConstructionKey{}, context, style);
    expander->m_header =
        &expander->addChild(std::make_unique<Header>(*expander, std::move(*label)));
    return expander;
}

Expander::Expander(ConstructionKey /*key*/, core::UiContext& context, const ExpanderStyle& style)
    : Widget(context)
    , m_style{style} {}

void Expander::adopt(std::unique_ptr<core::Widget> content) {
    if (m_content != nullptr) {
        removeChild(*m_content);
    }
    m_content = &addChild(std::move(content));
    m_content->setVisibility(m_expanded ? core::Visibility::Visible : core::Visibility::Collapsed);
}

void Expander::setExpanded(bool expanded) {
    if (expanded == m_expanded) {
        return;
    }
    m_expanded = expanded;
    m_open.jumpTo(expanded ? 1.0F : 0.0F);
    if (m_content != nullptr) {
        m_content->setVisibility(expanded ? core::Visibility::Visible
                                          : core::Visibility::Collapsed);
    }
    invalidate();
}

void Expander::toggle() {
    const Transition before = m_open;
    setExpanded(!m_expanded);
    if (const auto now = frameTime(); now && m_content != nullptr) {
        m_open = before;
        m_open.moveTo(m_expanded ? 1.0F : 0.0F, *now, m_style.duration);
        m_content->setVisibility(core::Visibility::Visible); // Until it is folded.
    }
    if (m_onToggle) {
        m_onToggle(m_expanded);
    }
}

float Expander::openShare() const {
    const auto now = frameTime();
    return now ? m_open.at(*now) : m_open.target();
}

Rect Expander::headerBounds() const {
    return m_header->bounds();
}

Size Expander::measureContent(const BoxConstraints& constraints) {
    const BoxConstraints loose =
        BoxConstraints::create(0.0F, constraints.maxWidth(), 0.0F, layout::kUnbounded)
            .value_or(BoxConstraints{});
    Size size = m_header->measure(loose);
    size.height = m_style.headerHeight;
    const float share = openShare();
    if (m_content != nullptr && share > 0.0F) {
        const Size content = m_content->measure(loose);
        m_contentHeight = content.height;
        size.width = std::max(size.width, content.width);
        size.height += content.height * share;
    }
    return constraints.constrain(size);
}

void Expander::arrangeContent(Rect contentBounds) {
    const Size size = contentBounds.size;
    const float header = std::min(m_style.headerHeight, size.height);
    place(*m_header,
          Rect{.origin = contentBounds.origin, .size = {.width = size.width, .height = header}});
    if (m_content == nullptr) {
        return;
    }
    const float share = openShare();
    if (share != m_open.target()) {
        requestNextFrame();
    }
    if (share > 0.0F) {
        // While it moves, its end is cut off by this widget's.
        const float height = share < 1.0F ? m_contentHeight : size.height - header;
        place(*m_content,
              Rect{.origin = {.x = contentBounds.left(), .y = contentBounds.top() + header},
                   .size = {.width = size.width, .height = height}});
    } else {
        m_content->setVisibility(core::Visibility::Collapsed);
    }
}

} // namespace coil::widgets
