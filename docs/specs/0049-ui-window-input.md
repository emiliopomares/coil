# SPEC-0049: `UiWindow` input: the window's raw input becomes intents routed into its tree

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-08 |
| Module(s) | `coil::core` |
| Epic | [EPIC-013](../epics/EPIC-013-ui-host.md) (spec 2) |
| Related ADRs | ADR-0007 (device-agnostic input), ADR-0010 |
| Depends on | SPEC-0048 (`UiWindow`), EPIC-007 spec 3 (`InputMapper`), EPIC-016 specs 2–5 (SPEC-0041–0044 routing, capture, hover, focus) |

> **Scope Gate checklist**
> - [x] One concern: `UiWindow::handleInput` maps a raw input event of its window to intents (its `InputMapper`) and routes each into its tree (its `IntentRouter`)
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (6)
> - [x] Touches 1 module (`core`); no new dependency
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all recommendations accepted, 2026-12-08)

---

## 1. Problem / Motivation
Widgets can already handle routed intents (EPIC-016), and raw input can already be mapped to intents
(EPIC-007), but nothing connects a window's input to its tree. `UiWindow` owns both pieces for its
window: a mapper with the default bindings and a router rooted at its root widget.

## 2. Scope
- `UiWindow` owns an `InputMapper` (default bindings) and an `IntentRouter` on its root.
- `UiWindow::handleInput(RawInputEvent)`: events of its window are mapped and each resulting intent
  is routed, in order.
- `UiWindow::inputMapper()` and `UiWindow::router()`: access to change bindings and to focus API.

## 3. Out of Scope
- Polling the `InputSource` (the loop body passes each event in).
- Repainting in response to input (widgets invalidate, spec 3).
- Hit testing before the first frame is laid out: nothing is hit until `renderFrame` has laid out the
  tree (positions arrive in DIPs from the window's top-left, which is the root's origin).
