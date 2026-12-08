# SPEC-0047: Frame scheduler: frames only when requested, paced, and continuous while something animates

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-07 |
| Module(s) | `coil::platform` |
| Epic | [EPIC-003](../epics/EPIC-003-app-main-loop.md) (spec 2) |
| Related ADRs | ADR-0010 (UI thread), ADR-0004 |
| Depends on | SPEC-0046 (`IterationResult`, `OwnLoopRunner`), EPIC-002 (`Clock`) |

> **Scope Gate checklist**
> - [x] One concern: decide when the next frame is due and how long the loop may sleep, from one-shot frame requests and continuous-mode requests, paced to a frame interval
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (7)
> - [x] Touches 1 module (`platform`); no new dependency or layering edge
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: Q1–Q4 resolved as recommended)

---

## 1. Problem / Motivation
EPIC-003 wants a loop that uses no CPU while nothing changes (idle, "B") and renders every frame
while something animates (continuous, "E"). Something must remember whether a frame was asked for,
whether anything wants continuous frames, when the last frame was drawn, and turn that into "render
now?" and "how long may the loop sleep?". That is the frame scheduler. `UiWindow` (EPIC-013) will
request frames through it when widgets invalidate; animations and 3D viewports hold continuous
requests. Until VSync pacing (spec 4), frames are paced by a fixed interval on the injected `Clock`.

## 2. Scope
- `FrameScheduler`: `requestFrame()`, `requestContinuous()` (a move-only token), `frameDue()`,
  `frameRendered()`, `waitBudget()`.
- Pacing: at most one frame per interval, measured from the last rendered frame.
- `ContinuousFrames`: the token; continuous mode lasts while at least one token is alive.

## 3. Out of Scope
- VSync pacing (spec 4): the interval is fixed and given at construction.
- Per-window scheduling (one scheduler serves the loop; `UiWindow` shares it).
- Rendering, invalidation regions, and who calls `requestFrame` (EPIC-013 spec 3).
- Waking from other threads (SPEC-0046 Q5).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/platform/include/coil/platform/frame_scheduler.hpp
namespace coil::platform {

class FrameScheduler;

/// Keeps its FrameScheduler in continuous mode while alive (rule 4). Move-only; a moved-from token
/// keeps nothing. Must not outlive its scheduler.
class ContinuousFrames {
public:
    ContinuousFrames(ContinuousFrames&& other) noexcept;
    ContinuousFrames& operator=(ContinuousFrames&& other) noexcept;
    ~ContinuousFrames();
    // copy deleted
};

/// Decides when frames are due and how long the loop may wait (SPEC-0047). Not copyable or movable.
class FrameScheduler {
public:
    /// Paces frames at most once per `frameInterval`. Preconditions: `frameInterval` > 0; `clock`
    /// outlives the scheduler.
    FrameScheduler(const Clock& clock, Clock::Duration frameInterval);
    /// Precondition: no ContinuousFrames token is alive.
    ~FrameScheduler();

    /// Asks for one frame (rule 2). Requests before the frame is rendered coalesce.
    void requestFrame();
    /// Continuous mode until the token is destroyed (rule 4).
    [[nodiscard]] ContinuousFrames requestContinuous();
    [[nodiscard]] bool isContinuous() const noexcept;

