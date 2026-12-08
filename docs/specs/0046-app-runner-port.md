# SPEC-0046: App runner port: the application's loop body, driven by an own loop or by a host

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-07 |
| Module(s) | `coil::platform` |
| Epic | [EPIC-003](../epics/EPIC-003-app-main-loop.md) (spec 1) |
| Related ADRs | ADR-0004 (ports and adapters), ADR-0010 (UI thread), ADR-0013 (errors) |
| Depends on | EPIC-002 (`WindowSystem::waitEvents`, `Clock`, `FakeWindowSystem`) |

> **Scope Gate checklist**
> - [x] One concern: the application writes its loop body once (`AppDelegate`), and an `AppRunner` decides how it is driven; `OwnLoopRunner` drives it from a blocking loop that sleeps as long as the body asks
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (6)
> - [x] Touches 1 module (`platform`); no new dependency or layering edge
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: Q1–Q5 resolved as recommended)

---

## 1. Problem / Motivation
Every example so far writes its own `while (true) { waitEvents(…) }`. That can't run where the
host owns the loop (the web, some mobile platforms, SDL3 main callbacks), and it can't tell "sleep
until input" from "wake for the next animation frame". EPIC-003 splits the loop in two: the
application provides the **body** of one iteration, and a **runner** drives it. This spec defines
that seam and the portable runner that owns its loop. The SDL3 callback runner (spec 3) and the
frame scheduler that decides how long to sleep (spec 2) build on it.

## 2. Scope
- `AppDelegate` port: one loop iteration, given the window events since the last one; it answers
  how long the runner may wait before the next iteration, or that the app quits.
- `IterationResult`: that answer.
- `AppRunner` port: `run(AppDelegate&)`.
- `OwnLoopRunner`: the portable runner over `WindowSystem` (no OS code; lives in
  `modules/platform/src`).

