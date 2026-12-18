#pragma once

#include <coil/platform/input_source.hpp>

#include <functional>
#include <vector>

namespace coil::automation {

/// An InputSource that gives the events of another, `real`, followed by those injected into it: the
/// virtual device that automation acts through, so that an application handles what an agent does
/// in the same loop and the same way as what a user does. Before each poll it runs `beforePoll`,
/// e.g. the tasks that agents' requests posted to the UI thread. Borrows `real`. UI thread only.
class VirtualInput final : public platform::InputSource {
public:
    explicit VirtualInput(platform::InputSource& real, std::function<void()> beforePoll = {});

    /// Queues `event` for the next poll.
    void inject(const platform::RawInputEvent& event);

    [[nodiscard]] std::vector<platform::RawInputEvent> pollInput() override;

private:
    platform::InputSource* m_real;
    std::function<void()> m_beforePoll;
    std::vector<platform::RawInputEvent> m_injected;
};

} // namespace coil::automation
