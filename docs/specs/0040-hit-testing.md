# SPEC-0040: Hit testing: the topmost widget under a point, with custom hit shapes and clipping

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-07 |
| Module(s) | `coil::core` |
| Epic | [EPIC-016](../epics/EPIC-016-widget-input-routing.md) (spec 1) |
| Related ADRs | ADR-0007 (hit-test path for positional intents), ADR-0005 Amendment 1 (custom widgets hit-test like built-ins), ADR-0010 (UI thread) |
| Depends on | SPEC-0037 (layout bounds), SPEC-0038 (paint order and clipping) |

> **Scope Gate checklist**
> - [x] One concern: given a point, find the topmost widget under it, honouring each widget's hit shape and its ancestors' clipping
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (8)
> - [x] Touches 1 module (`core`); no new dependency
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
A pointer intent (`PointerDown`, `PointerMove`, `Scroll`, …) carries a position. To deliver it
(spec 2), Coil must know which widget is under that position. The answer must match what the user
sees: the widget drawn on top wins (later children are drawn over earlier ones, SPEC-0038), nothing
outside a parent's clip can be hit, and a widget that isn't rectangular (a round knob, a curved link
in a node editor) decides for itself which points are inside it.

## 2. Scope
- `Widget::hitTest(Point) const`: the protected hook that defines a widget's hit shape. By default,
  its content rectangle: modifiers such as `padding` and `align` are space around the widget, not
  part of it (§9 Q6).
- `Widget::findWidgetAt(Point)`: the topmost widget under a point in this subtree, or `nullptr`.
- Order: children last to first (topmost first), deepest first, then the widget itself.
- Clipping: a point outside a widget's bounds hits neither it nor anything in its subtree.

## 3. Out of Scope
- Delivering intents, bubbling and `Reply` (spec 2); pointer capture (spec 3); hover (spec 4).
- Hidden or disabled widgets: there is no visibility flag yet, and disabled widgets are still hit
  (spec 2 and the widgets decide what to do with the intent).
- Transforms (EPIC-012) and spatial indexes for many items (EPIC-015).
- Hit testing several windows: one root per call.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/widget.hpp (additions to Widget)
namespace coil::core {

class Widget : public layout::LayoutElement {
public:
    // ... SPEC-0035 to SPEC-0039 members ...

