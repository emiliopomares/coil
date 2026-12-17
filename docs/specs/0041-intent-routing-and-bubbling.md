# SPEC-0041: `onIntent`, `Reply` and pointer-intent routing with bubbling

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-07 |
| Module(s) | `coil::core` |
| Epic | [EPIC-016](../epics/EPIC-016-widget-input-routing.md) (spec 2) |
| Related ADRs | ADR-0007 (widgets handle intents; hit-test path; bubbling until `Reply::handled()`), ADR-0005 (handles; Amendment 1), ADR-0010 (UI thread) |
| Depends on | SPEC-0040 (hit testing), SPEC-0028 (intents) |

> **Scope Gate checklist**
> - [x] One concern: a positional intent is delivered to the widget under its position, then to that widget's ancestors in turn, until one reports it handled
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (8)
> - [x] Touches 1 module (`core`); no new dependency
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
Widgets react to intents, never to devices (ADR-0007). A click on a button's label must reach the
button; a scroll over a list item must reach the list. ADR-0007 fixes the rule: positional intents
go to the widget under the pointer and **bubble** up its ancestors until one returns
`Reply::handled()`. This spec adds the widget's side (`onIntent`, `Reply`) and an `IntentRouter`
that delivers pointer intents into a tree. Specs 3–5 add capture, hover and focus to the same
router.

## 2. Scope
- `Reply`: what a widget answers to an intent (handled or not).
- `RoutedIntent`: what a widget receives: the intent and the widget it was originally aimed at.
- `Widget::onIntent(const RoutedIntent&)`: the virtual handler; by default, unhandled.
- `IntentRouter`: routes the positional intents (`PointerMove`, `PointerDown`, `PointerUp`,
  `Scroll`) of one root: hit test (SPEC-0040), then bubbling.
- Safety when handlers change the tree during routing.

## 3. Out of Scope
- Pointer capture (spec 3), `PointerEnter` / `PointerLeave` (spec 4), focus and the non-positional
  intents `Activate`, `Cancel`, `Navigate`, `TextInput` (spec 5). Until then the router reports them
  unhandled and delivers them to no one.
- Tunnelling (a preview phase from the root down), and stopping propagation without handling.
- Disabled widgets (they receive intents; what they do with them is theirs).
- Choosing the root by `window`: one router serves one root; `UiWindow` (EPIC-013) owns one per
  window and the intent's `window` field is not checked.
- Emitting commands (EPIC-009).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/routing.hpp
namespace coil::core {

/// A widget's answer to an intent (ADR-0007). Spec 3 adds pointer capture requests.
class Reply {
public:
    [[nodiscard]] static constexpr Reply handled() noexcept;
    [[nodiscard]] static constexpr Reply unhandled() noexcept;
    [[nodiscard]] constexpr bool isHandled() const noexcept;
    friend constexpr bool operator==(Reply, Reply) noexcept = default;
};

/// An intent on its way through the tree.
class RoutedIntent {
public:
    RoutedIntent(const Intent& intent, WidgetHandle target) noexcept;
    /// The intent itself.
    [[nodiscard]] const Intent& intent() const noexcept;
    /// The widget the intent was aimed at (the hit widget); the receiver itself, or a descendant
    /// when the intent is bubbling.
    [[nodiscard]] WidgetHandle target() const noexcept;
};

class UiContext;

/// Delivers intents into one widget tree (ADR-0007, SPEC-0041). Not copyable or movable.
class IntentRouter {
public:
    /// Routes into the tree whose root is `root` (resolved in `context` at every call).
    IntentRouter(UiContext& context, WidgetHandle root) noexcept;
    IntentRouter(const IntentRouter&) = delete;
    IntentRouter& operator=(const IntentRouter&) = delete;
    IntentRouter(IntentRouter&&) = delete;
    IntentRouter& operator=(IntentRouter&&) = delete;
    ~IntentRouter() = default;

    /// Delivers `intent` (rules 2–7) and returns the reply that stopped it, or unhandled.
    /// Precondition: on the UI thread.
    [[nodiscard]] Reply route(const Intent& intent);
};

} // namespace coil::core

