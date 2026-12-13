#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/docking/dock_model.hpp>
#include <coil/docking/dock_space.hpp>
#include <coil/docking/tab_stack_view.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::docking {

namespace {

using foundation::Point;
using foundation::Rect;
using platform::ScreenPoint;

/// What an empty docked stack says.
constexpr std::string_view kEmptyText = "Drag a tab here";

[[nodiscard]] bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.x < rect.right() && point.y >= rect.top() &&
           point.y < rect.bottom();
}

[[nodiscard]] std::int32_t whole(float value) noexcept {
    return static_cast<std::int32_t>(std::lround(value));
}

[[nodiscard]] std::optional<std::size_t> indexOf(const TabStack& stack, PanelId panel) {
    const auto found = std::ranges::find(stack.panels, panel);
    if (found == stack.panels.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(std::distance(stack.panels.begin(), found));
}

} // namespace

foundation::Expected<std::unique_ptr<DockSpace>>
DockSpace::create(core::UiContext& context, const render::TextShaper& shaper, render::FontId font,
                  float fontSize, platform::WindowSystem& windows, FloatingWindows& floating) {
    foundation::Expected<render::MeasuredText> empty =
        render::measureText(shaper, font, fontSize, kEmptyText);
    if (!empty) {
        return std::unexpected{std::move(empty.error())};
    }
    return std::make_unique<DockSpace>(context, shaper, font, fontSize, windows, floating,
                                       std::move(*empty));
}

DockSpace::DockSpace(core::UiContext& context, const render::TextShaper& shaper,
                     render::FontId font, float fontSize, platform::WindowSystem& windows,
                     FloatingWindows& floating, render::MeasuredText emptyText)
    : m_context{&context}
    , m_shaper{&shaper}
    , m_font{font}
    , m_fontSize{fontSize}
    , m_windows{&windows}
    , m_floating{&floating}
    , m_emptyText{std::move(emptyText)} {}

DockSpace::Docked DockSpace::addStack(platform::WindowId window) {
    const StackId stack = m_model.addStack();
    auto view = std::make_unique<TabStackView>(*m_context, *this, stack);
    m_stacks.push_back(StackSlot{.stack = stack, .window = window, .view = view->handle()});
    return Docked{.stack = stack, .view = std::move(view)};
}

foundation::Expected<PanelId> DockSpace::addPanel(StackId stack, std::string title,
                                                  std::unique_ptr<core::Widget> content) {
    COIL_EXPECTS(content != nullptr);
    foundation::Expected<render::MeasuredText> measured =
        render::measureText(*m_shaper, m_font, m_fontSize, title);
    if (!measured) {
        return std::unexpected{std::move(measured.error())};
    }
    const foundation::Expected<PanelId> panel = m_model.addPanel(stack, std::move(title));
    if (!panel) {
        return panel;
    }
    const core::WidgetHandle handle = content->handle();
    m_panels.push_back(PanelSlot{.panel = *panel,
                                 .title = std::move(*measured),
                                 .parked = std::move(content),
                                 .handle = handle});
    sync();
    return panel;
}

foundation::Expected<void> DockSpace::activate(PanelId panel) {
    const std::optional<StackId> stack = m_model.stackOf(panel);
    if (!stack) {
        return m_model.activate(panel); // NotFound
    }
    if (m_model.activePanel(*stack) == panel) {
        return {};
    }
    if (foundation::Expected<void> done = m_model.activate(panel); !done) {
        return done;
    }
    sync();
    report(std::format("tab activated: {}", titleOf(panel)));
    return {};
}

foundation::Expected<void> DockSpace::move(PanelId panel, StackId to, std::size_t index) {
    const std::optional<StackId> from = m_model.stackOf(panel);
    if (foundation::Expected<void> done = m_model.move(panel, to, index); !done) {
        return done;
    }
    sync();
    if (from == to) {
        report(std::format("tab reordered: {} to position {}", titleOf(panel), index + 1));
    } else {
        report(std::format("tab docked: {} into stack {} at position {}", titleOf(panel), to.value,
                           index + 1));
    }
    return {};
}