## 3. Out of Scope
- Deciding how long to wait (the frame scheduler, spec 2) and VSync pacing (spec 4).
- The SDL3 main-callbacks runner (spec 3), and how an application's entry point picks a runner.
- Waking a waiting loop from another thread (Q5).
- Raw input (`InputSource`): the delegate polls it itself; the runner only passes window events.
- Draining `UiDispatcher` tasks: the delegate (later `UiWindow`/app) does it in its iteration.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/platform/include/coil/platform/app_runner.hpp
namespace coil::platform {

/// What one iteration asks of the runner (SPEC-0046).
struct IterationResult {
    /// How long the runner may wait for events before the next iteration: nothing = until an event
    /// arrives; zero = don't wait. Negative durations are treated as zero.
    std::optional<Clock::Duration> wait;
    /// End the loop after this iteration.
    bool quit = false;
    friend bool operator==(const IterationResult&, const IterationResult&) = default;
};

/// Port, implemented by the application: the body of its main loop.
class AppDelegate {
public:
    virtual ~AppDelegate();
    /// One iteration. `events` are the window events since the previous iteration (possibly none).
    /// An error ends the loop and is returned by AppRunner::run.
    [[nodiscard]] virtual Expected<IterationResult> iterate(std::span<const WindowEvent> events) = 0;
    // copy/move deleted; protected default constructor
};

/// Port: drives an AppDelegate until it quits or fails.
class AppRunner {
public:
    virtual ~AppRunner();
    /// Drives `delegate`. Returns success when it quits, or its error when it fails. A host-owned
    /// runner (spec 3) may return before that and keep driving it from the host's loop (Q2).
    [[nodiscard]] virtual Expected<void> run(AppDelegate& delegate) = 0;
};

/// Runs its own blocking loop on WindowSystem::waitEvents (rules 1–6).
class OwnLoopRunner final : public AppRunner {
public:
    /// The longest single wait when an iteration asks to wait for events (rule 3).
    static constexpr Clock::Duration kIdleWait = std::chrono::seconds{60};
    /// `windows` must outlive the runner.
    explicit OwnLoopRunner(WindowSystem& windows);
    [[nodiscard]] Expected<void> run(AppDelegate& delegate) override;
};

} // namespace coil::platform
```

### 4.2 Behavioral rules (OwnLoopRunner)
1. The first iteration runs at once, with the events pending at that moment (`pollEvents`), without
   waiting.
2. After an iteration whose `wait` is a positive duration *d*, the runner calls `waitEvents(d)` and
   runs the next iteration with what it returns, even if that is no events (the wait elapsed).
3. After an iteration whose `wait` is empty, the runner calls `waitEvents(kIdleWait)` and runs the
   next iteration with what it returns, even if that is no events: any wake-up (a window event,
   pending input, or the slice elapsing) reaches the delegate, which polls input itself
   (Amendment 1).
4. After an iteration whose `wait` is zero or negative, the runner takes pending events with
   `pollEvents` and runs the next iteration without waiting.
5. An iteration with `quit` set is the last: `run` returns success without waiting again. An
   iteration that returns an error is the last: `run` returns that error.
6. `run` must not be called while the same runner is already running (`COIL_EXPECTS`).

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| Delegate returns an error | `run` returns it (rule 5) |
| `quit` together with a `wait` | `quit` wins; no wait (rule 5) |
| `waitEvents` returns early with no events while idle (e.g. input arrived) | The next iteration runs at once (rule 3) |
| Nested `run` on the same runner | Precondition violation (rule 6) |

### 4.4 Threading and lifetime
`run` runs on the calling thread (the UI thread, ADR-0010) and calls the delegate there. The runner
holds a reference to the `WindowSystem`; the delegate is only borrowed for the call.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable.

## 5. Acceptance Criteria
Tests use `FakeWindowSystem` with a `FakeClock` (its waits advance the clock; its wait hook can
deliver an event "during" a wait) and a scripted delegate that records each call's time and events
and returns a scripted sequence of results.

- **AC-1** — Given a resize is pending, when `run` starts, then the first iteration sees that resize
  and the clock has not moved (rule 1).
- **AC-2** — Given the first iteration returns `wait = 16 ms` and the second `quit`, with no events,
  then the second iteration runs at t = 16 ms with no events; and if the wait hook queues a resize
  during that wait, the second iteration runs at t = 0 with the resize (rule 2).
- **AC-3** — Given every iteration returns `wait = nothing` until the third, which quits, and the
  wait hook queues nothing, then the iterations run at t = 0, `kIdleWait` and 2 × `kIdleWait`, each
  after the first with no events (rule 3, Amendment 1).
- **AC-4** — Given the first iteration returns `wait = 0` and the second `wait = −5 ms`, then three
  iterations run at t = 0 and the hook never runs (rule 4).
- **AC-5** — Given the second iteration returns `quit` with `wait = 16 ms`, then `run` succeeds after
  two iterations and the clock stays at 0; given a delegate whose first iteration returns an
  `Unavailable` error, `run` returns that error after one iteration (rule 5).
- **AC-6** — A delegate that calls `run` on the same runner from its iteration dies with
  "precondition failed" (rule 6).
- **AC-7** — Given the first iteration returns `wait = nothing` and the wait hook injects a raw
  pointer move, then the second iteration runs at t = 0 with no window events, and the move is
  pending in `pollInput()` when it runs (rule 3, fake rule F1; Amendment 1).
- **AC-8** — `FakeWindowSystem`: given input is pending, `waitEvents(100 ms)` returns no events at
  once, without advancing the clock or calling the wait hook; given the wait hook injects input,
  likewise without advancing the clock (fake rule F1; Amendment 1).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `OwnLoopRunner.AC1_FirstIterationDoesNotWait` | unit | FakeWindowSystem, FakeClock | |
| AC-2 | `OwnLoopRunner.AC2_TimedWaitThenIterate` | unit | FakeWindowSystem, FakeClock | |
| AC-3 | `OwnLoopRunner.AC3_EveryIdleWakeIterates` | unit | FakeWindowSystem, FakeClock | Amendment 1 (replaces `AC3_IdleWaitsUntilAnEvent`) |
| AC-4 | `OwnLoopRunner.AC4_ZeroWaitPolls` | unit | FakeWindowSystem, FakeClock | |
| AC-5 | `OwnLoopRunner.AC5_QuitAndErrorEndTheLoop` | unit | FakeWindowSystem, FakeClock | |
| AC-6 | `OwnLoopRunnerDeathTest.AC6_NestedRunDies` | unit | FakeWindowSystem | death test |
| AC-7 | `OwnLoopRunner.AC7_InputWakesTheIdleLoop` | unit | FakeWindowSystem, FakeClock | Amendment 1 |
| AC-8 | `FakeWindowSystem.AM1_PendingInputEndsTheWait` | unit | FakeWindowSystem, FakeClock | Amendment 1 |

## 7. Non-Functional Requirements
- Idle costs one wake-up, and one delegate iteration, per `kIdleWait` (a minute): effectively 0 % CPU.

## 8. Architectural Impact
- Modules: `platform` only (`app_runner.hpp`, `app_runner.cpp`, `own_loop_runner.cpp`, tests).
- New public API: `IterationResult`, `AppDelegate`, `AppRunner`, `OwnLoopRunner`.
- New dependencies: none.
- EPIC-003's table entry corrected to `coil::platform` (Q1).

## 9. Open Questions
Resolved 2026-12-07: all as recommended.
- **Q1 — The runner lives in `platform`, not `app`.** *Recommended:* `platform`. In the layering,
  `app` is the composition root above every module, but `UiWindow` (`core`, EPIC-013) must drive
  frames through this seam, and the SDL3 callback runner (spec 3) lives in `backends/platform_sdl3`,
  which may depend only on `platform`. In `platform` both work with no new edge and no ADR. EPIC-003's
  table entry is corrected to `coil::platform` (an epic text change, so it needs your approval).
- **Q2 — `run` may return early under a host-owned runner.** *Recommended:* yes, documented on
  `AppRunner::run`: the own-loop runner returns when the app ends; a host-owned runner may return at
  once and keep calling the delegate from the host (as Emscripten and SDL3 callbacks require).
  Application code must not rely on `run` blocking. Spec 3 defines the details.
- **Q3 — The wait is expressed by the iteration's result**, not by calls on the runner.
  *Recommended:* yes: the delegate needs no access to the runner, and a host-owned runner can map
  "wait for events" and "wait d" onto its host (for SDL3, the callback rate hint).
- **Q4 — Idle waits in slices of one minute.** *Recommended:* a slice keeps `waitEvents`'s timeout
  finite on every backend; one minute is invisible in CPU use. Alternative: add a "wait forever" to
  `WindowSystem`, changing a done port.
- **Q5 — Waking the loop from another thread is a separate spec.** While idle, a task posted to
  `UiDispatcher` from a worker thread waits until the next event. Milestone 2's counter is
  synchronous, so it isn't needed yet. *Recommended:* add EPIC-003 **spec 5, "Wake the loop from
  other threads"** (a `WindowSystem` wake call, used by a thread-safe `UiDispatcher`), planned after
  spec 2 (adding a spec needs your approval).

### Amendment 1 (2026-12-08): every idle wake-up reaches the delegate
**Why.** Found while preparing SPEC-0050: under the original rule 3, an idle application never
reacted to input. `waitEvents` returns window events only; input is polled separately
(`InputSource`). The SDL3 backend's `waitEvents` returns early, with no window events, when input
is pending (SPEC-0026 rule 7), and the runner went back to waiting without running the delegate,
which is the only code that polls input. The input stayed pending, so every later wait returned at
once: a busy loop that never handled the click. `FakeWindowSystem` hid this: its `waitEvents`
ignored pending input.

**Changes.**
- Rule 3 (above): after an idle iteration, the runner waits one `kIdleWait` slice and always runs
  the next iteration with whatever it returned. Rejected alternative: give the runner the
  `InputSource` so it can check for pending input, which couples it to input and needs a new
  "peek" on the port.
- **Fake rule F1** (`FakeWindowSystem::waitEvents`, matching the SDL3 backend and SPEC-0026 rule 7):
  pending input ends a wait with no window events, without advancing the clock; input queued by
  the wait hook does too.
- AC-3 is rewritten; AC-7 and AC-8 are new. The other ACs and their tests are unchanged.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0046): …`):
   - **Stubs:** `app_runner.hpp` complete (§4.1); `src/app_runner.cpp` defines the two ports'
     destructors (as `clock.cpp` does); `src/own_loop_runner.cpp`: the constructor stores the
     `WindowSystem`; `run` is the stub: it returns success without calling the delegate.
   - **Tests:** `modules/platform/tests/own_loop_runner_test.cpp` (AC-1 to AC-6), added to the
     platform test target. A `ScriptedDelegate` (in the test file) records `(time, events)` per call
     and returns a scripted result sequence; past the script's end it returns `quit`, so a wrong
     runner can't loop forever. AC-6's delegate calls `run` on the same runner from `iterate`.
   - **Expected Red:** all 6 fail on assertions (no iterations recorded; AC-5's error not returned;
     AC-6 "failed to die").