    /// Whether a frame should be rendered now (rules 2–4).
    [[nodiscard]] bool frameDue() const;
    /// Records that a frame was rendered now; clears the one-shot request (rule 5).
    void frameRendered();
    /// How long the loop may wait: nothing when no frame is wanted, zero when one is due, otherwise
    /// the time until the next frame may be rendered (rule 6). Fits IterationResult::wait.
    [[nodiscard]] std::optional<Clock::Duration> waitBudget() const;
};

} // namespace coil::platform
```

### 4.2 Behavioral rules
1. A frame is **wanted** when a one-shot request is pending or at least one `ContinuousFrames` token
   is alive. A frame **may render** at time *t* if no frame has been rendered yet, or *t* ≥ last
   rendered + interval.
2. `requestFrame()` sets the one-shot request; several requests before `frameRendered()` are one.
3. `frameDue()` is true exactly when a frame is wanted and may render now.
4. `requestContinuous()` returns a token; while any token is alive the scheduler is continuous and
   a frame is wanted at every opportunity. Moving a token moves the request; destroying the last
   live token ends continuous mode.
5. `frameRendered()` records the current time as the last rendered frame and clears the one-shot
   request (it may be called when no frame was due; the time is still recorded).
6. `waitBudget()` is: nothing when no frame is wanted; otherwise the time until a frame may render,
   which is zero when it may render now.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| `frameInterval` ≤ 0 | Precondition violation |
| Scheduler destroyed while a token lives | Precondition violation |
| `requestFrame()` right after a frame | Due one interval after that frame, not before (rule 1, Q2) |
| Token moved into another token that already holds a request | The old request is released (counted once each) |

### 4.4 Threading and lifetime
UI thread only (no checks: `platform` has no UI-thread notion; callers in `core` are checked).
Tokens refer to their scheduler, which must outlive them.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable.

## 5. Acceptance Criteria
Tests use a `FakeClock` and an interval of 16 ms.

- **AC-1** — A new scheduler is not due, not continuous, and its `waitBudget()` is nothing (rules 1,
  3, 6).
- **AC-2** — After `requestFrame()` twice, it is due with budget 0; after `frameRendered()`, it is
  not due and the budget is nothing (rules 2, 3, 5, 6).
- **AC-3** — Given a frame rendered at t = 0, when `requestFrame()` at t = 5 ms, then it is not due
  and the budget is 11 ms; at t = 16 ms it is due (rule 1).
- **AC-4** — Given a token is held, then it is continuous and due at t = 0; after `frameRendered()`
  at 0 the budget is 16 ms; at 16 ms it is due again; after the token is destroyed and a frame is
  rendered, the budget is nothing (rule 4).
- **AC-5** — Given two tokens, continuous mode lasts until both are destroyed; a token moved into a
  new one keeps continuous mode alive after the moved-from one is destroyed (rule 4).
- **AC-6** — Given an `OwnLoopRunner` on a `FakeWindowSystem` sharing the `FakeClock`, and a delegate
  that holds a token for its first 4 frames, renders when `frameDue()`, and returns `waitBudget()` as
  its wait, then frames render at t = 0, 16, 32 and 48 ms, after which the runner waits idle (in
  `kIdleWait` slices) until the wait hook queues a close request, and the delegate quits (rules 1–6
  with SPEC-0046).
- **AC-7** — Constructing with an interval of 0, and destroying a scheduler while a token lives, both
  die with "precondition failed" (§4.3).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `FrameScheduler.AC1_IdleByDefault` | unit | FakeClock | |
| AC-2 | `FrameScheduler.AC2_RequestsCoalesceIntoOneFrame` | unit | FakeClock | |
| AC-3 | `FrameScheduler.AC3_FramesArePaced` | unit | FakeClock | |
| AC-4 | `FrameScheduler.AC4_ContinuousWhileTokenLives` | unit | FakeClock | |
| AC-5 | `FrameScheduler.AC5_TokensCountAndMove` | unit | FakeClock | |
| AC-6 | `FrameScheduler.AC6_DrivesTheOwnLoop` | unit | FakeWindowSystem, FakeClock | |
| AC-7 | `FrameSchedulerDeathTest.AC7_Preconditions` | unit | FakeClock | death test |

## 7. Non-Functional Requirements
- All operations O(1); no allocation.

## 8. Architectural Impact
- Modules: `platform` only (`frame_scheduler.hpp`, `frame_scheduler.cpp`, tests).
- New public API: `FrameScheduler`, `ContinuousFrames`.
- New dependencies: none.

## 9. Open Questions
Resolved 2026-12-07: all as recommended.
- **Q1 — In `platform`, next to the runner.** *Recommended:* yes, for the reasons in SPEC-0046 Q1:
  it needs only `Clock`, `core`'s `UiWindow` must use it, and it pairs with `IterationResult::wait`.
- **Q2 — One-shot requests are paced too.** *Recommended:* yes: a frame is never drawn sooner than one
  interval after the previous one, so a 1000 Hz mouse moving over hover-sensitive widgets costs at
  most one frame per interval, not one per event. Alternative: one-shot frames render immediately,
  which is lower latency but unbounded.
- **Q3 — Continuous mode by token, not by a flag.** *Recommended:* an RAII token per requester (an
  animation, a 3D viewport): independent requesters can't switch each other off, and a destroyed
  requester can't leave the loop spinning. Alternative: `setContinuous(bool)`, which needs the
  callers to coordinate.
- **Q4 — The interval is a constructor parameter.** *Recommended:* yes, required (no hidden 60 Hz
  default); spec 4 replaces interval pacing with VSync when a render backend can report it.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0047): …`, after SPEC-0046 is Green, since AC-6 drives `OwnLoopRunner`):
   - **Stubs:** `frame_scheduler.hpp` complete (§4.1); `src/frame_scheduler.cpp`: the constructor
     stores clock and interval; `ContinuousFrames` move/destructor written in full (bookkeeping the
     tests stand on: the scheduler's live-token count); the stubs are `requestFrame` (no-op),
     `isContinuous` (false), `frameDue` (false), `frameRendered` (no-op), `waitBudget` (nothing),
     and no preconditions checked.
   - **Tests:** `modules/platform/tests/frame_scheduler_test.cpp` (AC-1 to AC-7). AC-1 passes against
     the stub by design (it is the idle default), so it starts with a control: after
     `requestFrame()`, the scheduler must be due; then a fresh scheduler is checked.
   - **Expected Red:** all 7 fail on assertions (AC-1 on its control; AC-6 renders no frame; AC-7
     "failed to die").
2. **Green:** `frame_scheduler.cpp`: members `m_requested`, `m_lastFrame`
   (`std::optional<TimePoint>`), `m_tokens` (count). `mayRenderAt(now)` = no last frame, or
   now − last ≥ interval; `frameDue` = wanted && mayRender; `waitBudget` = wanted ? max(0,
   last + interval − now) : nothing; `frameRendered` records `now()` and clears `m_requested`.
   Token: holds the scheduler pointer (null when moved from); constructor increments, destructor and
   move-assign decrement. `COIL_EXPECTS` on interval > 0 and on `m_tokens == 0` in the destructor.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan` (single-threaded: no `tsan`, §6).

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/platform/include/coil/platform/frame_scheduler.hpp` | create | `FrameScheduler`, `ContinuousFrames` |
| `modules/platform/src/frame_scheduler.cpp` | create | Implementation |
| `modules/platform/CMakeLists.txt` | modify | New source |
| `modules/platform/tests/frame_scheduler_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-7 |
| `docs/epics/EPIC-003-app-main-loop.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **AC-1 passes against a stub**: hence its control (above).
- **Token bookkeeping written in full in Red** is needed so AC-5 and AC-7 fail on behaviour, not on
  a crash; continuous-mode *behaviour* (`isContinuous`, `frameDue`) stays stubbed.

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
- [x] AC-1 → `FrameScheduler.AC1_IdleByDefault`
- [x] AC-2 → `FrameScheduler.AC2_RequestsCoalesceIntoOneFrame`
- [x] AC-3 → `FrameScheduler.AC3_FramesArePaced`
- [x] AC-4 → `FrameScheduler.AC4_ContinuousWhileTokenLives`
- [x] AC-5 → `FrameScheduler.AC5_TokensCountAndMove`
- [x] AC-6 → `FrameScheduler.AC6_DrivesTheOwnLoop`
- [x] AC-7 → `FrameSchedulerDeathTest.AC7_Preconditions`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-07 | Spec created (Draft) | |
| 2026-12-07 | Q1–Q4 resolved as recommended; Status → Approved | Emilio Pomares |
| 2026-12-08 | Red: 7/7 new tests fail on assertions (`dev`: 396 of 403 pass): AC-1 on its control; AC-2 to AC-5 never due / never continuous / no budget; AC-6 renders no frame (its wait-hook cap ends the loop); AC-7 "failed to die" twice. | — |
| 2026-12-08 | Green: 403 of 403 pass on `dev` and `asan` (single-threaded, no `tsan`, §6); `tools/check.sh` passes; tests unchanged since the Red commit. `frameDue()` is defined as `waitBudget() == 0`, so the two never disagree. Close: every AC ticked; Status → Done. | — |
