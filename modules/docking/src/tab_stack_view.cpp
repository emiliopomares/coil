#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/docking/dock_model.hpp>
#include <coil/docking/dock_space.hpp>
#include <coil/docking/tab_stack_view.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::docking {

namespace {

using foundation::Point;
using foundation::Rect;
using render::Color;
using render::CornerRadii;

// Colours and shapes follow the editor style of the viewport demo (.claude/skills/coil).
constexpr Color kBarFill = Color::fromHex(0x1A1A20FFU);
constexpr Color kTabFill = Color::fromHex(0x24242CFFU);
constexpr Color kActiveTabFill = Color::fromHex(0x2A2A33FFU);
constexpr Color kAccent = Color::fromHex(0x4C9AFFFFU);
constexpr Color kText = Color::fromHex(0xE8E8ECFFU);
constexpr Color kDimText = Color::fromHex(0x9A9AA6FFU);
constexpr Color kEmptyFill = Color::fromHex(0x15151AFFU);
constexpr Color kGhostFill = Color::fromHex(0x2A2A33CCU);
constexpr Color kGhostBorder = Color::fromHex(0x6A6A7AFFU);
constexpr float kTabRadius = 4.0F;
constexpr float kAccentHeight = 2.0F;
constexpr float kDropBorder = 3.0F;
constexpr float kInsertWidth = 2.0F;

/// Measures `widget` tightly at `rect`'s size and arranges it there.
void place(core::Widget& widget, Rect rect) {
    const foundation::Expected<layout::BoxConstraints> tight =
        layout::BoxConstraints::tight(rect.size);
    COIL_EXPECTS(tight.has_value()); // sizes are finite and >= 0 by construction
    static_cast<void>(widget.measure(*tight));
    widget.arrange(rect);
}

[[nodiscard]] bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.x < rect.right() && point.y >= rect.top() &&
           point.y < rect.bottom();
}

/// The overlay drawn over the panel: the drag ghost and drop marks. Takes no hits.
class DragMarks final : public core::Widget {
public:
    DragMarks(core::UiContext& context, const TabStackView& view)
        : Widget(context)
        , m_view{&view} {}

protected:
    void paint(render::Painter& painter) const override { m_view->paintMarks(painter); }

    [[nodiscard]] bool hitTest(Point /*position*/) const override { return false; }

private:
    const TabStackView* m_view; ///< The parent.
};

/// A tab's title, drawn centred in `tab`.
void paintTitle(render::Painter& painter, Rect tab, const render::MeasuredText& title,
                Color color) {
    painter.drawGlyphRun(
        Point{.x = tab.left() + kTabPaddingX,
              .y = tab.top() + ((tab.size.height - title.size.height) / 2.0F) + title.baseline},
        title.run, color);
}

} // namespace

TabStackView::TabStackView(core::UiContext& context, DockSpace& space, StackId stack)
    : Widget(context)
    , m_space{&space}
    , m_stack{stack} {
    m_marks = &addChild(std::make_unique<DragMarks>(context, *this));
}

std::unique_ptr<core::Widget> TabStackView::takeShown() {
    if (m_shownWidget == nullptr) {
        return nullptr;
    }
    std::unique_ptr<core::Widget> widget = takeChild(*m_shownWidget);
    m_shownWidget = nullptr;
    m_shown.reset();
    return widget;
}

void TabStackView::show(PanelId panel, std::unique_ptr<core::Widget> widget) {
    COIL_EXPECTS(m_shownWidget == nullptr && widget != nullptr);
    m_shownWidget = &insertChild(0, std::move(widget)); // under the marks
    m_shown = panel;
}