foundation::Expected<StackId> DockSpace::tearOff(PanelId panel, ScreenPoint origin) {
    const std::optional<StackId> from = m_model.stackOf(panel);
    if (!from) {
        return foundation::makeUnexpected(foundation::ErrorCode::NotFound,
                                          std::format("no panel {} to close", panel.value));
    }
    const std::size_t index = indexOf(*m_model.stack(*from), panel).value_or(0);
    platform::WindowSize size = kMinFloatingSize;
    if (const TabStackView* source = view(*from)) {
        size.width = std::max(size.width, whole(source->contentBounds().size.width));
        size.height = std::max(size.height, whole(source->contentBounds().size.height));
    }
    const ScreenRect rect{.origin = origin, .size = size};
    const foundation::Expected<StackId> stack = m_model.detach(panel, rect);
    if (!stack) {
        return stack;
    }
    auto made = std::make_unique<TabStackView>(*m_context, *this, *stack);
    const core::WidgetHandle handle = made->handle();
    const foundation::Expected<platform::WindowId> window = m_floating->open(rect, std::move(made));
    if (!window) {
        const foundation::Expected<void> back = m_model.move(panel, *from, index);
        COIL_EXPECTS(back.has_value()); // the slot it just left
        sync();
        return std::unexpected{window.error()};
    }
    m_stacks.push_back(StackSlot{.stack = *stack, .window = *window, .view = handle});
    sync();
    report(std::format("tab torn off: {} into a new window", titleOf(panel)));
    return stack;
}

foundation::Expected<void> DockSpace::dockAll(StackId from, StackId to) {
    const TabStack* source = m_model.stack(from);
    if (source == nullptr) {
        return foundation::makeUnexpected(foundation::ErrorCode::NotFound,
                                          std::format("no tab stack with id {}", from.value));
    }
    if (m_model.stack(to) == nullptr) {
        return foundation::makeUnexpected(foundation::ErrorCode::NotFound,
                                          std::format("no tab stack with id {}", to.value));
    }
    if (from == to) {
        return {};
    }
    const std::vector<PanelId> panels = source->panels; // the source may go away
    for (const PanelId panel : panels) {
        const foundation::Expected<void> done =
            m_model.move(panel, to, m_model.stack(to)->panels.size());
        COIL_EXPECTS(done.has_value()); // both exist; appending is always in range
    }
    sync();
    report(std::format("tabs docked: {} into stack {}", panels.size(), to.value));
    return {};
}

foundation::Expected<std::unique_ptr<core::Widget>> DockSpace::close(PanelId panel) {
    const std::optional<StackId> stack = m_model.stackOf(panel);
    PanelSlot* slot = panelSlot(panel);
    if (!stack || slot == nullptr) {
        return foundation::makeUnexpected(foundation::ErrorCode::NotFound,
                                          std::format("no panel {} to close", panel.value));
    }
    const std::string title = titleOf(panel);
    if (TabStackView* shown = view(*stack); shown != nullptr && shown->shownPanel() == panel) {
        slot->parked = shown->takeShown();
    }
    std::unique_ptr<core::Widget> widget = std::move(slot->parked);
    const foundation::Expected<void> closed = m_model.close(panel);
    COIL_EXPECTS(closed.has_value()); // the panel exists
    std::erase_if(m_panels, [panel](const PanelSlot& each) { return each.panel == panel; });
    if (m_drag && m_drag->panel == panel) {
        m_drag.reset();
    }
    sync();
    report(std::format("tab closed: {}", title));
    return widget;
}

bool DockSpace::requestTabMenu(const TabMenuRequest& request) const {
    if (!m_onTabMenu) {
        return false;
    }
    m_onTabMenu(request);
    return true;
}

std::optional<platform::WindowId> DockSpace::windowOf(StackId stack) const noexcept {
    const StackSlot* slot = stackSlot(stack);
    return slot == nullptr ? std::nullopt : std::optional{slot->window};
}

std::optional<StackId> DockSpace::floatingIn(platform::WindowId window) const noexcept {
    for (const StackSlot& slot : m_stacks) {
        const TabStack* stack = m_model.stack(slot.stack);
        if (slot.window == window && stack != nullptr && stack->floating.has_value()) {
            return slot.stack;
        }
    }
    return std::nullopt;
}

