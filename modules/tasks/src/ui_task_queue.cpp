#include <coil/foundation/assert.hpp>
#include <coil/tasks/ui_dispatcher.hpp>
#include <coil/tasks/ui_task_queue.hpp>

#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <utility>

namespace coil::tasks {

UiTaskQueue::UiTaskQueue(std::function<void()> wake)
    : m_wake{std::move(wake)} {
    COIL_EXPECTS(m_wake != nullptr);
}

void UiTaskQueue::post(UiTask task) {
    COIL_EXPECTS(static_cast<bool>(task));
    {
        const std::scoped_lock lock{m_mutex};
        m_tasks.push_back(std::move(task));
    }
    m_wake();
}

std::size_t UiTaskQueue::runPending() {
    COIL_EXPECTS(!m_running);
    std::deque<UiTask> batch;
    {
        const std::scoped_lock lock{m_mutex};
        batch.swap(m_tasks);
    }
    m_running = true;
    // No lock is held while they run, so that they and other threads can post.
    for (UiTask& task : batch) {
        task();
    }
    m_running = false;
    return batch.size();
}

} // namespace coil::tasks