core::Reply TabStackView::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<core::PointerDown>(&intent);
        down != nullptr && down->button == platform::PointerButton::Primary) {
        const std::optional<std::size_t> tab = tabAt(down->position);
        const TabStack* stack = m_space->model().stack(m_stack);
        if (!tab || stack == nullptr) {
            return core::Reply::unhandled();
        }
        const PanelId panel = stack->panels.at(*tab);
        const Rect bounds = m_tabs.at(*tab);
        m_press = Press{.panel = panel,
                        .at = down->position,
                        .grab = Point{.x = down->position.x - bounds.left(),
                                      .y = down->position.y - bounds.top()}};
        const foundation::Expected<void> activated = m_space->activate(panel);
        COIL_EXPECTS(activated.has_value()); // the panel is in this stack
        return core::Reply::handled().capturePointer();
    }
    if (const auto* request = std::get_if<core::OpenContextMenu>(&intent)) {
        return onContextMenu(*request);
    }
    if (!m_press) {
        return core::Reply::unhandled();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        if (!m_press->dragging &&
            std::hypot(move->position.x - m_press->at.x, move->position.y - m_press->at.y) >=
                kTabDragThreshold) {
            m_press->dragging = true;
            m_space->beginDrag(m_press->panel, move->window, move->position, m_press->grab);
        }
        if (m_press->dragging) {
            m_space->updateDrag(move->position);
        }
        return core::Reply::handled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && up->button == platform::PointerButton::Primary) {
        const bool dragging = m_press->dragging;
        m_press.reset();
        if (dragging) {
            m_space->endDrag(up->position);
        }
        return core::Reply::handled().releasePointer();
    }
    return core::Reply::handled();
}

core::Reply TabStackView::onContextMenu(const core::OpenContextMenu& request) {
    const TabStack* stack = m_space->model().stack(m_stack);
    const std::optional<platform::WindowId> window = m_space->windowOf(m_stack);
    if (stack == nullptr || !window || !contains(m_bar, request.position)) {
        return core::Reply::unhandled();
    }
    const std::optional<std::size_t> tab = tabAt(request.position);
    const TabMenuRequest menu{.panel = tab ? std::optional{stack->panels.at(*tab)} : std::nullopt,
                              .stack = m_stack,
                              .window = *window,
                              .position = request.position};
    return m_space->requestTabMenu(menu) ? core::Reply::handled() : core::Reply::unhandled();
}

foundation::Size TabStackView::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 0.0F,
        .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 0.0F});
}

void TabStackView::arrangeContent(Rect contentBounds) {
    const float tabHeight = m_space->emptyText().size.height + (2.0F * kTabPaddingY);
    const float barHeight = std::min(tabHeight + kTabBarInset, contentBounds.size.height);
    m_bar = Rect{.origin = contentBounds.origin,
                 .size = {.width = contentBounds.size.width, .height = barHeight}};
    m_content = Rect{.origin = {.x = contentBounds.left(), .y = contentBounds.top() + barHeight},
                     .size = {.width = contentBounds.size.width,
                              .height = contentBounds.size.height - barHeight}};
    m_tabs.clear();
    if (const TabStack* stack = m_space->model().stack(m_stack)) {
        float x = contentBounds.left() + kTabBarInset;
        for (const PanelId panel : stack->panels) {
            const render::MeasuredText* title = m_space->titleText(panel);
            const float width =
                (title != nullptr ? title->size.width : 0.0F) + (2.0F * kTabPaddingX);
            m_tabs.push_back(Rect{.origin = {.x = x, .y = contentBounds.top() + kTabBarInset},
                                  .size = {.width = width, .height = tabHeight}});
            x += width + kTabGap;
        }
    }
    if (m_shownWidget != nullptr) {
        place(*m_shownWidget, m_content);
    }
    place(*m_marks, contentBounds);
}

void TabStackView::paint(render::Painter& painter) const {
    painter.fillRect(m_bar, kBarFill);
    const TabStack* stack = m_space->model().stack(m_stack);
    if (stack == nullptr) {
        return;
    }
    const CornerRadii top{.topLeft = kTabRadius, .topRight = kTabRadius};
    for (std::size_t i = 0; i < stack->panels.size() && i < m_tabs.size(); ++i) {
        const Rect tab = m_tabs.at(i);
        const bool active = i == stack->active;
        painter.fillRoundedRect(tab, top, active ? kActiveTabFill : kTabFill);
        if (active) {
            painter.fillRoundedRect(
                Rect{.origin = tab.origin,
                     .size = {.width = tab.size.width, .height = kAccentHeight}},
                top, kAccent);
        }
        if (const render::MeasuredText* title = m_space->titleText(stack->panels.at(i))) {
            paintTitle(painter, tab, *title, active ? kText : kDimText);
        }
    }
    if (stack->panels.empty()) {
        painter.fillRect(m_content, kEmptyFill);
        const render::MeasuredText& text = m_space->emptyText();
        painter.drawGlyphRun(
            Point{.x = m_content.left() + ((m_content.size.width - text.size.width) / 2.0F),
                  .y = m_content.top() + ((m_content.size.height - text.size.height) / 2.0F) +
                       text.baseline},
            text.run, kDimText);
    }
}

