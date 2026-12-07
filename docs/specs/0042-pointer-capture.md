# SPEC-0042: Pointer capture: a drag keeps reaching the widget that captured the pointer

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-07 |
| Module(s) | `coil::core` |
| Epic | [EPIC-016](../epics/EPIC-016-widget-input-routing.md) (spec 3) |
| Related ADRs | ADR-0007 (pointer capture is supported), ADR-0005 (handles), ADR-0010 (UI thread) |
| Depends on | SPEC-0041 (routing, `Reply`) |

> **Scope Gate checklist**
> - [x] One concern: a widget can capture a pointer so that pointer's intents go to it, wherever the pointer is, until the capture ends
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (7)
> - [x] Touches 1 module (`core`); no new dependency
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: Q1–Q6 resolved as recommended)

---

## 1. Problem / Motivation
Dragging a slider's thumb, a scrollbar or a node in a node editor must keep working when the
pointer leaves the widget: the widget that started the drag must see every move and the final
release, wherever they happen. Hit testing alone (SPEC-0041) would send them to whatever is under
the pointer. ADR-0007 provides pointer capture for this. A widget asks for it in its `Reply`; the
router then sends that pointer's intents to it until the button goes up, the widget releases it, or
the widget is destroyed.

## 2. Scope
- `Reply::capturePointer()` and `Reply::releasePointer()`: requests carried by a handled reply.
- `IntentRouter`: per-pointer capture state; captured pointer intents skip hit testing and go to the
  captor, then bubble from it as usual.
- Automatic release on `PointerUp` of the captured pointer, and when the captor is destroyed.
- `IntentRouter::captor(PointerId)`: who holds a pointer, for tests and for hover (spec 4).

## 3. Out of Scope
- Hover changes caused by capture (`PointerLeave` while captured): spec 4.
- Drag intents (`DragBegin/Update/End`), drag thresholds, drag and drop between widgets.
- Releasing capture from outside a handler (for example on window focus loss): the window host
  (EPIC-013) can add it when it needs it.
- Keyboard focus (spec 5).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/routing.hpp (changes)
namespace coil::core {

/// What a reply asks of the pointer that produced its intent (SPEC-0042).
enum class CaptureRequest : std::uint8_t { None, Capture, Release };

class Reply {
public:
    // ... handled(), unhandled(), isHandled() (SPEC-0041) ...

    /// This reply, also asking the router to capture the intent's pointer for the widget that
    /// returns it (rule 2). Replaces any earlier request on the reply.
    [[nodiscard]] constexpr Reply capturePointer() const noexcept;
    /// This reply, also asking the router to end the capture of the intent's pointer (rule 4).
    /// Replaces any earlier request on the reply.
    [[nodiscard]] constexpr Reply releasePointer() const noexcept;
    [[nodiscard]] constexpr CaptureRequest captureRequest() const noexcept;
};

class IntentRouter {
public:
    // ... SPEC-0041 members ...