- Text editing, IME, gamepad specifics.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/ui_window.hpp (additions)
class UiWindow {
public:
    /// Maps `event` (if it belongs to this window) and routes each resulting intent into the tree,
    /// in order (rules 1–2). Precondition: UI thread.
    void handleInput(const platform::RawInputEvent& event);
    /// The window's input mapper (default bindings at creation), e.g. to change bindings.
    [[nodiscard]] InputMapper& inputMapper() noexcept;
    /// The window's router: focus, captors (SPEC-0042, SPEC-0044).
    [[nodiscard]] IntentRouter& router() noexcept;
};
```

### 4.2 Behavioral rules
1. A raw event whose window is not this `UiWindow`'s window is ignored.
2. Otherwise the event is mapped with the window's `InputMapper` and every resulting intent is
   passed to the window's `IntentRouter`, in the mapper's order. Replies are not reported (the
   router's state, such as focus, is observable through `router()`).
3. The router's root is the `UiWindow`'s root; positions are passed through unchanged (DIPs from the
   window's top-left, the root's origin after layout).
4. The mapper starts with `Bindings::defaults()`; changing its bindings affects later events only.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| Event of another window | Ignored (rule 1) |
| Event that maps to no intent | Nothing routed |
| Input before the first `renderFrame` | Routed, but pointer intents hit nothing (tree not laid out) |

### 4.4 Threading and lifetime
UI thread only. The mapper and router live as long as the `UiWindow`.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
EPIC-014's virtual input device will feed this same path.

## 5. Acceptance Criteria
Same fixture as SPEC-0048 (window 200 × 100, a frame rendered so the tree is laid out). The root R
is a `RecordingWidget` with children made by `addRecordingChild`: A centred 100 × 50 (focusable)
and B at the top-left 20 × 20 (focusable); hover intents are ignored by the recorders unless stated.

- **AC-1** — When a raw `PointerPressed` (primary) at (100, 50) of the window is handled, then A
  receives a `PointerDown` with target A (rules 2, 3).
- **AC-2** — When a raw `PointerMoved` to (100, 50) is handled with recorders that log hover, then
  the log is enter R, enter A, then the move (rule 2, SPEC-0043 through the window's router).
- **AC-3** — When raw `KeyPressed Tab` is handled twice, then `router().focused()` is A then B, and a
  `KeyPressed Enter` then delivers `Activate` to B (rules 2, 4).
- **AC-4** — When a raw `TextEntered "hi"` is handled with A focused, then A receives `TextInput`
  "hi" (rule 2).
- **AC-5** — When the same press is handled for another window id, then nothing is logged (rule 1).
- **AC-6** — Given the mapper's bindings are replaced with an empty set, when `KeyPressed Tab` is
  handled, then focus doesn't move; with the defaults restored, it does (rule 4).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `UiWindowInput.AC1_PressReachesTheHitWidget` | unit | FakeWindowSystem, CaptureBackend, RecordingWidget | |
| AC-2 | `UiWindowInput.AC2_MovesProduceHover` | unit | same | |
| AC-3 | `UiWindowInput.AC3_TabMovesFocusAndEnterActivates` | unit | same | |
| AC-4 | `UiWindowInput.AC4_TextReachesTheFocusedWidget` | unit | same | |
| AC-5 | `UiWindowInput.AC5_OtherWindowsAreIgnored` | unit | same | |
| AC-6 | `UiWindowInput.AC6_BindingsCanBeReplaced` | unit | same | |

## 7. Non-Functional Requirements
- No allocation beyond what the mapper and router already do.

## 8. Architectural Impact
- Modules: `core` (`ui_window.hpp/.cpp`, tests).
- New public API: `UiWindow::handleInput`, `inputMapper`, `router`.
- New dependencies: none.

## 9. Open Questions
- **Q1 — The loop body pushes events in** (`handleInput(event)`), rather than `UiWindow` polling the
  `InputSource`. *Recommended:* push: the loop body already polls once for all windows, and tests
  feed events directly.
- **Q2 — One mapper per window.** *Recommended:* yes, owned by the `UiWindow`, so windows can have
  different bindings (e.g. a game viewport); an app-wide binding set can be copied into each.
- **Q3 — Replies aren't returned.** *Recommended:* `handleInput` returns nothing; unhandled intents
  are dropped for now. Application shortcuts for unhandled keys belong to command bindings
  (EPIC-009); if they need the replies later, `handleInput` can start returning them.
- **Q4 — `router()` is public.** *Recommended:* yes: applications set initial focus and tests observe
  it; EPIC-014 also needs it.

---

## 10. Implementation Plan
**Files**
- `modules/core/include/coil/core/ui_window.hpp`, `src/ui_window.cpp`: members
  `InputMapper m_mapper` (default bindings) and `IntentRouter m_router`, built in the constructor
  after `m_root` (`IntentRouter{context, m_root->handle()}`; it is neither copyable nor movable,
  which `UiWindow` already isn't).
- New `modules/core/tests/ui_window_input_test.cpp`, using `capture_backend.hpp` from SPEC-0048.

**Design**
- `handleInput`: `COIL_EXPECTS` the UI thread; read the event's window with `std::visit` (every
  `RawInputEvent` alternative has a `window` field); return if it isn't this window; otherwise
  route each intent of `m_mapper.map(event)` in order. `route`'s `Reply` is discarded on purpose
  (rule 2, Q3), with a comment saying so.
- `inputMapper()` and `router()` return the members.

**Red**: `handleInput` is a stub that does nothing; `inputMapper()`/`router()` are written in full
(plumbing). Expected failures: AC-1–4 on assertions; AC-5 on its control (the same press for this
window must log); AC-6 on its control (with the default bindings, Tab must move focus).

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
- [x] AC-1 → `UiWindowInput.AC1_PressReachesTheHitWidget`
- [x] AC-2 → `UiWindowInput.AC2_MovesProduceHover`
- [x] AC-3 → `UiWindowInput.AC3_TabMovesFocusAndEnterActivates`
- [x] AC-4 → `UiWindowInput.AC4_TextReachesTheFocusedWidget`
- [x] AC-5 → `UiWindowInput.AC5_OtherWindowsAreIgnored`
- [x] AC-6 → `UiWindowInput.AC6_BindingsCanBeReplaced`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-08 | Spec created (Draft) | |
| 2026-12-08 | Approved, all Open Questions resolved as recommended | Emilio Pomares |
| 2026-12-08 | Implementation Plan approved | Emilio Pomares |
| 2026-12-08 | Red: the 6 new tests fail on assertions against a `handleInput` stub that routes nothing; AC-5 and AC-6 fail on their controls; 411 other tests pass | — |
| 2026-12-08 | Test fix: the AC-3 harness made A and B handle every intent, so A swallowed the second Tab's Navigate and focus could not move (SPEC-0044 moves focus only when Navigate is unhandled). The recorders now also ignore Navigate; no assertion or AC changed. Shown failing again against the stub (6 tests fail on assertions) | Emilio Pomares |
| 2026-12-08 | Green: `handleInput` implemented as planned; tests unchanged since the test-fix commit; 417/417 on `dev` and `asan`, all gates pass. Done | — |
| 2026-12-17 | After input and after each frame, UiWindow tells the window system where the focused widget's text input area is (`Widget::textInputArea`), and drops a composition when focus leaves a widget that takes text (roadmap step 5.5) | |
