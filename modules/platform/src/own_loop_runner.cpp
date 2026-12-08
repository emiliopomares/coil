#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/window_system.hpp>

#include <expected>
#include <optional>
#include <vector>

namespace coil::platform {

namespace {

/// Clears a flag when it goes out of scope, whichever way run() ends.
class RunningGuard {
public:
    explicit RunningGuard(bool& running) noexcept
        : m_running{&running} {
        *m_running = true;
    }

    RunningGuard(const RunningGuard&) = delete;
    RunningGuard& operator=(const RunningGuard&) = delete;
    RunningGuard(RunningGuard&&) = delete;
    RunningGuard& operator=(RunningGuard&&) = delete;

    ~RunningGuard() { *m_running = false; }

private:
    bool* m_running;
};

} // namespace

Expected<void> OwnLoopRunner::run(AppDelegate& delegate) {
    COIL_EXPECTS(!m_running); // Rule 6.
    const RunningGuard guard{m_running};
    std::vector<WindowEvent> events = m_windows->pollEvents(); // Rule 1.
    while (true) {
        const Expected<IterationResult> result = delegate.iterate(events);
        if (!result.has_value()) {
            return std::unexpected(result.error()); // Rule 5.
        }
        if (result->quit) {
            return {}; // Rule 5.
        }
        const std::optional<Clock::Duration> wait = result->wait;
        if (!wait.has_value()) {
            // Rule 3: wait in slices until something arrives.
            events = m_windows->waitEvents(kIdleWait);
            while (events.empty()) {
                events = m_windows->waitEvents(kIdleWait);
            }
        } else if (*wait <= Clock::Duration::zero()) {
            events = m_windows->pollEvents(); // Rule 4.
        } else {
            events = m_windows->waitEvents(*wait); // Rule 2.
        }
    }
}

} // namespace coil::platform