core::Widget* DockSpace::content(PanelId panel) const {
    const auto found = std::ranges::find(m_panels, panel, &PanelSlot::panel);
    return found == m_panels.end() ? nullptr : m_context->resolve(found->handle);
}

const render::MeasuredText* DockSpace::titleText(PanelId panel) const noexcept {
    const auto found = std::ranges::find(m_panels, panel, &PanelSlot::panel);
    return found == m_panels.end() ? nullptr : &found->title;
}

void DockSpace::beginDrag(PanelId panel, platform::WindowId window, Point position, Point grab) {
    const std::optional<StackId> from = m_model.stackOf(panel);
    if (!from) {
        return;
    }
    m_drag =
        Drag{.panel = panel, .from = *from, .window = window, .position = position, .grab = grab};
    updateDrag(position);
}

void DockSpace::updateDrag(Point position) {
    if (!m_drag) {
        return;
    }
    m_drag->position = position;
    m_drag->target.reset();
    if (const std::optional<ScreenPoint> screen = toScreen(m_drag->window, position)) {
        if (const std::optional<Target> target = findTarget(*screen, m_drag->panel)) {
            m_drag->target = target->stack;
            m_drag->index = target->index;
        }
    }
    invalidateViews();
}

void DockSpace::endDrag(Point position) {
    updateDrag(position);
    if (!m_drag) {
        return;
    }
    const Drag drag = *m_drag;
    m_drag.reset();
    invalidateViews();
    if (drag.target) {
        const std::optional<StackId> from = m_model.stackOf(drag.panel);
        const TabStack* stack = from ? m_model.stack(*from) : nullptr;
        const bool unchanged =
            from == drag.target && stack != nullptr && indexOf(*stack, drag.panel) == drag.index;
        if (!unchanged) {
            if (foundation::Expected<void> done = move(drag.panel, *drag.target, drag.index);
                !done) {
                report(std::format("could not move {}: {}", titleOf(drag.panel),
                                   done.error().message()));
            }
        }
        return;
    }
    const std::optional<ScreenPoint> screen = toScreen(drag.window, position);
    if (!screen || overAnyWindow(*screen)) {
        return; // dropped inside a window but not on a tab bar
    }
    const ScreenPoint origin{.x = screen->x - whole(drag.grab.x + kTabBarInset),
                             .y = screen->y - whole(drag.grab.y + kTabBarInset)};
    const TabStack* source = m_model.stack(drag.from);
    if (source != nullptr && source->floating.has_value() && source->panels.size() == 1) {
        // The only tab of a floating window: move the window instead.
        const StackSlot* slot = stackSlot(drag.from);
        if (slot != nullptr && m_windows->setPosition(slot->window, origin).has_value()) {
            const foundation::Expected<void> recorded = m_model.setFloatingRect(
                drag.from, ScreenRect{.origin = origin, .size = source->floating->size});
            COIL_EXPECTS(recorded.has_value()); // a floating stack
            report(std::format("window moved: {}", titleOf(drag.panel)));
        }
        return;
    }
    if (const foundation::Expected<StackId> torn = tearOff(drag.panel, origin); !torn) {
        report(
            std::format("could not tear off {}: {}", titleOf(drag.panel), torn.error().message()));
    }
}

DockSpace::PanelSlot* DockSpace::panelSlot(PanelId panel) noexcept {
    const auto found = std::ranges::find(m_panels, panel, &PanelSlot::panel);
    return found == m_panels.end() ? nullptr : &*found;
}

const DockSpace::StackSlot* DockSpace::stackSlot(StackId stack) const noexcept {
    const auto found = std::ranges::find(m_stacks, stack, &StackSlot::stack);
    return found == m_stacks.end() ? nullptr : &*found;
}

TabStackView* DockSpace::view(StackId stack) const {
    const StackSlot* slot = stackSlot(stack);
    return slot == nullptr ? nullptr : dynamic_cast<TabStackView*>(m_context->resolve(slot->view));
}