    /// The topmost widget under `position` (root coordinates, DIPs) in this subtree, or nullptr
    /// (SPEC-0040). Uses the bounds from the last layout. The pointer is valid only for the current
    /// call (ADR-0005). Precondition: on the UI thread.
    [[nodiscard]] Widget* findWidgetAt(Point position);

protected:
    /// Whether `position`, which is inside bounds(), is part of this widget's hit shape.
    /// Default: whether it is inside contentBounds() (rule 1). Override for non-rectangular
    /// widgets, or return false to let points through to whatever is behind (children are still
    /// tested first).
    [[nodiscard]] virtual bool hitTest(Point position) const;
};

} // namespace coil::core
```

### 4.2 Behavioral rules
1. A point is **inside** a rectangle when `left ≤ x < right` and `top ≤ y < bottom` (half-open, so
   neighbours sharing an edge never both claim it). An empty rectangle contains no point.
2. `findWidgetAt(p)` on widget W MUST return `nullptr` when `p` is not inside `W.bounds()`, without
   looking at W's children (they are clipped to W's bounds, SPEC-0038).
3. Otherwise it MUST ask W's children from the **last to the first** (the reverse of paint order),
   and return the first non-null result of `child.findWidgetAt(p)`.
3a. Before asking its children, it MUST return W if `W.hitTestBeforeChildren(p)` is true (default
   false): a widget may claim points over its children, e.g. a splitter's grab area overlapping
   its panes (amendment, 2026-12-13).
4. If no child returns a widget, it MUST return W if `W.hitTest(p)` is true, and `nullptr` otherwise.
5. `hitTest` is only ever called with points inside the widget's bounds (rule 2), so a hit shape can
   never extend outside the bounds. The default `hitTest` is true exactly when the point is inside
   `contentBounds()`.
6. A position with a non-finite coordinate MUST hit nothing.
7. `findWidgetAt` MUST be called on the UI thread (`COIL_EXPECTS`, ADR-0010).

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| Point on a widget's right or bottom edge | Not inside it (rule 1) |
| Widget never laid out (empty bounds) | Nothing in its subtree is hit |
| Child placed partly outside its parent | Only its part inside the parent can be hit (rule 2) |
| `hitTest` returns false | The point falls through to the widget's parent (rule 4), after its children were tried |
| Non-finite coordinate | `nullptr` (rule 6) |
| Called off the UI thread | Precondition violation (rule 7) |

### 4.4 Threading and lifetime
UI thread only. The returned pointer is valid until the tree changes; code that keeps a result
beyond the call stores its handle (ADR-0005).

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable. (`AutomationService::perform` targets widgets by id, not by hit testing.)

## 5. Acceptance Criteria
Test widgets: `Probe` (default hit shape: its content rectangle); `Disc`, whose `hitTest` is the
circle inscribed in its content rectangle; `Glass`, whose `hitTest` returns false; `Offset`, a container that arranges its only child
at (150, 0, 100, 100) whatever its own bounds. Roots are laid out with `layoutRoot` at 200 × 100.

- **AC-1** — Given a childless `Probe`, then (10, 10) and (199.5, 99.5) hit it, and (200, 50),
  (50, 100) and (−1, 0) hit nothing (rules 1, 2, 4).
- **AC-2** — Given a root `Probe` with two children A and B, both `center()` then `size(100 × 50)`
  (the same rectangle), then (100, 50) hits B, the later child, and (5, 5), outside both, hits the
  root (rule 3).
- **AC-3** — Given a root `Probe` with a child A (`center()`, `size(100 × 50)`) holding a child A1
  (`center()`, `size(20 × 20)`), then (100, 50) hits A1, (60, 30) hits A (inside A1's bounds, which
  fill A's content, but outside A1's content) and (5, 5) hits the root (rules 3–5).
- **AC-4** — Given a root `Probe` with a `Disc` child with `align(-1, -1)` then `size(100 × 100)`
  (content rectangle (0, 0, 100, 100)), then (50, 50), its centre, hits the `Disc`; (5, 5), inside
  its content rectangle but outside its circle, hits the root; and (150, 50), inside its bounds but
  outside its content, hits the root (rules 4, 5).
- **AC-5** — Given a root `Probe` holding a `Glass` that fills it, and the `Glass` holds a child C
  (`center()`, `size(20 × 20)`), then (100, 50) hits C and (5, 5) hits the root, not the `Glass`
  (rule 4).
- **AC-6** — Given a root `Offset` at 200 × 100 whose child is arranged at (150, 0, 100, 100), then
  (175, 50), inside both, hits the child, and (225, 50), inside the child but outside the root,
  hits nothing (rule 2).
- **AC-7** — Given a laid-out `Probe`, then a NaN or infinite coordinate hits nothing; and given a
  `Probe` that was never laid out, (0, 0) hits nothing (rules 1, 6).
- **AC-8** — Given a laid-out `Probe`, when `findWidgetAt` is called on another thread, then the
  process dies with a precondition failure (death test; rule 7).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `HitTest.AC1_BoundsAreHalfOpen` | unit | — | |
| AC-2 | `HitTest.AC2_LaterChildIsOnTop` | unit | — | |
| AC-3 | `HitTest.AC3_DeepestWidgetWins` | unit | — | |
| AC-4 | `HitTest.AC4_CustomHitShape` | unit | — | `Disc` |
| AC-5 | `HitTest.AC5_PassThroughWidget` | unit | — | `Glass` |
| AC-6 | `HitTest.AC6_ClippedByAncestors` | unit | — | `Offset` |
| AC-7 | `HitTest.AC7_InvalidPointsAndUnlaidWidgets` | unit | — | |
| AC-8 | `HitTestDeathTest.AC8_OffThreadHitTestDies` | unit (death) | — | |

## 7. Non-Functional Requirements
- O(number of widgets whose bounds contain the point, plus their direct children). No allocation.

## 8. Architectural Impact
- Modules: `core` only (`widget.hpp`, `widget.cpp`, tests).
- New public API: `Widget::findWidgetAt`, the protected `Widget::hitTest`.
- New dependencies: none.
- Existing public API: unchanged.

## 9. Open Questions
Resolved 2026-12-07: all as recommended.
- **Q1 — Clip hits to the bounds of every ancestor.** *Recommended:* yes (rule 2), matching what is
  drawn (SPEC-0038 clips every widget to its bounds), and it lets the search skip whole subtrees.
  Alternative: test children even outside their parent, which would let invisible parts be clicked.
- **Q2 — Half-open bounds.** *Recommended:* `left ≤ x < right` (rule 1), so two widgets sharing an
  edge never both claim a point on it. The pixel at x = 199.5 in a 200-wide widget is inside; 200 is
  the next widget's.
- **Q3 — Children before the widget's own shape.** *Recommended:* yes (rules 3–4). A child drawn on
  top of its parent wins, and a pass-through widget (`hitTest` false) still lets its children be
  hit, so a transparent overlay can hold buttons. Alternative: a widget's `hitTest` false hides its
  whole subtree, which needs a second flag for overlays.
- **Q4 — Return a raw pointer.** *Recommended:* `Widget*`, valid for the current call, as `resolve`
  does (SPEC-0035). Spec 2 walks its ancestors with `parent()` within the same call. Callers that
  keep it store the handle. Alternative: return a `WidgetHandle`, which every caller would resolve
  again immediately.
- **Q6 — Default hit shape: the content rectangle.** A widget's `bounds()` include the space its
  modifiers add around it: a button with `center()` has bounds covering its whole parent.
  *Recommended:* the default `hitTest` uses `contentBounds()`, so modifiers (`padding`, `align`,
  `size`) behave as margins: clicking the space around a centred button doesn't press it. Widgets
  already draw into their content rectangle (SPEC-0038's tests do). A widget that wants its padding
  clickable keeps the padding inside itself (for example on a child), or overrides `hitTest`.
  Alternative: hit the whole `bounds()`, which makes any aligned or padded widget claim its
  surroundings.
- **Q5 — Name.** *Recommended:* `findWidgetAt` for the traversal and `hitTest` for the hook, so the
  hook a widget author overrides has the familiar name.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0040): …`):
   - **Stubs:** `widget.hpp` declares `findWidgetAt` and the protected virtual `hitTest` (§4.1);
     `findWidgetAt` returns `nullptr` and `hitTest` returns `false`.
   - **Tests:** `modules/core/tests/hit_test_test.cpp` (AC-1 to AC-8), added to
     `modules/core/tests/CMakeLists.txt`. Every test that expects misses also checks a hit first
     (AC-7 checks that (10, 10) hits the laid-out `Probe` before trying NaN), so an implementation
     that never hits anything can't pass.
   - **Expected Red:** all 8 fail on assertions: every expected hit is `nullptr` (AC-1 to AC-7, AC-7
     on its control), and AC-8 "failed to die".
