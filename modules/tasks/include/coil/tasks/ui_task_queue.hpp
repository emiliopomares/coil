#pragma once

#include <coil/tasks/ui_dispatcher.hpp>

#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>

namespace coil::tasks {

/// The UiDispatcher of an application's loop (ADR-0010): any thread posts, and the UI thread runs
/// what was posted each time round its loop.
class UiTaskQueue final : public UiDispatcher {
public:
    /// `wake` is called after each post(), on the thread that posts, to end the wait of a loop that
    /// is idle (e.g. WindowSystem::wake).
    explicit UiTaskQueue(std::function<void()> wake);

    UiTaskQueue(const UiTaskQueue&) = delete;
    UiTaskQueue& operator=(const UiTaskQueue&) = delete;
    UiTaskQueue(UiTaskQueue&&) = delete;
    UiTaskQueue& operator=(UiTaskQueue&&) = delete;
    /// Destroys the tasks that are left without running them.
    ~UiTaskQueue() override = default;

    void post(UiTask task) override;

    /// Runs the tasks posted before the call, in order; those that they post wait for the next one.
    /// Returns how many ran. UI thread only. Precondition: not called by one of the tasks.
    std::size_t runPending();

private:
    std::function<void()> m_wake;
    std::mutex m_mutex;
    std::deque<UiTask> m_tasks; ///< Guarded by m_mutex.
    bool m_running = false;     ///< Inside runPending().
};

} // namespace coil::tasks