// modules/core/include/coil/core/widget.hpp (addition to Widget)
namespace coil::core {
class Widget : public layout::LayoutElement {
public:
    /// Handles an intent delivered by an IntentRouter: synchronous and fast; slow work goes
    /// through a command (ADR-0007, ADR-0014). Default: unhandled.
    [[nodiscard]] virtual Reply onIntent(const RoutedIntent& event);
};
} // namespace coil::core
```

### 4.2 Behavioral rules
1. The default `onIntent` MUST return `Reply::unhandled()` and do nothing else.
2. For a positional intent (`PointerMove`, `PointerDown`, `PointerUp`, `Scroll`), `route` MUST hit
   test the root at the intent's position (SPEC-0040). If nothing is hit, no widget receives it and
   the result is unhandled.
3. Otherwise the **route** is the hit widget followed by each of its ancestors up to the root,
   recorded as handles before any delivery.
4. `route` MUST deliver the intent along the route in order, calling `onIntent` once per widget,
   with `target()` the hit widget for every call, and stop at the first `Reply` that is handled,
   which it returns. If every widget answers unhandled, it returns unhandled. Widgets off the route
   (siblings, other subtrees) never receive it.
5. Before each delivery the router resolves the widget's handle. A widget destroyed by an earlier
   handler on the route is skipped. A handler MAY destroy its own widget (or an ancestor) provided
   it touches nothing of that widget afterwards, as with `delete this`; the router never touches it
   again.
6. Non-positional intents (`Activate`, `Cancel`, `Navigate`, `TextInput`) are delivered to no one
   and return unhandled (until spec 5).
7. If the root handle doesn't resolve, `route` delivers nothing and returns unhandled.
8. `route` MUST be called on the UI thread (`COIL_EXPECTS`, ADR-0010).

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| Position hits nothing (outside the root, or non-finite) | Unhandled, nobody called (rule 2) |
| A handler destroys a widget further up the route | That widget is skipped (rule 5) |
| A handler adds widgets | Not on this route (rule 3: fixed before delivery) |
| Root destroyed | Unhandled (rule 7) |
| Non-positional intent | Unhandled, nobody called (rule 6) |
| `route` off the UI thread | Precondition violation (rule 8) |

### 4.4 Threading and lifetime
UI thread only. The router holds a handle to the root, never a pointer, so it may outlive the tree;
it holds a reference to the `UiContext`, which must outlive it. Handlers run synchronously inside
`route`.

### 4.5 Async behavior
None: `onIntent` is synchronous (ADR-0007). Asynchronous work starts from commands (EPIC-009).

### 4.6 Automation and agent exposure
Not applicable directly. `AutomationService::perform` (EPIC-014) will inject intents through this
router, so agents and users share the path (ADR-0015).

## 5. Acceptance Criteria
`Recorder` is a test widget that appends `(its name, the intent's type, target())` to a shared log
in `onIntent` and returns a configured `Reply`. Trees are laid out at 200 × 100; "over X" means a
position that hits X.

- **AC-1** — Given a root `Recorder` R (unhandled) with a child `Recorder` A (handled) filling a
  centred 100 × 50 area, when a `PointerDown` over A is routed, then the log is exactly
  `(A, PointerDown, A)` and the result is handled (rules 2–4).
- **AC-2** — Given R (unhandled) ⊃ P (handled) ⊃ A (unhandled), nested and centred, when a
  `PointerDown` over A is routed, then the log is `(A, …, A)`, `(P, …, A)`, R is never called, and
  the result is handled (rule 4).
- **AC-3** — Given R ⊃ P ⊃ A, all unhandled, plus a sibling S of P, when a `PointerUp` over A is
  routed, then the log is A, P, R in that order, each with target A, S never appears, and the
  result is unhandled (rule 4).
- **AC-4** — Given R (unhandled) ⊃ A (handled), when a `PointerMove`, a `PointerDown`, a `PointerUp`
  and a `Scroll` over A are routed, then A receives all four, in order, with their own types; and
  when a `PointerDown` at (500, 500) is routed, nobody receives it and the result is unhandled
  (rules 2, 4).
- **AC-5** — Given R ⊃ A, both handled, when `Activate` and `TextInput` are routed, then nobody
  receives them and both results are unhandled (rule 6).
- **AC-6** — Given R (unhandled) ⊃ P ⊃ A, where A's handler removes P from R (destroying P and A)
  and returns unhandled, when a `PointerDown` over A is routed, then the log is `(A, …, A)`,
  `(R, …, A)`, P is never called, and nothing crashes (rule 5; runs under ASan).
- **AC-7** — Given a router whose root has been destroyed, when a `PointerDown` is routed, then the
  result is unhandled (rule 7).
- **AC-8** — Given a router, when `route` is called on another thread, then the process dies with a
  precondition failure (death test; rule 8).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `IntentRouting.AC1_HitWidgetReceivesIntent` | unit | — | |
| AC-2 | `IntentRouting.AC2_BubblesUntilHandled` | unit | — | |
| AC-3 | `IntentRouting.AC3_UnhandledReachesRootOnly` | unit | — | |
| AC-4 | `IntentRouting.AC4_AllPositionalIntents` | unit | — | |
| AC-5 | `IntentRouting.AC5_NonPositionalIntentsAreUnhandled` | unit | — | |
| AC-6 | `IntentRouting.AC6_DestroyedWidgetsAreSkipped` | unit | — | ASan preset |
| AC-7 | `IntentRouting.AC7_StaleRootIsUnhandled` | unit | — | |
| AC-8 | `IntentRoutingDeathTest.AC8_OffThreadRouteDies` | unit (death) | — | |

## 7. Non-Functional Requirements
- One hit test and one route (a vector of handles, depth of the tree) per positional intent.

## 8. Architectural Impact
- Modules: `core` only (new `routing.hpp` / `routing.cpp`; `widget.hpp` / `widget.cpp`).
- New public types: `Reply`, `RoutedIntent`, `IntentRouter`; `Widget::onIntent`.
- New dependencies: none.
- Existing public API: unchanged.

## 9. Open Questions
Resolved 2026-12-07: all as recommended.
- **Q1 — A router object.** *Recommended:* an `IntentRouter` per root, now. Capture, hover and focus
  (specs 3–5) need per-pointer and per-tree state between intents; it belongs in the router, not
  in widgets or the `UiContext` (which may serve several windows). `UiWindow` (EPIC-013) will own
  one. Alternative: a function on the root widget now, then a router in spec 3, which changes the
  entry point twice.
- **Q2 — `onIntent` is public.** *Recommended:* public virtual, like `findWidgetAt`. The router is
  ordinary code with no privileged access (ADR-0005 Amendment 1); tests and composite widgets can
  forward intents too. The rule that automation goes through the router (ADR-0015) is a convention
  of the automation service. Alternative: protected plus a `friend` router, which gives core a
  privilege a custom router couldn't have.
- **Q3 — `RoutedIntent` instead of a bare `Intent`.** *Recommended:* yes. A parent seeing a bubbling
  intent needs to know which child it was aimed at, and future fields (spec 3's capture state,
  local coordinates) can be added without changing every widget's override.
- **Q4 — Fix the route before delivery, by handles.** *Recommended:* yes (rules 3, 5). Handlers can
  then destroy widgets (a close button destroying its dialog) without the router following a
  dangling parent pointer, and widgets added mid-route don't receive the intent.
- **Q5 — Nothing hit means nobody receives it.** *Recommended:* yes. A press outside every widget
  (outside the root) is nobody's; the window or application can act on the unhandled result.
- **Q6 — `Reply` as a class.** *Recommended:* a small class with `handled()` / `unhandled()`, not a
  `bool`, so spec 3 can add `capturePointer()` (Slate's pattern) without changing the signature.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0041): …`):
   - **Stubs:** `routing.hpp` complete (§4.1). `Reply` and `RoutedIntent` are plain value types and
     are written in full (`Reply` stores a `bool`; `RoutedIntent` a pointer to the intent and the
     target handle), as `WidgetHandle` was in SPEC-0035. `Widget::onIntent`'s default returns
     unhandled (rule 1, data rather than behavior). `IntentRouter::route` is the stub: it delivers
     nothing and returns unhandled. The router stores the context and root handle.
   - **Tests:** `modules/core/tests/intent_routing_test.cpp` (AC-1 to AC-8), added to
     `modules/core/tests/CMakeLists.txt`. AC-5 and AC-7 start with a control: a `PointerDown` that
     must be received and handled (AC-5 over A, AC-7 on the still-living root), so a router that
     delivers nothing can't pass them.
   - **Expected Red:** all 8 fail on assertions: empty logs and unhandled results (AC-1 to AC-4,
     AC-6; AC-5 and AC-7 on their controls), and AC-8 "failed to die".
2. **Green:** `routing.cpp`: `route` checks the thread; resolves the root; for a positional intent,
   reads its position (`std::visit`), hit tests, collects the route as handles (`parent()` up to the
   root), then resolves and delivers in order, stopping at the first handled reply.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/core/include/coil/core/routing.hpp`, `src/routing.cpp` | create | `Reply`, `RoutedIntent`, `IntentRouter` |
| `modules/core/include/coil/core/widget.hpp`, `src/widget.cpp` | modify | `onIntent` |
| `modules/core/CMakeLists.txt` | modify | New source |
| `modules/core/tests/intent_routing_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-8 |
| `docs/epics/EPIC-016-widget-input-routing.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **AC-6 destroys the widget whose `onIntent` is running.** The test's handler returns immediately
  after `removeChild`, touching nothing of itself, and the router only touches handles afterwards.
  ASan would report any use after free.
- **The route stops at the router's root**, not at the tree's top, if the router was given an inner
  widget as its root (the hit test only searches below the root anyway).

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
- [x] AC-1 → `IntentRouting.AC1_HitWidgetReceivesIntent`
- [x] AC-2 → `IntentRouting.AC2_BubblesUntilHandled`
- [x] AC-3 → `IntentRouting.AC3_UnhandledReachesRootOnly`
- [x] AC-4 → `IntentRouting.AC4_AllPositionalIntents`
- [x] AC-5 → `IntentRouting.AC5_NonPositionalIntentsAreUnhandled`
- [x] AC-6 → `IntentRouting.AC6_DestroyedWidgetsAreSkipped`
- [x] AC-7 → `IntentRouting.AC7_StaleRootIsUnhandled`
- [x] AC-8 → `IntentRoutingDeathTest.AC8_OffThreadRouteDies`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-07 | Spec created (Draft) | |
| 2026-12-07 | Spec and Q1–Q6 approved as recommended; implementation plan added | Emilio Pomares |
| 2026-12-07 | Implementation plan approved | Emilio Pomares |
| 2026-12-07 | Red: 8 of 8 new tests fail on assertions (full suite 352 of 360 pass). AC-1 to AC-4, AC-6: empty logs, unhandled results; AC-5, AC-7: their controls fail; AC-8 "failed to die" | |
| 2026-12-07 | Green (`57c0f84`): 360 of 360 tests pass on `dev`, `asan` and `tsan` (AC-6 clean under ASan); `tools/check.sh` passes; tests unchanged since Red (`a2b0f76`). No refactor needed | |
| 2026-12-07 | Done | |
| 2026-12-07 | Test amendment (SPEC-0043): the `Recorder` in `intent_routing_test.cpp` ignores `PointerEnter` / `PointerLeave` (returns unhandled before logging or acting), since the router now delivers them on every pointer intent. Assertions unchanged; shown failing against SPEC-0043's router before the amendment. | Emilio Pomares |
| 2026-12-17 | A widget with a `renderScale()` is hit where it shows, and it and what is in it get positions in their own coordinates (ROADMAP 5.3). Nothing changes at the default, 1 | |