2. **Green:** `own_loop_runner.cpp`: an `m_running` flag (`COIL_EXPECTS(!m_running)`, set for the
   duration of `run`); events = `pollEvents()` first; loop: call `iterate`; return its error or, on
   `quit`, success; otherwise compute the next events: `wait` empty → `waitEvents(kIdleWait)` until
   non-empty; `wait` ≤ 0 → `pollEvents()`; else `waitEvents(*wait)`.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan` (single-threaded: no `tsan`, §6).

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/platform/include/coil/platform/app_runner.hpp` | create | Ports, `IterationResult`, `OwnLoopRunner` |
| `modules/platform/src/app_runner.cpp`, `src/own_loop_runner.cpp` | create | Port destructors; the runner |
| `modules/platform/CMakeLists.txt` | modify | New sources |
| `modules/platform/tests/own_loop_runner_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-6 |
| `docs/epics/EPIC-003-app-main-loop.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **A wrong runner could loop forever in a test**: the scripted delegate quits when its script runs
  out, and the fake's waits always return (they advance the clock).
- **`m_running` must be reset on every exit path** (error, quit): a scope guard in `run`.

### 10.4 Amendment 1 plan
1. **Red** (commit `test(0046): …`). The current code is the "stub": no production change.
   - `own_loop_runner_test.cpp`: `AC3_IdleWaitsUntilAnEvent` is replaced by
     `AC3_EveryIdleWakeIterates`; `AC7_InputWakesTheIdleLoop` is added, with a delegate that
     records, on each call, whether `pollInput()` has the move. Both wait hooks queue a resize on
     their 5th call as a safety stop, so the old runner, which ignores empty wakes, ends instead
     of looping forever, and fails on assertions.
   - `fake_window_system_test.cpp`: `AM1_PendingInputEndsTheWait` (AC-8).
   - **Expected Red:** AC-3 and AC-7 fail on assertions (the second iteration comes at
     5 × `kIdleWait` with the safety resize); AC-8 fails on the clock check. Every other test
     passes (full suite run).
