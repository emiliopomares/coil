#include <coil/docking/dock_model.hpp>
#include <coil/foundation/error.hpp>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace coil::docking {

namespace {

[[nodiscard]] std::unexpected<foundation::Error> unknownPanel(PanelId panel) {
    return foundation::makeUnexpected(foundation::ErrorCode::NotFound,
                                      std::format("no panel with id {}", panel.value));
}

[[nodiscard]] std::unexpected<foundation::Error> unknownStack(StackId stack) {
    return foundation::makeUnexpected(foundation::ErrorCode::NotFound,
                                      std::format("no tab stack with id {}", stack.value));
}

[[nodiscard]] auto nth(auto& range, std::size_t index) {
    return std::next(range.begin(), static_cast<std::ptrdiff_t>(index));
}

} // namespace

StackId DockModel::addStack() {
    const StackId id{.value = m_nextStack++};
    m_stacks.push_back(TabStack{.id = id});
    return id;
}

foundation::Expected<PanelId> DockModel::addPanel(StackId stack, std::string title) {
    TabStack* target = findStack(stack);
    if (target == nullptr) {
        return unknownStack(stack);
    }
    const PanelId id{.value = m_nextPanel++};
    m_panels.push_back(Panel{.id = id, .title = std::move(title)});
    target->panels.push_back(id);
    return id;
}

foundation::Expected<void> DockModel::activate(PanelId panel) {
    std::size_t index = 0;
    TabStack* holder = holderOf(panel, index);
    if (holder == nullptr) {
        return unknownPanel(panel);
    }
    holder->active = index;
    return {};
}

foundation::Expected<void> DockModel::move(PanelId panel, StackId to, std::size_t index) {
    std::size_t from = 0;
    TabStack* source = holderOf(panel, from);
    if (source == nullptr) {
        return unknownPanel(panel);
    }
    const TabStack* target = findStack(to);
    if (target == nullptr) {
        return unknownStack(to);
    }
    const std::size_t room = target->panels.size() - (source == target ? 1U : 0U);
    if (index > room) {
        return foundation::makeUnexpected(
            foundation::ErrorCode::InvalidArgument,
            std::format("tab index {} is past the end of stack {} ({} tabs)", index, to.value,
                        room));
    }
    if (source == target) { // a reorder: never empties (and so never removes) the stack
        source->panels.erase(nth(source->panels, from));
        source->panels.insert(nth(source->panels, index), panel);
        source->active = index;
        return {};
    }
    removeAt(*source, from); // may remove the source stack: find the target again
    TabStack* destination = findStack(to);
    destination->panels.insert(nth(destination->panels, index), panel);
    destination->active = index;
    return {};
}

foundation::Expected<StackId> DockModel::detach(PanelId panel, ScreenRect rect) {
    std::size_t from = 0;
    TabStack* source = holderOf(panel, from);
    if (source == nullptr) {
        return unknownPanel(panel);
    }
    if (source->floating.has_value() && source->panels.size() == 1) {
        return foundation::makeUnexpected(
            foundation::ErrorCode::InvalidArgument,
            std::format("panel {} is already alone in a floating stack", panel.value));
    }
    removeAt(*source, from);
    const StackId id{.value = m_nextStack++};
    m_stacks.push_back(TabStack{.id = id, .panels = {panel}, .floating = rect});
    return id;
}

foundation::Expected<void> DockModel::close(PanelId panel) {
    std::size_t from = 0;
    TabStack* source = holderOf(panel, from);
    if (source == nullptr) {
        return unknownPanel(panel);
    }
    removeAt(*source, from);
    std::erase_if(m_panels, [panel](const Panel& each) { return each.id == panel; });
    return {};
}

foundation::Expected<void> DockModel::setFloatingRect(StackId stack, ScreenRect rect) {
    TabStack* target = findStack(stack);
    if (target == nullptr) {
        return unknownStack(stack);
    }
    if (!target->floating.has_value()) {
        return foundation::makeUnexpected(
            foundation::ErrorCode::InvalidArgument,
            std::format("tab stack {} is docked, not floating", stack.value));
    }
    target->floating = rect;
    return {};
}

const TabStack* DockModel::stack(StackId id) const noexcept {
    const auto found = std::ranges::find(m_stacks, id, &TabStack::id);
    return found == m_stacks.end() ? nullptr : &*found;
}

std::optional<StackId> DockModel::stackOf(PanelId panel) const noexcept {
    for (const TabStack& each : m_stacks) {
        if (std::ranges::contains(each.panels, panel)) {
            return each.id;
        }
    }
    return std::nullopt;
}

const Panel* DockModel::panel(PanelId id) const noexcept {
    const auto found = std::ranges::find(m_panels, id, &Panel::id);
    return found == m_panels.end() ? nullptr : &*found;
}

std::optional<PanelId> DockModel::activePanel(StackId stack) const noexcept {
    const TabStack* found = this->stack(stack);
    if (found == nullptr || found->panels.empty()) {
        return std::nullopt;
    }
    return *nth(found->panels, found->active);
}

TabStack* DockModel::findStack(StackId id) noexcept {
    const auto found = std::ranges::find(m_stacks, id, &TabStack::id);
    return found == m_stacks.end() ? nullptr : &*found;
}

TabStack* DockModel::holderOf(PanelId panel, std::size_t& index) noexcept {
    for (TabStack& each : m_stacks) {
        const auto found = std::ranges::find(each.panels, panel);
        if (found != each.panels.end()) {
            index = static_cast<std::size_t>(std::distance(each.panels.begin(), found));
            return &each;
        }
    }
    return nullptr;
}

void DockModel::removeAt(TabStack& stack, std::size_t index) {
    stack.panels.erase(nth(stack.panels, index));
    if (index < stack.active || stack.active >= stack.panels.size()) {
        stack.active = stack.active == 0 ? 0 : stack.active - 1;
    }
    if (stack.panels.empty()) {
        stack.active = 0;
        if (stack.floating.has_value()) {
            const StackId gone = stack.id;
            std::erase_if(m_stacks, [gone](const TabStack& each) { return each.id == gone; });
        }
    }
}

} // namespace coil::docking