2. **Green:** `widget.cpp`: an internal `contains(Rect, Point)` (rule 1, which also rejects
   non-finite points); `findWidgetAt` checks the thread once at the entry point, then recurses
   through a private helper by rules 2–4; the default `hitTest` is `contains(contentBounds(), p)`.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/core/include/coil/core/widget.hpp`, `src/widget.cpp` | modify | `findWidgetAt`, `hitTest` |
| `modules/core/tests/hit_test_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-8 |
| `docs/epics/EPIC-016-widget-input-routing.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **Thread check per widget.** Checked once, at the public entry; the recursion uses a private
  helper, so a deep tree doesn't repeat it.
- **Half-open edges and floats.** The tests use points well inside or exactly on edges
  (200, 100), where the comparison is exact.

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
- [x] AC-1 → `HitTest.AC1_BoundsAreHalfOpen`
- [x] AC-2 → `HitTest.AC2_LaterChildIsOnTop`
- [x] AC-3 → `HitTest.AC3_DeepestWidgetWins`
- [x] AC-4 → `HitTest.AC4_CustomHitShape`
- [x] AC-5 → `HitTest.AC5_PassThroughWidget`
- [x] AC-6 → `HitTest.AC6_ClippedByAncestors`
- [x] AC-7 → `HitTest.AC7_InvalidPointsAndUnlaidWidgets`
- [x] AC-8 → `HitTestDeathTest.AC8_OffThreadHitTestDies`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-07 | Spec created (Draft) | |
| 2026-12-07 | Spec and Q1–Q6 approved as recommended; implementation plan added | Emilio Pomares |
| 2026-12-07 | Implementation plan approved | Emilio Pomares |
| 2026-12-07 | Red: 8 of 8 new tests fail on assertions (full suite 344 of 352 pass). AC-1 to AC-7: every expected hit is `nullptr` (AC-7 on its control); AC-8 "failed to die" | |
| 2026-12-07 | Green (`b2d213e`): 352 of 352 tests pass on `dev`, `asan` and `tsan`; `tools/check.sh` passes; tests unchanged since Red (`bdcadb0`). No refactor needed | |
| 2026-12-07 | Done | |
| 2026-12-13 | Amendment: rule 3a, `Widget::hitTestBeforeChildren` (for the splitter grab margin); test `HitTest.R3a_AWidgetCanClaimPointsOverItsChildren` | Emilio Pomares |
| 2026-12-17 | A widget with a `renderScale()` is hit where it shows, and it and what is in it get positions in their own coordinates (ROADMAP 5.3). Nothing changes at the default, 1 | |