2. **Green:**
   - `own_loop_runner.cpp`: the idle branch becomes a single `waitEvents(kIdleWait)`.
   - `fake_window_system.cpp`: `waitEvents` returns at once, without advancing the clock, when
     input is pending before the hook runs or after it.
   - Doc comments: `OwnLoopRunner::kIdleWait` and the fake's `waitEvents`/`setWaitHook`.
3. **Refactor/Close:** `tools/check.sh`, `asan`; Status → Done; EPIC-003 row back to Done.

**Other users of the old behaviour:** `FrameScheduler.AC6_DrivesTheOwnLoop` closes the window from
the wait hook, so it ends the same way; `examples/intents` runs its own loop, not the runner. The
Red run of the full suite confirms both.

## 11. Definition of Done
- [x] Red phase: all new tests shown failing on assertions (output recorded in the Change Log)
- [x] Green phase: tests unchanged since the Red commit (`git diff <red> HEAD -- ':(glob)**/tests/**'` empty)
- [x] Full test suite passes
- [x] `clang-format` and `clang-tidy` clean; no new `NOLINT`
- [x] Builds with warnings-as-errors (verified locally on macOS arm64: `dev`, `asan`; single-threaded, so no `tsan` run (§6); the other CI targets run on push)
- [x] Sanitizer presets pass
- [x] Every AC ticked below with its proving test
- [x] Public API documented (Doxygen comments on new public declarations)

### AC verification
- [x] AC-1 → `OwnLoopRunner.AC1_FirstIterationDoesNotWait`
- [x] AC-2 → `OwnLoopRunner.AC2_TimedWaitThenIterate`
- [x] AC-3 → `OwnLoopRunner.AC3_EveryIdleWakeIterates`
- [x] AC-4 → `OwnLoopRunner.AC4_ZeroWaitPolls`
- [x] AC-5 → `OwnLoopRunner.AC5_QuitAndErrorEndTheLoop`
- [x] AC-6 → `OwnLoopRunnerDeathTest.AC6_NestedRunDies`
- [x] AC-7 → `OwnLoopRunner.AC7_InputWakesTheIdleLoop`
- [x] AC-8 → `FakeWindowSystem.AM1_PendingInputEndsTheWait`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-07 | Spec created (Draft) | |
| 2026-12-07 | Q1–Q5 resolved as recommended; EPIC-003 table corrected to `coil::platform`; EPIC-003 spec 5 added; Status → Approved | Emilio Pomares |
| 2026-12-08 | Red: 6/6 new tests fail on assertions (`dev`: 390 of 396 pass): AC-1 to AC-5 see no iterations (AC-5 also no returned error); AC-6 "failed to die". | — |
| 2026-12-08 | Green: 396 of 396 pass on `dev` and `asan` (single-threaded, no `tsan`, §6); `tools/check.sh` passes; tests unchanged since the Red commit. Refactor: the idle wait is a `while` loop (`cppcoreguidelines-avoid-do-while`). Close: every AC ticked; Status → Done. | — |
| 2026-12-08 | Amendment 1: every idle wake-up runs an iteration (rule 3); fake rule F1, pending input ends a wait; AC-3 rewritten, AC-7 and AC-8 added; Status → Approved (reopened) | Emilio Pomares |
| 2026-12-08 | Amendment 1 Red: 3/3 new tests fail on assertions (`dev`: 416 of 419 pass): AC-3 and AC-7 iterate at 4 × `kIdleWait` with the safety event; AC-8's clock advances and its hook runs with input pending. Deviation from §10.4 (test authoring, before the Red commit): the safety stop is a close request on every wait from the 5th on, not a resize on the 5th, since a lone stop or a repeated same-size resize left the old runner waiting forever. | — |
| 2026-12-08 | Amendment 1 Green: 419 of 419 pass on `dev` and `asan` (single-threaded, no `tsan`); `tools/check.sh` passes; tests unchanged since the Red commit. Close: AC-3, AC-7, AC-8 ticked; Status → Done. | — |
