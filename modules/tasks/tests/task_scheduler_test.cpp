#include <coil/foundation/error.hpp>
#include <coil/tasks/async_result.hpp>
#include <coil/tasks/task_scheduler.hpp>
#include <coil/tasks/testing/manual_task_scheduler.hpp>
#include <coil/tasks/thread_pool.hpp>
#include <coil/tasks/ui_dispatcher.hpp>
#include <coil/tasks/ui_task_queue.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <latch>
#include <memory>
#include <optional>
#include <stop_token>
#include <thread>
#include <vector>

namespace {

using coil::ErrorCode;
using coil::Expected;
using coil::tasks::AsyncResult;
using coil::tasks::runOn;
using coil::tasks::ThreadPool;
using coil::tasks::UiTask;
using coil::tasks::UiTaskQueue;
using coil::tasks::testing::ManualTaskScheduler;

/// The code of the error in `result`, which must be ready; nullopt if it holds no error.
template <typename T>
[[nodiscard]] std::optional<ErrorCode> errorOf(AsyncResult<T>& result) {
    const std::optional<Expected<T>> outcome = result.take();
    return outcome && !*outcome ? std::optional{outcome->error().code()} : std::nullopt;
}

TEST(RunOn, GivesTheOutcomeOnceTheWorkRan) {
    ManualTaskScheduler scheduler;
    AsyncResult<int> sum =
        runOn(scheduler, [](const std::stop_token&) -> Expected<int> { return 42; });
    AsyncResult<void> failing = runOn(scheduler, [](const std::stop_token&) -> Expected<void> {
        return coil::makeUnexpected(ErrorCode::NotFound, "gone");
    });
    EXPECT_FALSE(sum.isReady());
    EXPECT_TRUE(scheduler.runNext());
    EXPECT_EQ(sum.take().value_or(Expected<int>{0}).value_or(0), 42);
    EXPECT_FALSE(failing.isReady());
    EXPECT_TRUE(scheduler.runNext());
    EXPECT_EQ(errorOf(failing), ErrorCode::NotFound);
    EXPECT_FALSE(scheduler.runNext());
}

TEST(RunOn, WorkCancelledBeforeItStartsNeverRuns) {
    ManualTaskScheduler scheduler;
    bool ran = false;
    AsyncResult<void> result = runOn(scheduler, [&ran](const std::stop_token&) -> Expected<void> {
        ran = true;
        return {};
    });
    result.cancel();
    EXPECT_TRUE(scheduler.runNext());
    EXPECT_FALSE(ran);
    EXPECT_EQ(errorOf(result), ErrorCode::Cancelled);
}

TEST(RunOn, AsksRunningWorkToStop) {
    ManualTaskScheduler scheduler;
    std::optional<AsyncResult<int>> result;
    bool asked = false;
    result = runOn(scheduler, [&](const std::stop_token& stop) -> Expected<int> {
        result.reset(); // Nobody wants it any more.
        asked = stop.stop_requested();
        return 1;
    });
    EXPECT_TRUE(scheduler.runNext());
    EXPECT_TRUE(asked);
}

TEST(ThreadPool, RunsTasksAtTheSameTimeOnOtherThreads) {
    std::latch together{3}; // Reached only if two tasks and this thread are there at once.
    std::vector<std::thread::id> threads(2);
    {
        ThreadPool pool{2};
        for (std::thread::id& thread : threads) {
            pool.schedule(UiTask{[&together, &thread] {
                thread = std::this_thread::get_id();
                together.arrive_and_wait();
            }});
        }
        together.arrive_and_wait();
    }
    EXPECT_NE(threads.front(), threads.back());
    EXPECT_NE(threads.front(), std::this_thread::get_id());
}

TEST(ThreadPool, ClosingFinishesWhatRunsAndDropsTheRest) {
    const auto witness = std::make_shared<int>(0);
    std::atomic<bool> finished = false;
    std::latch started{1};
    std::latch go{1};
    auto pool = std::make_unique<ThreadPool>(1);
    pool->schedule(UiTask{[&started, &go, &finished] {
        started.count_down();
        go.wait();
        finished = true;
    }});
    pool->schedule(UiTask{[witness] { ++*witness; }});
    started.wait();
    std::thread closer{[&pool] { pool.reset(); }};
    // The waiting task goes while the first one is still running.
    while (witness.use_count() > 1) {
        std::this_thread::yield();
    }
    EXPECT_FALSE(finished);
    go.count_down();
    closer.join();
    EXPECT_TRUE(finished) << "the pool did not wait";
    EXPECT_EQ(*witness, 0);
}

TEST(UiTaskQueue, RunsWhatOtherThreadsPostOnTheThreadThatAsks) {
    constexpr std::size_t kPosts = 100;
    std::atomic<std::size_t> woken = 0;
    UiTaskQueue queue{[&woken] { ++woken; }};
    std::vector<std::thread::id> ran;
    {
        ThreadPool pool{4};
        std::latch posted{kPosts};
        for (std::size_t i = 0; i < kPosts; ++i) {
            pool.schedule(UiTask{[&queue, &ran, &posted] {
                queue.post(UiTask{[&ran] { ran.push_back(std::this_thread::get_id()); }});
                posted.count_down();
            }});
        }
        posted.wait();
    }
    EXPECT_TRUE(ran.empty());
    EXPECT_EQ(woken, kPosts);
    EXPECT_EQ(queue.runPending(), kPosts);
    EXPECT_EQ(ran, std::vector(kPosts, std::this_thread::get_id()));
}

TEST(UiTaskQueue, WhatATaskPostsWaitsForTheNextRound) {
    UiTaskQueue queue{[] {}};
    std::vector<int> order;
    queue.post(UiTask{[&queue, &order] {
        order.push_back(1);
        queue.post(UiTask{[&order] { order.push_back(3); }});
    }});
    queue.post(UiTask{[&order] { order.push_back(2); }});
    EXPECT_EQ(queue.runPending(), 2U);
    EXPECT_EQ(order, (std::vector{1, 2}));
    EXPECT_EQ(queue.runPending(), 1U);
    EXPECT_EQ(order, (std::vector{1, 2, 3}));
}

} // namespace