void DockSpace::sync() {
    // First take every widget a view should no longer show, then give each view its own, so a
    // panel can move from one view to another in either order.
    for (const StackSlot& slot : m_stacks) {
        TabStackView* shown = view(slot.stack);
        if (shown == nullptr) {
            continue;
        }
        if (const std::optional<PanelId> current = shown->shownPanel();
            current && current != m_model.activePanel(slot.stack)) {
            PanelSlot* panel = panelSlot(*current);
            COIL_EXPECTS(panel != nullptr);
            panel->parked = shown->takeShown();
        }
    }
    for (const StackSlot& slot : m_stacks) {
        TabStackView* shown = view(slot.stack);
        const std::optional<PanelId> active = m_model.activePanel(slot.stack);
        if (shown == nullptr) {
            continue;
        }
        if (active && shown->shownPanel() != active) {
            PanelSlot* panel = panelSlot(*active);
            COIL_EXPECTS(panel != nullptr && panel->parked != nullptr);
            shown->show(*active, std::move(panel->parked));
        }
        shown->invalidate();
    }
    // Floating stacks the model dropped (their last tab left): close their windows.
    std::vector<platform::WindowId> closing;
    std::erase_if(m_stacks, [&](const StackSlot& slot) {
        if (m_model.stack(slot.stack) != nullptr) {
            return false;
        }
        closing.push_back(slot.window);
        return true;
    });
    for (const platform::WindowId window : closing) {
        if (foundation::Expected<void> closed = m_floating->close(window); !closed) {
            report(std::format("could not close window {}: {}", window.value,
                               closed.error().message()));
        }
    }
}

std::optional<DockSpace::Target> DockSpace::findTarget(ScreenPoint screen, PanelId dragged) const {
    // Later stacks first: floating windows are made after the docked ones and usually lie on top.
    for (const StackSlot& slot : std::views::reverse(m_stacks)) {
        const TabStackView* target = view(slot.stack);
        const TabStack* stack = m_model.stack(slot.stack);
        const foundation::Expected<ScreenPoint> origin = m_windows->position(slot.window);
        if (target == nullptr || stack == nullptr || !origin) {
            continue;
        }
        const Point local{.x = static_cast<float>(screen.x - origin->x),
                          .y = static_cast<float>(screen.y - origin->y)};
        if (!contains(target->tabBarBounds(), local)) {
            continue;
        }
        std::size_t index = 0;
        const std::vector<Rect>& tabs = target->tabBounds();
        for (std::size_t i = 0; i < stack->panels.size() && i < tabs.size(); ++i) {
            const Rect tab = tabs.at(i);
            if (stack->panels.at(i) != dragged && tab.left() + (tab.size.width / 2.0F) < local.x) {
                ++index;
            }
        }
        return Target{.stack = slot.stack, .index = index};
    }
    return std::nullopt;
}

std::optional<ScreenPoint> DockSpace::toScreen(platform::WindowId window, Point position) const {
    const foundation::Expected<ScreenPoint> origin = m_windows->position(window);
    if (!origin) {
        return std::nullopt;
    }
    return ScreenPoint{.x = origin->x + whole(position.x), .y = origin->y + whole(position.y)};
}

bool DockSpace::overAnyWindow(ScreenPoint screen) const {
    return std::ranges::any_of(m_stacks, [&](const StackSlot& slot) {
        const foundation::Expected<ScreenPoint> origin = m_windows->position(slot.window);
        const foundation::Expected<platform::WindowSize> size = m_windows->size(slot.window);
        return origin && size && screen.x >= origin->x && screen.y >= origin->y &&
               screen.x < origin->x + size->width && screen.y < origin->y + size->height;
    });
}

void DockSpace::report(std::string line) const {
    if (m_report) {
        m_report(std::move(line));
    }
}

std::string DockSpace::titleOf(PanelId panel) const {
    const Panel* found = m_model.panel(panel);
    return found == nullptr ? std::string{} : found->title;
}

void DockSpace::invalidateViews() const {
    for (const StackSlot& slot : m_stacks) {
        if (TabStackView* shown = view(slot.stack)) {
            shown->invalidate();
        }
    }
}

} // namespace coil::docking