    /// The widget that has captured `pointer`, or the null handle (rules 2–6). A handle whose
    /// widget has been destroyed is reported as null. Precondition: on the UI thread.
    [[nodiscard]] WidgetHandle captor(platform::PointerId pointer) const;
};

} // namespace coil::core
```

### 4.2 Behavioral rules
1. **Pointer intents** here are `PointerMove`, `PointerDown` and `PointerUp`, which carry a
   `PointerId`. `Scroll` carries none: it is never captured and capture requests on it are ignored.
2. When the reply that stops a pointer intent (the handled one, SPEC-0041 rule 4) carries
   `Capture`, the router MUST record the widget that returned it as the **captor** of that intent's
   pointer, replacing any previous captor of that pointer. Requests on unhandled replies are
   ignored: the router never stops on them.
3. While a pointer has a living captor, each pointer intent for that pointer MUST skip hit testing:
   its route is the captor followed by its ancestors up to the root, with `target()` the captor,
   delivered and stopped as in SPEC-0041 rules 4–5. Intents of other pointers, and `Scroll`, are
   routed by hit testing as before.
4. When the reply that stops an intent for a captured pointer carries `Release`, the capture of that
   pointer MUST end after the delivery.
5. After a `PointerUp` for a captured pointer has been delivered, its capture MUST end, unless the
   reply that stopped it carries `Capture` (rule 2 applies and capture continues).
6. If the captor has been destroyed, the capture has ended: `captor()` reports null and the next
   intent of that pointer is routed by hit testing.
7. Captures of different pointers are independent.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| `capturePointer()` on an unhandled reply | Ignored (rule 2) |
| `capturePointer()` in reply to `Scroll` | Ignored (rule 1) |
| `releasePointer()` for a pointer that isn't captured | Ignored |
| Captor destroyed during or between intents | Capture ends (rule 6) |
| Captured pointer moves outside the root | Still delivered to the captor (rule 3) |
| Root destroyed | `route` is unhandled (SPEC-0041 rule 7); captures end with their captors |

### 4.4 Threading and lifetime
UI thread only. Captors are held as handles, so a destroyed captor can never be reached.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable. Automation's virtual pointer (EPIC-014) captures like any other.

## 5. Acceptance Criteria
`Recorder` widgets log `(name, intent type, target)` and answer with a configured reply, which may
be a different reply per intent type. P1 and P2 are two pointer ids. Trees are laid out at
200 × 100.

- **AC-1** — Given R ⊃ C (C centred 40 × 20), where C answers `PointerDown` with
  `handled().capturePointer()`, when P1 goes down over C, then `captor(P1)` is C; and when P1 then
  moves to (5, 5) and to (500, 500), C receives both moves with target C, and R receives nothing
  (rules 2, 3).
- **AC-2** — Given R ⊃ P ⊃ C, plus a sibling S of P under (5, 5), where C captures P1 on
  `PointerDown` and answers moves unhandled, and P handles moves, when P1 moves to (5, 5) after the
  capture, then the log is C then P, both with target C, and S receives nothing (rule 3).
- **AC-3** — Given C has captured P1, when P1 goes up at (5, 5), then C receives the `PointerUp`,
  `captor(P1)` is null afterwards, and the next move of P1 to (5, 5) goes to the widget hit there
  (rule 5).
- **AC-4** — Given C has captured P1 and answers moves with `handled().releasePointer()`, when P1
  moves, then C receives that move and `captor(P1)` is null afterwards (rule 4).
- **AC-5** — Given C has captured P1, when C is destroyed and P1 moves to a point over R, then
  `captor(P1)` is null and R receives the move (rule 6).
- **AC-6** — Given C has captured P1, when P2 goes down over D, and a `Scroll` happens over D, then D
  receives both, and C receives neither (rules 1, 7).
- **AC-7** — Given C answers `PointerDown` with `unhandled().capturePointer()` and `Scroll` with
  `handled().capturePointer()`, when P1 goes down over C and a scroll happens over C, then
  `captor(P1)` stays null; and a control: when C instead answers `PointerDown` with
  `handled().capturePointer()`, `captor(P1)` becomes C (rules 1, 2).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `PointerCapture.AC1_CaptorReceivesMovesAnywhere` | unit | — | |
| AC-2 | `PointerCapture.AC2_CapturedIntentsBubbleFromCaptor` | unit | — | |
| AC-3 | `PointerCapture.AC3_PointerUpEndsCapture` | unit | — | |
| AC-4 | `PointerCapture.AC4_ReleasePointerEndsCapture` | unit | — | |
| AC-5 | `PointerCapture.AC5_DestroyedCaptorEndsCapture` | unit | — | ASan preset |
| AC-6 | `PointerCapture.AC6_OtherPointersAndScrollAreNotCaptured` | unit | — | |
| AC-7 | `PointerCapture.AC7_IgnoredCaptureRequests` | unit | — | |

## 7. Non-Functional Requirements
- Capture state is a small per-pointer table; a captured intent costs no hit test.

## 8. Architectural Impact
- Modules: `core` only (`routing.hpp`, `routing.cpp`, tests).
- New public API: `CaptureRequest`, `Reply::capturePointer` / `releasePointer` / `captureRequest`,
  `IntentRouter::captor`.
- New dependencies: none.
- Existing public API: unchanged; `Reply`'s equality now includes its capture request.

## 9. Open Questions
Resolved 2026-12-07: all as recommended.
- **Q1 — Capture through the reply.** *Recommended:* `Reply::handled().capturePointer()` (Slate's
  pattern), so only the widget handling the press can capture, and widgets need no access to the
  router. Alternative: a `capturePointer()` call on the widget or the context, which needs the
  router reachable from every widget.
- **Q2 — Captured intents bubble from the captor.** *Recommended:* yes (rule 3): the captor first,
  then its ancestors, as if the captor had been hit. A container can still observe drags of its
  children. Alternative: the captor only, which is simpler but differs from every other delivery.
- **Q3 — End capture on `PointerUp`.** *Recommended:* yes, on any `PointerUp` of that pointer
  (rule 5), unless the reply captures again. The router doesn't track which buttons are down; a
  widget dragging with two buttons re-captures on the first release.
- **Q4 — `Scroll` is never captured.** *Recommended:* yes (rule 1): it has no pointer id (SPEC-0028),
  and scrolling what's under the pointer during a drag is expected behaviour.
- **Q5 — `captor()` in the public API.** *Recommended:* yes: tests and hover (spec 4) need it, and
  an application may want to know whether a drag is in progress.
- **Q6 — No release from outside handlers yet.** *Recommended:* add it with its first user (the
  window host, on focus loss); every release in this epic happens in a handler or automatically.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0042): …`):
   - **Stubs:** `routing.hpp` complete (§4.1). `Reply` gains a `CaptureRequest` member (default
     `None`), written in full as a plain value type: `capturePointer()` / `releasePointer()` return
     a copy with the request set, `captureRequest()` reads it, and the defaulted `operator==`
     includes it. `IntentRouter::captor` is the stub: it checks nothing and returns the null
     handle. `route` is unchanged, so it ignores capture entirely. The router gains its capture
     table (unused by the stub).
   - **Tests:** `modules/core/tests/pointer_capture_test.cpp` (AC-1 to AC-7), added to
     `modules/core/tests/CMakeLists.txt`. Its `Recorder` answers with a reply chosen per intent type.
     Every AC except AC-1 and AC-7 first sets up a capture and **asserts `captor(P1)` is C** as a
     control, so a router without capture can't pass the "C receives nothing" or "captor is null
     afterwards" checks by accident. AC-7's control is its last step.
   - **Expected Red:** all 7 fail on assertions: AC-1 on `captor(P1)` and on the moves going to
     R; AC-2 to AC-6 on their controls; AC-7 on its control.
