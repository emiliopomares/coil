# SPEC-0048: `UiWindow`: a window, its render target and its widget tree, laid out and presented together

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-08 |
| Module(s) | `coil::core` |
| Epic | [EPIC-013](../epics/EPIC-013-ui-host.md) (spec 1) |
| Related ADRs | ADR-0005 (retained tree), ADR-0009 (rendering), ADR-0010 (UI thread), ADR-0004 |
| Depends on | EPIC-008 spec 4 (SPEC-0038 paint), EPIC-006 spec 5 (SPEC-0025 capture), SPEC-0022 (present images), SPEC-0047 (frame scheduler) |

> **Scope Gate checklist**
> - [x] One concern: a `UiWindow` owns a root widget and a render target for one window, asks for a frame when the window's size or scale changes, and renders a frame (layout, paint, submit, present to the window) on request
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (8)
> - [x] Touches 1 module (`core`); no new layering edge (`core` already depends on `platform`, `render`, `tasks`)
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all recommendations accepted, 2026-12-08)

---

## 1. Problem / Motivation
The `boxes` example wires a window, a renderer and a layout tree by hand: query the size and scale,
lay out, paint, submit, present, copy the pixels into the window, and redo it on resize. Every
application would repeat this. EPIC-013 moves it into `core` as `UiWindow`. This spec covers the
binding and the frame; input (spec 2) and widget invalidation (spec 3) build on it.

## 2. Scope
- `UiContext::setFrameScheduler` / `frameScheduler`: the loop's frame scheduler (SPEC-0047), shared
  by everything on the context.
- `UiWindow::create`: adopts a root widget, creates a render target matching the window, asks for
  the first frame.
- `UiWindow::handleWindowEvent`: a resize or scale change of its window asks for a frame.
- `UiWindow::renderFrame`: lay out the root at the window's size, paint the tree, render it,
  present it to the window, and tell the scheduler.
- Destruction releases the render target and the tree.

