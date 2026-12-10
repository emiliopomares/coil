# SPEC-0050: Invalidation: widgets ask for a repaint, frames coalesce, and an idle UI renders nothing

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-08 |
| Module(s) | `coil::core` |
| Epic | [EPIC-013](../epics/EPIC-013-ui-host.md) (spec 3) |
| Related ADRs | ADR-0005, ADR-0010 |
| Depends on | SPEC-0048 (`UiWindow`, `UiContext::frameScheduler`), SPEC-0049 (input), SPEC-0047 (scheduler), SPEC-0046 (runner) |

> **Scope Gate checklist**
> - [x] One concern: `Widget::invalidate()` (called by widgets whose appearance changed, and automatically on tree changes) requests a frame from the context's scheduler, so frames happen only when something changed
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (5)
> - [x] Touches 1 module (`core`); no new dependency
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all recommendations accepted, 2026-12-08)

---

## 1. Problem / Motivation
A widget that changes how it looks (a hover highlight, a counter's text) must get repainted, and
nothing else should be: EPIC-003's idle mode needs frames only when something changed. This spec
gives widgets `invalidate()`, makes tree changes invalidate on their own, and proves the
whole loop end to end: input → widget state → invalidate → one frame → idle.

## 2. Scope
- `Widget::invalidate()`: requests a frame from the context's scheduler, if it has one.
- Automatic invalidation on `addChild`/`insertChild` and `removeChild`/`takeChild`.
- An integration test of `OwnLoopRunner` + `FrameScheduler` + `UiWindow` with a loop body written
  in the test, as an application would.

## 3. Out of Scope
- Dirty regions or per-window invalidation (every frame repaints every window of the loop).
- Layout-only invalidation (every frame lays out and paints).
- A reusable "UI loop body" class (the example in EPIC-016 spec 6 writes its own; Q4).
- Automatic invalidation on `setModifiers` (Q2): it is a non-virtual `layout::LayoutElement` method;
  whoever changes modifiers after construction calls `invalidate()`.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/widget.hpp (addition)
class Widget {
public:
    /// Asks for this widget to be repainted: requests a frame from the context's frame scheduler,
    /// if it has one (rule 1). Precondition: on the UI thread.
    void invalidate();
};
```

### 4.2 Behavioral rules
1. `invalidate()` calls `requestFrame()` on `context().frameScheduler()` when it is set, and does
   nothing otherwise.
2. `addChild`/`insertChild`, `removeChild` and `takeChild` (on the parent) invalidate.
3. Invalidations before the next rendered frame coalesce into one frame (SPEC-0047 rule 2).

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| Context without a scheduler (headless trees, unit tests) | `invalidate()` does nothing |
| Invalidate from `onIntent` | A frame is requested; rendered when due |
| `invalidate()` off the UI thread | Precondition violation |

### 4.4 Threading and lifetime
UI thread only.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
None.

## 5. Acceptance Criteria
Unit tests use a `UiContext` with a `FrameScheduler` on a `FakeClock`, after a rendered frame so
nothing is due. AC-5 uses the SPEC-0048 fixture with an `OwnLoopRunner`.

- **AC-1** — When a widget calls `invalidate()` three times, then exactly one frame is due; after
  `frameRendered()`, none (rules 1, 3).
- **AC-2** — Given a context with no scheduler, `invalidate()` is harmless (control: with the
  scheduler set, it makes a frame due) (rule 1).
- **AC-3** — Adding a child, inserting a child, and removing a child each make a frame due (each
  checked after a `frameRendered()`) (rule 2).
- **AC-4** — `takeChild` makes a frame due (rule 2).
- **AC-5** — Given a window whose root holds a `Toggle` test widget (it flips its colour and calls
  `invalidate()` when it receives a `PointerDown`), and a loop body that hands window events and raw
  input to the `UiWindow`, renders when `frameDue()`, and returns `waitBudget()`, when the wait hook
  first delivers a press on the toggle and then a close request, then exactly two frames render (the
  first frame, and the one after the press, whose submitted `DrawList` has the toggle's new colour),
  and the loop then waits idle until the close (rules 1–3 with SPEC-0046–0049).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `Invalidation.AC1_InvalidationsCoalesce` | unit | FakeClock | |
| AC-2 | `Invalidation.AC2_NoSchedulerIsHarmless` | unit | FakeClock | |
| AC-3 | `Invalidation.AC3_TreeChangesInvalidate` | unit | FakeClock | |
| AC-4 | `Invalidation.AC4_TakeChildInvalidates` | unit | FakeClock | |
| AC-5 | `Invalidation.AC5_IdleLoopRendersOnlyOnChange` | integration (unit-level, fakes only) | FakeWindowSystem, FakeClock, CaptureBackend, OwnLoopRunner | |

## 7. Non-Functional Requirements
- `invalidate()` is O(1).

## 8. Architectural Impact
- Modules: `core` (`widget.hpp/.cpp`, tests).
- New public API: `Widget::invalidate`.
- Existing behaviour: tree changes now also request a frame when the context has a
  scheduler. No existing test sets one, so none is affected.

## 9. Open Questions
- **Q1 — Invalidation is a frame request, nothing finer.** *Recommended:* yes: every frame lays out
  and repaints everything (fine for Milestone 2); dirty regions and layout-only passes come with
  editor scale (EPIC-015) if profiling asks for them.
- **Q2 — Tree changes invalidate automatically**, appearance changes don't (widgets call
  `invalidate()` themselves). *Recommended:* the tree knows when it changed; only a widget knows
  when its look changed. `setModifiers` is left out: it belongs to `layout::LayoutElement` and is
  not virtual, so hooking it means changing `layout` (or hiding the method in `Widget`, which calls
  through a `LayoutElement&` would bypass). Modifiers are normally set at construction; a later
  change calls `invalidate()`.
- **Q3 — `setFocusable`, `setAutomationId` don't invalidate.** *Recommended:* they don't change pixels;
  a widget that draws focus does so on `FocusGained`/`FocusLost` and invalidates then.
- **Q4 — No reusable loop-body class yet.** *Recommended:* AC-5's loop body is ~15 lines; EPIC-016
  spec 6's example will be the second user, and the shape for a shared helper (in `core` or `app`)
  is decided then.

---

## 10. Implementation Plan
**Files**
- `modules/core/include/coil/core/widget.hpp`, `src/widget.cpp`: `invalidate()`
  (`COIL_EXPECTS` the UI thread; `requestFrame()` on `context().frameScheduler()` if set), called
  at the end of `insertOwned` (so `addChild`/`insertChild`), `removeChild` and `takeChild`.
- New `modules/core/tests/invalidation_test.cpp`: AC-1–4 on a `UiContext` + `FrameScheduler` +
  `FakeClock`; AC-5 with `FakeWindowSystem`, `CaptureBackend` (SPEC-0048), `OwnLoopRunner`, a
  `Toggle` test widget and an `AppDelegate` loop body written in the test.

**Notes**
- The widget destructor tears down its children directly, not through `removeChild`, so destroying
  a tree doesn't invalidate (and doesn't touch a scheduler that may already be gone).
- AC-5's loop body: on `CloseRequested`, quit; pass every window event to
  `UiWindow::handleWindowEvent`; pass every `pollInput()` event to `handleInput`; if `frameDue()`,
  `renderFrame()`; return `waitBudget()`. The wait hook injects the press on its first call and
  requests the close on a later one, with a cap that ends a broken loop.

**Red**: `invalidate()` is an empty stub and the tree functions don't call it. Expected failures:
AC-1, AC-3, AC-4 on assertions; AC-2 on its control; AC-5 because only the first frame renders.

**Risks**: existing tree tests use contexts without a scheduler, so they're unaffected; the Red
run of the full suite confirms it.

## 11. Definition of Done
- [x] ~~Red phase~~: replaced by a mutation check under the Track A workflow (see Change Log)
- [x] ~~Green phase (frozen tests)~~: not applicable under Track A
- [x] Full test suite passes
- [x] `clang-format` and `clang-tidy` clean; no new `NOLINT`
- [x] Builds with warnings-as-errors (verified locally on macOS arm64: `dev`, `asan`; single-threaded, so no `tsan` run (§6); the other CI targets run on push)
- [x] Sanitizer presets pass
- [x] Every AC ticked below with its proving test
- [x] Public API documented (Doxygen comments on new public declarations)

### AC verification
- [x] AC-1 → `Invalidation.AC1_InvalidationsCoalesce`
- [x] AC-2 → `Invalidation.AC2_NoSchedulerIsHarmless`
- [x] AC-3 → `Invalidation.AC3_TreeChangesInvalidate`
- [x] AC-4 → `Invalidation.AC4_TakeChildInvalidates`
- [x] AC-5 → `Invalidation.AC5_IdleLoopRendersOnlyOnChange`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-08 | Spec created (Draft) | |
| 2026-12-08 | Approved, all Open Questions resolved as recommended | Emilio Pomares |
| 2026-12-08 | Implementation Plan approved | Emilio Pomares |
| 2026-12-10 | Implemented under the new Track A workflow (CLAUDE.md, 2026-12-09): code and tests together, no separate Red commit. Mutation check instead: with `invalidate()` doing nothing, all 5 new tests fail. 424 of 424 pass on `dev` and `asan` (single-threaded, no `tsan`); `tools/check.sh` passes. Every AC ticked; Status → Done. | — |