2. **Green:** `routing.cpp`:
   - A `pointerOf(intent)` helper (`std::visit`): the `PointerId` of `PointerMove`, `PointerDown` and
     `PointerUp`, nothing for the rest (rule 1).
   - The capture table: `std::vector<std::pair<platform::PointerId, WidgetHandle>>` (a handful of
     pointers at most; `PointerId` has no hash).
   - `route`: after resolving the root, if the intent has a pointer whose captor still resolves, the
     route starts at the captor and the hit test is skipped (rule 3); a stale entry is erased and the
     intent is hit tested (rule 6). The route walks `parent()` up to the root (or the top, if the
     captor was moved out from under the root). Delivery is unchanged, but the loop remembers the
     handle of the receiver that stopped it. Then, for a pointer intent: `Capture` on the stopping
     reply sets that receiver as captor (rule 2); otherwise `Release`, or a `PointerUp` of a
     captured pointer, erases the entry (rules 4, 5). Unhandled routes and `Scroll` change nothing.
   - `captor`: checks the thread, looks up the pointer, returns the handle only if it still resolves.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/core/include/coil/core/routing.hpp`, `src/routing.cpp` | modify | `CaptureRequest`, `Reply` requests, capture table, `captor` |
| `modules/core/tests/pointer_capture_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-7 |
| `docs/epics/EPIC-016-widget-input-routing.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **A test helper duplicated from `intent_routing_test.cpp`** (`typeOf`, `Delivery`, the intent
  builders). Tests stay self-contained, as in the other `core` test files; a shared test-support
  header can come later if a third file needs them.
- **`Reply` equality now includes the capture request.** No existing test returns a capture
  request, so SPEC-0041's tests are unaffected.
- **A captor moved out from under the root by `takeChild` and re-added elsewhere** still receives
  its captured intents, bubbling through its new ancestors. The spec doesn't forbid it, and a
  destroyed captor (the common case) is handled by rule 6.

## 11. Definition of Done
- [x] Red phase: all new tests shown failing on assertions (output recorded in the Change Log)
- [x] Green phase: tests unchanged since the Red commit (`git diff <red> HEAD -- ':(glob)**/tests/**'` empty)
- [x] Full test suite passes
- [x] `clang-format` and `clang-tidy` clean; no new `NOLINT`
- [x] Builds with warnings-as-errors (verified locally on macOS arm64: `dev`, `asan`, `tsan`; the other CI targets run on push)
- [x] Sanitizer presets pass
- [x] Every AC ticked below with its proving test
- [x] Public API documented (Doxygen comments on new public declarations)

### AC verification
- [x] AC-1 → `PointerCapture.AC1_CaptorReceivesMovesAnywhere`
- [x] AC-2 → `PointerCapture.AC2_CapturedIntentsBubbleFromCaptor`
- [x] AC-3 → `PointerCapture.AC3_PointerUpEndsCapture`
- [x] AC-4 → `PointerCapture.AC4_ReleasePointerEndsCapture`
- [x] AC-5 → `PointerCapture.AC5_DestroyedCaptorEndsCapture`
- [x] AC-6 → `PointerCapture.AC6_OtherPointersAndScrollAreNotCaptured`
- [x] AC-7 → `PointerCapture.AC7_IgnoredCaptureRequests`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-07 | Spec created (Draft) | |
| 2026-12-07 | Q1–Q6 resolved as recommended; Status → Approved | Emilio Pomares |
| 2026-12-07 | Red: 7/7 new tests fail on assertions (`dev`: 360 of 367 pass). AC-1 fails on `captor(P1)` (null, expected C) and on the log (`{R, PointerMove}` instead of two moves to C); AC-2 to AC-7 fail on their `captor(P1) == C` control. | — |
| 2026-12-07 | Green: 367 of 367 pass on `dev`, `asan` and `tsan`; `tools/check.sh` passes; tests unchanged since the Red commit. Refactor: the capture lookup is one `findCapture` helper; an unhandled `PointerUp` ends capture through the same `updateCapture` path (tested by `pointer.has_value()`, which also satisfies `bugprone-unchecked-optional-access`). | — |
| 2026-12-07 | Close: every AC ticked with its test; Status → Done | — |
| 2026-12-07 | Test amendment (SPEC-0043): the `Recorder` in `pointer_capture_test.cpp` ignores `PointerEnter` / `PointerLeave` (returns unhandled before logging or acting), since the router now delivers them on every pointer intent. Assertions unchanged; shown failing against SPEC-0043's router before the amendment. | Emilio Pomares |
