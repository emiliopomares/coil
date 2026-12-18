#include <coil/automation/virtual_input.hpp>
#include <coil/platform/input_source.hpp>

#include <functional>
#include <iterator>
#include <utility>
#include <vector>

namespace coil::automation {

VirtualInput::VirtualInput(platform::InputSource& real, std::function<void()> beforePoll)
    : m_real{&real}
    , m_beforePoll{std::move(beforePoll)} {}

void VirtualInput::inject(const platform::RawInputEvent& event) {
    m_injected.push_back(event);
}

std::vector<platform::RawInputEvent> VirtualInput::pollInput() {
    if (m_beforePoll) {
        m_beforePoll(); // It may inject.
    }
    std::vector<platform::RawInputEvent> events = m_real->pollInput();
    events.insert(events.end(), std::make_move_iterator(m_injected.begin()),
                  std::make_move_iterator(m_injected.end()));
    m_injected.clear();
    return events;
}

} // namespace coil::automation
