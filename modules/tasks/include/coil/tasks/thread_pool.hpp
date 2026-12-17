#pragma once

#include <coil/tasks/task_scheduler.hpp>
#include <coil/tasks/ui_dispatcher.hpp>

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace coil::tasks {

/// A TaskScheduler with its own threads, which take tasks in the order they were scheduled
/// (ADR-0010).
class ThreadPool final : public TaskScheduler {
public:
    /// Precondition: threads > 0.
    explicit ThreadPool(std::size_t threads);

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ThreadPool(ThreadPool&&) = delete;
    ThreadPool& operator=(ThreadPool&&) = delete;

    /// Waits for the tasks that are running, and destroys those that have not started. Whatever the
    /// tasks use must outlive the pool.
    ~ThreadPool() override;

    void schedule(UiTask task) override;

private:
    void work();

    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::deque<UiTask> m_tasks;         ///< Guarded by m_mutex.
    bool m_closing = false;             ///< Guarded by m_mutex.
    std::vector<std::thread> m_threads; ///< Only touched by the constructor and destructor.
};

} // namespace coil::tasks