## 3. Out of Scope
- Input (spec 2) and widget invalidation (spec 3).
- Deciding when to call `renderFrame` (the application's loop body asks `frameDue()`).
- GPU presentation without a CPU copy, VSync (EPIC-003 spec 4), partial repaint.
- Backends whose capture completes later (Q3).
- Several windows sharing one tree; closing the window (the application decides on `CloseRequested`).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/ui_context.hpp (additions)
class UiContext {
public:
    /// The frame scheduler that windows and widgets of this context request frames from, or none
    /// (nullptr). It must outlive its use. Precondition: on the UI thread.
    void setFrameScheduler(platform::FrameScheduler* scheduler);
    [[nodiscard]] platform::FrameScheduler* frameScheduler() const noexcept;
};

// modules/core/include/coil/core/ui_window.hpp
class UiWindow {
public:
    /// Binds `window` to a new render target of `renderer` with the window's size (DIPs) and display
    /// scale, adopts `root`, and requests a frame (rule 1). Errors: those of the window queries
    /// (e.g. NotFound) and of createTarget. Preconditions: on the UI thread; `root` is not null and
    /// belongs to `context`; `context` has a frame scheduler; `windows` and `renderer` outlive the
    /// UiWindow.
    [[nodiscard]] static Expected<std::unique_ptr<UiWindow>> create(
        UiContext& context, platform::WindowSystem& windows, render::RenderBackend& renderer,
        platform::WindowId window, std::unique_ptr<Widget> root);
    /// Destroys the render target (an error is ignored) and the tree. Precondition: UI thread.
    ~UiWindow();
    // not copyable or movable

    [[nodiscard]] platform::WindowId window() const noexcept;
    [[nodiscard]] Widget& root() const noexcept;

    /// A Resized or ScaleChanged event of this window requests a frame; anything else is ignored
    /// (rule 2). Precondition: UI thread.
    void handleWindowEvent(const platform::WindowEvent& event);

    /// Renders and presents one frame (rule 3). Precondition: UI thread.
    [[nodiscard]] Expected<void> renderFrame();
};
```

### 4.2 Behavioral rules
1. `create` queries the window's size and display scale, creates a render target with them, takes
   ownership of `root`, and calls `requestFrame()` on the context's scheduler.
2. `handleWindowEvent` calls `requestFrame()` for a `Resized` or `ScaleChanged` event of its window;
   events of other windows and `CloseRequested` change nothing.
3. `renderFrame`, in order: queries the window's current size and scale; resizes the target if
   either changed; lays out the root at the window's size (`layoutRoot`); paints the tree into a new
   `DrawList` (`paintTree`); submits and presents it; captures the whole target; presents the
   captured image in the window (`presentImage`); calls `frameRendered()` on the scheduler.
4. The first failing step's error is returned and later steps don't run; in particular the frame is
   not marked rendered, so it stays due.
5. If the capture is not complete when `renderFrame` asks for it, `renderFrame` fails with
   `Unavailable` and presents nothing (Q3).
6. Destroying the `UiWindow` destroys its render target and its root widget (and so the tree).
7. *(ADR-0020 decision 5)* With a `DirectPresentation`, `create` makes the target with its
   `createTarget` callback instead of `RenderBackend::createTarget`, and `renderFrame` calls its
   `frameDone` callback after presenting, instead of capturing and calling `presentImage`. Its
   errors are handled as in rule 4. Resizing and destroying the target are unchanged.
8. *(ADR-0020 slice 5)* `setAfterLayout` sets a callback that `renderFrame` calls after laying out
   and before painting, so that the application can size and draw GPU surfaces for the layout
   about to be painted. Its error is handled as in rule 4.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| Unknown window at `create` | The query's error (NotFound); no target is created |
| Window destroyed later | `renderFrame` returns the query's error (rule 4) |
| Context without a scheduler | Precondition violation at `create` |
| Capture still pending | `Unavailable` (rule 5) |
| Minimized window (0 × 0) | Rendered normally (a 0 × 0 target is valid) |

### 4.4 Threading and lifetime
UI thread only (`COIL_EXPECTS(context.isUiThread())`). The `UiWindow` owns the root and the target;
`WindowSystem`, `RenderBackend` and the scheduler are borrowed.

### 4.5 Async behavior
`RenderBackend::capture` returns an `AsyncResult`; this spec consumes it only when already complete
(rule 5, Q3).

### 4.6 Automation and agent exposure
None here; EPIC-014 finds trees through `UiWindow::root()`.

## 5. Acceptance Criteria
Tests use `FakeWindowSystem` (on a `FakeClock`), a `FrameScheduler` (16 ms) set on the context, and
`CaptureBackend`, a test fake of `RenderBackend` that delegates to `RecordingRenderBackend` but whose
captures return an opaque red image of the target's pixel size (or stay pending, when told to). The
window is 200 × 100 at scale 1 unless stated; the root is a `RecordingWidget`.

- **AC-1** — When `create` succeeds, then the target's description is 200 × 100 at scale 1,
  `root()` is the adopted widget, and the scheduler has a frame due (rule 1).
- **AC-2** — `create` for an unknown window fails with `NotFound`, and no target was created
  (rules 1, 4).
- **AC-3** — When `renderFrame` succeeds, then the root's bounds are (0, 0, 200, 100), the target
  received exactly one frame, equal to the root's `paintTree` output, the target was presented once,
  the window's framebuffer is red, and the scheduler has no frame due (rule 3).
- **AC-4** — Given a frame was rendered, when the window is resized to 300 × 150 and the event is
  handled, then a frame is due; after `renderFrame` the target is 300 × 150 and the root's bounds are
  (0, 0, 300, 150); a display-scale change to 2 likewise requests a frame and the next frame resizes
  the target to scale 2 (rules 2, 3).
- **AC-5** — Given a frame was rendered, when a `CloseRequested` of the window and a `Resized` of
  another window are handled, then no frame is due (rule 2).
- **AC-6** — Given captures stay pending, `renderFrame` fails with `Unavailable`, the framebuffer
  stays black, and the frame is still due (rules 4, 5).
- **AC-7** — When the `UiWindow` is destroyed, then its target no longer exists and the context has
  no widgets left (rule 6).
- **AC-8** — `renderFrame` called from another thread dies with "precondition failed" (§4.4).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `UiWindow.AC1_CreateBindsATargetAndRequestsAFrame` | unit | FakeWindowSystem, FakeClock, CaptureBackend, RecordingWidget | |
| AC-2 | `UiWindow.AC2_UnknownWindowFails` | unit | same | |
| AC-3 | `UiWindow.AC3_RenderFrameLaysOutPaintsAndPresents` | unit | same | |
| AC-4 | `UiWindow.AC4_ResizeAndScaleRequestAFrame` | unit | same | |
| AC-5 | `UiWindow.AC5_OtherEventsChangeNothing` | unit | same | |
| AC-6 | `UiWindow.AC6_PendingCaptureIsUnavailable` | unit | same | |
| AC-7 | `UiWindow.AC7_DestroyReleasesTargetAndTree` | unit | same | ASan preset |
| AC-8 | `UiWindowDeathTest.AC8_OffThreadRenderDies` | unit | same | death test |

## 7. Non-Functional Requirements
- One full repaint per frame (no dirty regions yet); the CPU copy through `capture`/`presentImage`
  is the cost of software presentation until a GPU path exists.

## 8. Architectural Impact
- Modules: `core` (`ui_context.hpp/.cpp`, new `ui_window.hpp/.cpp`, tests). Core's tests link
  `coil::render_testing` and `coil::platform_testing` (test-only).
- New public API: `UiContext::setFrameScheduler/frameScheduler`, `UiWindow`.
- New dependencies: none.

## 9. Open Questions
- **Q1 — The scheduler hangs off `UiContext`.** *Recommended:* yes: widgets (spec 3) and windows
  reach it through the context they already know, and one scheduler serves the whole loop
  (SPEC-0047 §3). Alternative: pass it to every `UiWindow` and give widgets a path to their window.
- **Q2 — `create` returns `unique_ptr<UiWindow>`.** *Recommended:* it can fail (window queries,
  target creation), and the window must not move once widgets point back to it in later specs.
- **Q3 — Only immediately-complete captures are presented.** *Recommended:* yes for now: the software
  backend completes captures at once, and presenting a pending capture needs a real `UiDispatcher`
  (only the test `ManualUiDispatcher` exists). A GPU backend will present directly instead. A
  pending capture fails with `Unavailable`.
- **Q4 — The root paints its own background.** *Recommended:* `UiWindow` adds nothing to the frame;
  areas the tree leaves transparent show black (SPEC-0022 composites over black). Alternative: a
  background colour on `UiWindow`.
- **Q5 — `UiWindow` doesn't decide when to render.** *Recommended:* the application's loop body calls
  `renderFrame()` when `frameDue()`; spec 3 shows the full loop in its integration test.

---

## 10. Implementation Plan
**Files**
- `modules/core/include/coil/core/ui_context.hpp`, `src/ui_context.cpp`: forward-declare
  `platform::FrameScheduler`; add `m_frameScheduler` (nullptr) with `setFrameScheduler` (checks the
  UI thread) and `frameScheduler()`.
- New `modules/core/include/coil/core/ui_window.hpp`, `src/ui_window.cpp`; `ui_window.cpp` added to
  core's `SOURCES`.
- New `modules/core/tests/capture_backend.hpp` (test-only): `CaptureBackend`, a `RenderBackend`
  that delegates to a `RecordingRenderBackend`, records every created target id, and returns from
  `capture` an opaque red image of the target's pixel size, or a pending `AsyncResult` (from
  `makeAsync`, promise kept) after `setCapturesPending(true)`. SPEC-0049 and SPEC-0050 reuse it.
- New `modules/core/tests/ui_window_test.cpp`; core's test target adds `coil::render_testing` and
  `coil::platform_testing` to `DEPENDS`.

**`UiWindow` design**
- Constructed only by `create`, through a private passkey constructor so `std::make_unique` works
  without a naked `new`. Members: `UiContext*`, `WindowSystem*`, `RenderBackend*`, `WindowId`,
  `RenderTargetId`, the target's current `RenderTargetDesc`, `std::unique_ptr<Widget> m_root`.
- A free helper `currentDesc(windows, id) -> Expected<RenderTargetDesc>` (size as DIPs, display
  scale), used by `create` and `renderFrame`.
- `create`: `COIL_EXPECTS` the UI thread, `root` not null and in `context`, and a scheduler set;
  query the desc → `createTarget` → construct → `requestFrame()`.
- `renderFrame`, split into private helpers to stay under the complexity limit: `syncTarget()`
  (query, then `resizeTarget` only if the desc changed), `drawFrame()` (`layoutRoot(root, size)`,
  `paintTree` into a fresh `DrawList`, `submit`, `present`), `showCapture()` (`capture`; if not
  `isReady()`, cancel it and return `Unavailable`; otherwise `take()` and `presentImage`); then
  `frameRendered()`. Each step returns its error at once (rule 4).
- Destructor: `destroyTarget`, whose error is discarded as rule 6 and §4.1 specify (a destructor
  can't report it), then `m_root.reset()`.

**Red**: stubs: `create` builds the window without creating a target or requesting a frame;
`handleWindowEvent` does nothing; `renderFrame` returns `Unavailable` without a thread check; the
destructor only resets the root. Expected failures: AC-1–5 and AC-7 on assertions; AC-6 on its
control (a first frame must render with ready captures before captures are made pending); AC-8
because the stub doesn't die. The `UiContext` scheduler accessors are written in full (plumbing).

**Risks**: none for existing behaviour (new API only).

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
- [x] AC-1 → `UiWindow.AC1_CreateBindsATargetAndRequestsAFrame`
- [x] AC-2 → `UiWindow.AC2_UnknownWindowFails`
- [x] AC-3 → `UiWindow.AC3_RenderFrameLaysOutPaintsAndPresents`
- [x] AC-4 → `UiWindow.AC4_ResizeAndScaleRequestAFrame`
- [x] AC-5 → `UiWindow.AC5_OtherEventsChangeNothing`
- [x] AC-6 → `UiWindow.AC6_PendingCaptureIsUnavailable`
- [x] AC-7 → `UiWindow.AC7_DestroyReleasesTargetAndTree`
- [x] AC-8 → `UiWindowDeathTest.AC8_OffThreadRenderDies`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-08 | Spec created (Draft) | |
| 2026-12-08 | Approved, all Open Questions resolved as recommended | Emilio Pomares |
| 2026-12-08 | Implementation Plan approved | Emilio Pomares |
| 2026-12-08 | Red: the 8 new tests fail on assertions against stubs (create makes no target and requests no frame, renderFrame returns Unavailable without a thread check); AC-6 fails on its control frame, AC-8 because the stub doesn't die; 403 other tests pass | — |
| 2026-12-08 | Green: UiWindow implemented as planned; tests unchanged since the Red commit; 411/411 on `dev` and `asan`, all gates pass. Done | — |
| 2026-12-12 | Rule 7: direct presentation (ADR-0020 decision 5, accepted); tests AC9-AC12 | Emilio Pomares (ADR-0020) |
| 2026-12-12 | Rule 8: the after-layout callback (ADR-0020 slice 5); test AC13 | Emilio Pomares (ADR-0020) |
| 2026-12-18 | Rule 9 (roadmap step 5.8): widgets that ask for a popup window (`Widget::requestPopupWindow`) get one from their UiWindow, which paints that part of the tree there and passes its input on (`IntentRouter::setOverlays`); without popups, or with direct presentation, they paint with the rest | |
