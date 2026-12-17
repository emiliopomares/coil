#include <coil/foundation/assert.hpp>
#include <coil/tasks/thread_pool.hpp>
#include <coil/tasks/ui_dispatcher.hpp>

#include <cstddef>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

namespace coil::tasks {

ThreadPool::ThreadPool(std::size_t threads) {
    COIL_EXPECTS(threads > 0);
    m_threads.reserve(threads);
    for (std::size_t i = 0; i < threads; ++i) {
        m_threads.emplace_back([this] { work(); });
    }
}

ThreadPool::~ThreadPool() {
    {
        std::deque<UiTask> dropped; // Destroyed once the lock is gone: a task may hold anything.
        const std::scoped_lock lock{m_mutex};
        m_closing = true;
        dropped.swap(m_tasks);
    }
    m_changed.notify_all();
    for (std::thread& thread : m_threads) {
        thread.join();
    }
}

void ThreadPool::schedule(UiTask task) {
    COIL_EXPECTS(static_cast<bool>(task));
    {
        const std::scoped_lock lock{m_mutex};
        if (m_closing) {
            return; // Scheduled by a task that the destructor waits for.
        }
        m_tasks.push_back(std::move(task));
    }
    m_changed.notify_one();
}

void ThreadPool::work() {
    while (true) {
        UiTask task;
        {
            std::unique_lock lock{m_mutex};
            m_changed.wait(lock, [this] { return m_closing || !m_tasks.empty(); });
            if (m_tasks.empty()) {
                return;
            }
            task = std::move(m_tasks.front());
            m_tasks.pop_front();
        }
        task();
    }
}

} // namespace coil::tasks
