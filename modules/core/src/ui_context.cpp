#include <coil/core/ui_context.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

namespace coil::core {

class Widget;

UiContext::UiContext()
    : m_uiThread{std::this_thread::get_id()} {}

UiContext::~UiContext() {
    // Rule 7: a widget outliving its context would unregister from a destroyed registry.
    COIL_EXPECTS(m_liveCount == 0);
}

Widget* UiContext::resolve(WidgetHandle handle) const {
    expectUiThread();
    if (handle.isNull() || handle.m_slot >= m_slots.size()) {
        return nullptr;
    }
    const Slot& slot = m_slots.at(handle.m_slot);
    return slot.generation == handle.m_generation ? slot.widget : nullptr;
}

std::size_t UiContext::widgetCount() const {
    expectUiThread();
    return m_liveCount;
}

WidgetHandle UiContext::add(Widget& widget, WidgetRegistration /*key*/) {
    expectUiThread();
    std::uint32_t index = 0;
    if (m_freeSlots.empty()) {
        COIL_EXPECTS(m_slots.size() < std::numeric_limits<std::uint32_t>::max());
        index = static_cast<std::uint32_t>(m_slots.size());
        m_slots.emplace_back();
    } else {
        index = m_freeSlots.back();
        m_freeSlots.pop_back();
    }
    Slot& slot = m_slots.at(index);
    slot.widget = &widget;
    ++m_liveCount;
    return WidgetHandle{index, slot.generation};
}

const std::vector<WidgetHandle>& UiContext::popupRequests() const {
    expectUiThread();
    return m_popupRequests;
}

void UiContext::setPopupRequested(WidgetHandle handle, bool requested, WidgetRegistration /*key*/) {
    expectUiThread();
    std::erase(m_popupRequests, handle);
    if (requested) {
        m_popupRequests.push_back(handle);
    }
}

void UiContext::remove(WidgetHandle handle, WidgetRegistration key) {
    expectUiThread();
    COIL_EXPECTS(resolve(handle) != nullptr);
    setPopupRequested(handle, false, key);
    Slot& slot = m_slots.at(handle.m_slot);
    slot.widget = nullptr;
    --m_liveCount;
    // Rule 4: a slot whose generation can't grow is retired, so generations never wrap.
    if (slot.generation < std::numeric_limits<std::uint32_t>::max()) {
        ++slot.generation;
        m_freeSlots.push_back(handle.m_slot);
    }
}

void UiContext::setFrameScheduler(platform::FrameScheduler* scheduler) {
    expectUiThread();
    m_frameScheduler = scheduler;
}

platform::FrameScheduler* UiContext::frameScheduler() const noexcept {
    return m_frameScheduler;
}

bool UiContext::isUiThread() const {
    return std::this_thread::get_id() == m_uiThread;
}

void UiContext::expectUiThread() const {
    // Rule 6 (ADR-0010): the registry belongs to the thread that created the context.
    COIL_EXPECTS(isUiThread());
}

} // namespace coil::core
