#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/window_system.hpp>

#include <chrono>
#include <optional>
#include <span>

namespace coil::platform {

/// What one loop iteration asks of the runner (SPEC-0046).
struct IterationResult {
    /// How long the runner may wait for events before the next iteration: nothing = until an event
    /// arrives; zero = don't wait. Negative durations are treated as zero.
    std::optional<Clock::Duration> wait;
    /// End the loop after this iteration.
    bool quit = false;

    friend bool operator==(const IterationResult&, const IterationResult&) = default;
};

/// Port, implemented by the application: the body of its main loop (SPEC-0046).
class AppDelegate {
public:
    virtual ~AppDelegate();

    AppDelegate(const AppDelegate&) = delete;
    AppDelegate& operator=(const AppDelegate&) = delete;
    AppDelegate(AppDelegate&&) = delete;
    AppDelegate& operator=(AppDelegate&&) = delete;

    /// One iteration. `events` are the window events since the previous iteration (possibly none).
    /// An error ends the loop and is returned by AppRunner::run.
    [[nodiscard]] virtual Expected<IterationResult>
    iterate(std::span<const WindowEvent> events) = 0;

protected:
    AppDelegate() = default;
};

/// Port: drives an AppDelegate until it quits or fails (SPEC-0046).
class AppRunner {
public:
    virtual ~AppRunner();

    AppRunner(const AppRunner&) = delete;
    AppRunner& operator=(const AppRunner&) = delete;
    AppRunner(AppRunner&&) = delete;
    AppRunner& operator=(AppRunner&&) = delete;

    /// Drives `delegate`. Returns success when it quits, or its error when it fails. A host-owned
    /// runner may instead return at once and keep driving the delegate from the host's loop:
    /// application code must not rely on run() blocking.
    [[nodiscard]] virtual Expected<void> run(AppDelegate& delegate) = 0;

protected:
    AppRunner() = default;
};

/// Runs its own blocking loop on WindowSystem::waitEvents (SPEC-0046 rules 1-6).
class OwnLoopRunner final : public AppRunner {
public:
    /// The wait when an iteration asks to wait for events; the next iteration runs when it ends,
    /// with or without events (rule 3, Amendment 1).
    static constexpr Clock::Duration kIdleWait = std::chrono::seconds{60};

    /// `windows` must outlive the runner.
    explicit OwnLoopRunner(WindowSystem& windows) noexcept
        : m_windows{&windows} {}

    /// Precondition: not already running (rule 6).
    [[nodiscard]] Expected<void> run(AppDelegate& delegate) override;

private:
    WindowSystem* m_windows;
    bool m_running = false;
};

} // namespace coil::platform
