#pragma once

#include <coil/foundation/error.hpp>
#include <coil/tasks/async_result.hpp>
#include <coil/tasks/ui_dispatcher.hpp>

#include <concepts>
#include <stop_token>
#include <type_traits>
#include <utility>

namespace coil::tasks {

/// Port: runs work away from the UI thread (ADR-0010). An application may plug in its own job
/// system; ThreadPool is the default, and tests use testing::ManualTaskScheduler.
class TaskScheduler {
public:
    virtual ~TaskScheduler() = 0;
    TaskScheduler(const TaskScheduler&) = delete;
    TaskScheduler& operator=(const TaskScheduler&) = delete;
    TaskScheduler(TaskScheduler&&) = delete;
    TaskScheduler& operator=(TaskScheduler&&) = delete;

    /// Queues `task` to run once on some thread, possibly at the same time as others. Callable from
    /// any thread; never runs it before returning. A task that never gets to run is destroyed.
    /// Precondition: `task` is not empty.
    virtual void schedule(UiTask task) = 0;

protected:
    TaskScheduler() = default;
};

/// Runs `work` on `scheduler` and returns its outcome once there is one. `work` takes a
/// std::stop_token, which asks it to stop when the result is cancelled or dropped, and returns an
/// Expected<T>. Work cancelled before it starts never runs.
template <typename F>
    requires std::invocable<F&, std::stop_token>
[[nodiscard]] auto runOn(TaskScheduler& scheduler, F work)
    -> AsyncResult<typename std::invoke_result_t<F&, std::stop_token>::value_type> {
    using T = std::invoke_result_t<F&, std::stop_token>::value_type;
    AsyncPair<T> pair = makeAsync<T>();
    scheduler.schedule(UiTask{[promise = std::move(pair.promise), work = std::move(work)] mutable {
        const std::stop_token stop = promise.stopToken();
        if (stop.stop_requested()) {
            return;
        }
        Expected<T> outcome = work(stop);
        // Not set if it was cancelled meanwhile: then nobody waits for it.
        if (!outcome) {
            [[maybe_unused]] const bool set = promise.fail(std::move(outcome).error());
        } else if constexpr (std::is_void_v<T>) {
            [[maybe_unused]] const bool set = promise.complete();
        } else {
            [[maybe_unused]] const bool set = promise.complete(*std::move(outcome));
        }
    }});
    return std::move(pair.result);
}

} // namespace coil::tasks
