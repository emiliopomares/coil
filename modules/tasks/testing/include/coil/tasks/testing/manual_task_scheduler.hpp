#pragma once

#include <coil/foundation/assert.hpp>
#include <coil/tasks/task_scheduler.hpp>
#include <coil/tasks/ui_dispatcher.hpp>

#include <cstddef>
#include <deque>
#include <utility>

namespace coil::tasks::testing {

/// A TaskScheduler whose tasks run when the test says so, on the test's thread.
class ManualTaskScheduler final : public TaskScheduler {
public:
    void schedule(UiTask task) override {
        COIL_EXPECTS(static_cast<bool>(task));
        m_tasks.push_back(std::move(task));
    }

    /// Tasks scheduled and not yet run.
    [[nodiscard]] std::size_t pending() const noexcept { return m_tasks.size(); }

    /// Runs the oldest task. Returns whether there was one.
    bool runNext() {
        if (m_tasks.empty()) {
            return false;
        }
        UiTask task = std::move(m_tasks.front());
        m_tasks.pop_front();
        task();
        return true;
    }

private:
    std::deque<UiTask> m_tasks;
};

} // namespace coil::tasks::testing