void TabStackView::paintMarks(render::Painter& painter) const {
    const std::optional<DockSpace::Drag>& drag = m_space->drag();
    const TabStack* stack = m_space->model().stack(m_stack);
    if (!drag || stack == nullptr) {
        return;
    }
    if (drag->target == m_stack) {
        painter.strokeBorder(m_bar, CornerRadii{}, kDropBorder, kAccent);
        // The insertion mark goes before the tab that will follow the dropped one.
        std::vector<Rect> others;
        for (std::size_t i = 0; i < stack->panels.size() && i < m_tabs.size(); ++i) {
            if (stack->panels.at(i) != drag->panel) {
                others.push_back(m_tabs.at(i));
            }
        }
        float x = m_bar.left() + kTabBarInset;
        if (drag->index < others.size()) {
            x = others.at(drag->index).left() - (kTabGap / 2.0F);
        } else if (!others.empty()) {
            x = others.back().right() + (kTabGap / 2.0F);
        }
        painter.fillRect(Rect{.origin = {.x = x - (kInsertWidth / 2.0F), .y = m_bar.top()},
                              .size = {.width = kInsertWidth, .height = m_bar.size.height}},
                         kAccent);
    }
    if (drag->from == m_stack) {
        const render::MeasuredText* title = m_space->titleText(drag->panel);
        const float width = (title != nullptr ? title->size.width : 0.0F) + (2.0F * kTabPaddingX);
        const Rect ghost{
            .origin = {.x = drag->position.x - drag->grab.x, .y = drag->position.y - drag->grab.y},
            .size = {.width = width,
                     .height = m_space->emptyText().size.height + (2.0F * kTabPaddingY)}};
        painter.fillRoundedRect(ghost, CornerRadii::all(kTabRadius), kGhostFill);
        painter.strokeBorder(ghost, CornerRadii::all(kTabRadius), 1.0F, kGhostBorder);
        if (title != nullptr) {
            paintTitle(painter, ghost, *title, kText);
        }
    }
}

core::AutomationInfo TabStackView::automationInfo() const {
    core::AutomationInfo info{.role = core::AutomationRole::Panel};
    if (const std::optional<PanelId> active = m_space->model().activePanel(m_stack)) {
        if (const Panel* panel = m_space->model().panel(*active)) {
            info.name = panel->title;
        }
    }
    return info;
}

std::vector<core::AutomationPart> TabStackView::automationParts() const {
    std::vector<core::AutomationPart> parts;
    const TabStack* stack = m_space->model().stack(m_stack);
    if (stack == nullptr) {
        return parts;
    }
    for (std::size_t i = 0; i < stack->panels.size() && i < m_tabs.size(); ++i) {
        const PanelId id = stack->panels.at(i);
        const Panel* panel = m_space->model().panel(id);
        parts.push_back(
            core::AutomationPart{.segment = std::format("tab#{}", id.value),
                                 .info = {.role = core::AutomationRole::Tab,
                                          .name = panel != nullptr ? panel->title : std::string{},
                                          .state = {.selected = i == stack->active},
                                          .actions = {"press"}},
                                 .bounds = m_tabs.at(i),
                                 .children = {}});
    }
    return parts;
}

std::optional<std::size_t> TabStackView::tabAt(Point position) const {
    for (std::size_t i = 0; i < m_tabs.size(); ++i) {
        if (contains(m_tabs.at(i), position)) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace coil::docking
