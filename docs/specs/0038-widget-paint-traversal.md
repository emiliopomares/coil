# SPEC-0038: Paint traversal: a widget tree records into a `DrawList`, each widget clipped to its bounds

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-06 |
| Module(s) | `coil::core` |
| Epic | [EPIC-008](../epics/EPIC-008-widget-tree.md) (spec 4) |
| Related ADRs | ADR-0009 (rendering: `Painter`, immutable `DrawList`), ADR-0005 Amendment 1 (one widget surface: paint), ADR-0010 (UI thread; painting produces a snapshot) |
| Depends on | SPEC-0037 (widget layout); SPEC-0019 (`DrawList`, `Painter`) |

> **Scope Gate checklist**
> - [x] One concern: walking a laid-out widget tree records every widget's drawing into a `DrawList`, in tree order, each widget and its subtree clipped to its bounds
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (6)
> - [x] Touches 1 module (`core`); no new layering edge (`core` → `render` exists)
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
Once a tree is laid out (SPEC-0037), each widget knows its rectangle, but nothing draws it yet. A
widget draws by recording commands through a `Painter` (ADR-0009, ADR-0005 Amendment 1). This spec
adds the hook a widget overrides to draw itself, and the traversal that walks a tree, calls it for
every widget in order, and keeps each widget inside its bounds, so a misbehaving widget can't draw
over its neighbours or break the clipping of the rest of the window. The result is a `DrawList` that
any `RenderBackend` can present.

## 2. Scope
- `Widget::paint(render::Painter&) const`: the protected hook a widget overrides to draw itself. By
  default it draws nothing.
- `Widget::paintTree(render::DrawList&) const`: records this widget and its subtree.
- Order: a widget, then its children in child order, so later children are drawn on top.
- Clipping: each widget's drawing and its whole subtree are clipped to its `bounds()`.
- Isolation: each widget paints through its own `Painter`, so clips it leaves open are closed, and
  extra pops can't close its ancestors' clips.

## 3. Out of Scope
- Skipping widgets outside the clip (culling), and dirty regions (EPIC-008 non-goals).
- Widgets that draw outside their bounds (shadows, focus rings) or opt out of clipping (§9 Q2).
- Opacity, transforms and layers.
- Hover and focus appearance (spec 8 builds it on specs 5–6).
- Presenting the `DrawList` in a window, and the frame loop (EPIC-013).
- Changing the tree during painting: `paint` is `const`, and the tree must not change while it is
  walked.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/widget.hpp (additions to Widget)
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>

namespace coil::core {

class Widget : public layout::LayoutElement {
public:
    // ... SPEC-0035 to SPEC-0037 members ...

    /// Appends this widget and its subtree to `target` (SPEC-0038): a clip to bounds(), this
    /// widget's paint(), its children in order, then the end of the clip. Uses the bounds from the
    /// last layout. Precondition: on the UI thread.
    void paintTree(render::DrawList& target) const;

protected:
    /// Draws this widget, in root coordinates (DIPs), typically within bounds() or
    /// contentBounds(). Its children are drawn afterwards, on top. Default: draws nothing.
    virtual void paint(render::Painter& painter) const;
};

} // namespace coil::core
```

### 4.2 Behavioral rules
1. `paintTree` MUST append to `target` and leave the commands already in it untouched.
2. For a widget W, `paintTree` MUST record, in order:
   1. `PushClip(W.bounds())`, normalized by `Painter` (a degenerate rectangle becomes an empty clip
      at its origin, SPEC-0019 rule 7);
   2. whatever `W.paint()` records;
   3. the `paintTree` of each child, in child order;
   4. `PopClip`.
3. Each widget's `paint` MUST get its own `Painter` on `target`. Clips it leaves open are closed
   when it returns (that painter's destructor), before its children are drawn. A `popClip` beyond
   the clips it opened is ignored, so it can never end its own bounds clip or an ancestor's.
4. Coordinates are those of the layout: the root's space, in DIPs. No translation is applied.
5. The default `paint` MUST record nothing, so a widget that doesn't override it contributes only
   its clip.
6. `paintTree` MUST be called on the UI thread (`COIL_EXPECTS`, ADR-0010).
7. A descendant whose bounds lie outside the clips around it (those of its ancestors up to the widget
   that `paintTree` was called on) MUST be left out with its whole subtree, its own clip included.
   Nothing of it could show. (Added 2026-12-17.)

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| A widget never laid out (bounds all zero) | An empty clip at (0, 0); its subtree is still recorded, and clipped away |
| `paint` leaves clips open | Closed after it returns (rule 3) |
| `paint` pops more clips than it pushed | The extra pops are ignored (rule 3) |
| Degenerate drawing inside `paint` | Normalized or skipped by `Painter` (SPEC-0019) |
| `paintTree` off the UI thread | Precondition violation (rule 6) |

### 4.4 Threading and lifetime
UI thread only. The `DrawList` is plain data: once recorded, it can be handed to a renderer on any
thread (ADR-0010). `paint` is `const` and must not change the tree.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable.

## 5. Acceptance Criteria
`Probe` is a test widget with the default `paint`. `Swatch(color)` is a test widget whose `paint`
fills its `contentBounds()` with `color`. `Leaky` is a test widget whose `paint` pushes a clip
(5, 5, 10, 10) and doesn't pop it; `Popper` pops twice without pushing. All are laid out with
`layoutRoot` before painting.

- **AC-1** — Given a `DrawList` that already holds one command, and a childless `Probe` laid out at
  200 × 100, when it is painted, then the list holds the old command followed by
  `PushClip(0, 0, 200, 100)` and `PopClip` (rules 1, 2, 5).
- **AC-2** — Given a red `Swatch` with `padding(10)`, laid out at 200 × 100, when it is painted, then
  the list is `PushClip(0, 0, 200, 100)`, `FillRect((10, 10, 180, 80), red)`, `PopClip` (rules 2,
  4).
- **AC-3** — Given a red root `Swatch` with `padding(10)` and children: a green `Swatch` A, and a blue
  `Swatch` B with `center()` then `size(40 × 20)`, where B holds a `Probe` B1; when it is laid out at
  200 × 100 and painted, then the list is exactly: push root (0, 0, 200, 100), fill red
  (10, 10, 180, 80), push A (10, 10, 180, 80), fill green (10, 10, 180, 80), pop, push B
  (10, 10, 180, 80), fill blue (80, 40, 40, 20), push B1 (80, 40, 40, 20), pop, pop, pop (rule 2).
- **AC-4** — Given a root `Probe` with children `Leaky` L and `Probe` P, laid out at 200 × 100, when
  painted, then the list is: push root, push L, push (5, 5, 10, 10), pop, pop, push P, pop, pop
  (rule 3: L's open clip is closed before P).
- **AC-5** — Given a root `Probe` with a `Popper` child that holds a `Probe` C, laid out at
  200 × 100, when painted, then the list is: push root, push `Popper`, push C, pop, pop, pop; the
  `Popper`'s pops recorded nothing (rule 3).
- **AC-6** — Given a laid-out `Probe`, when `paintTree` is called on another thread, then the process
  dies with a precondition failure (death test; rule 6).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `WidgetPaint.AC1_AppendsAClipPerWidget` | unit | — | |
| AC-2 | `WidgetPaint.AC2_PaintsInRootCoordinates` | unit | — | `Swatch` defined in the test |
| AC-3 | `WidgetPaint.AC3_ChildrenPaintOnTopInOrder` | unit | — | Exact `DrawList` |
| AC-4 | `WidgetPaint.AC4_OpenClipsAreClosed` | unit | — | `Leaky` |
| AC-5 | `WidgetPaint.AC5_ExtraPopsAreIgnored` | unit | — | `Popper` |
| AC-6 | `WidgetPaintDeathTest.AC6_OffThreadPaintDies` | unit (death) | — | |

## 7. Non-Functional Requirements
- One traversal, no allocation besides the `DrawList`'s growth. Two clip commands per widget.

## 8. Architectural Impact
- Modules: `core` only (`widget.hpp`, `widget.cpp`, tests). `core` → `render` is in
  `tools/layering.json`; `core`'s CMake target gains `coil::render` as a dependency.
- New public API: `Widget::paintTree` and the protected `Widget::paint`.
- New dependencies: none (new link of an allowed edge).
- Existing public API: unchanged.

## 9. Open Questions
Resolved 2026-12-06: all as recommended.
- **Q1 — Where the traversal lives.** *Recommended:* a non-virtual `Widget::paintTree` that calls
  the protected virtual `paint`, so the traversal's rules (clip, order, isolation) can't be skipped
  by a widget, and nothing outside `Widget` needs privileged access (ADR-0005 Amendment 1).
  Alternative: a free function, which would need `paint` to be public or a `friend`.
- **Q2 — Clip every widget to its bounds.** *Recommended:* yes, always (Qt's default). It keeps any
  widget, built-in or plugin, from drawing over its neighbours, and makes the result predictable.
  The cost is two commands per widget. Widgets that must draw outside (shadows, focus rings) can get
  an opt-out with their first user. Alternative: clip nothing unless a widget asks (Compose's
  default), which is cheaper but lets overflow leak.
- **Q3 — Clip to `bounds()`, not `contentBounds()`.** *Recommended:* `bounds()`, the widget's whole
  rectangle, so a widget can draw in its own padding (a background or border). Children placed by
  the stack are inside the content rectangle anyway.
- **Q4 — A `Painter` per widget.** *Recommended:* yes (rule 3). `Painter` already ignores pops beyond
  its own clips and closes its open ones on destruction (SPEC-0019), so giving each widget its own
  `Painter` on the shared `DrawList` isolates widgets with no new rules in `render`. Alternatives:
  one shared `Painter` (a widget's stray `popClip` would end an ancestor's clip), or treating
  imbalance as a precondition violation (aborts on a recoverable mistake).
- **Q5 — Paint from the last layout.** *Recommended:* `paintTree` uses whatever bounds the last
  layout left and doesn't lay out itself. Layout and paint stay separate passes (ADR-0006); the
  frame loop (EPIC-013) runs one, then the other.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0038): …`):
   - **Stubs:** `widget.hpp` declares `paintTree` and the protected virtual `paint` (§4.1);
     `widget.cpp` defines both as doing nothing. `core`'s CMake target links `coil::render`.
   - **Tests:** `modules/core/tests/widget_paint_test.cpp` (AC-1 to AC-6), added to
     `modules/core/tests/CMakeLists.txt`. The expected lists are built from `render`'s command
     structs and compared with `DrawList`'s `operator==`. A test-only `operator<<` prints commands
     so a mismatch shows both lists.
   - **Expected Red:** all 6 fail on assertions. AC-1 to AC-5 get an empty list (AC-1: only the
     command that was already there), and AC-6 "failed to die".
2. **Green:** `widget.cpp`: `paintTree` checks the thread, opens a `Painter` on the target for the
   clip and pushes `bounds()`; calls `paint` with a second, scoped `Painter` (destroyed before the
   children, rule 3); recurses into the children; pops the clip.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/core/include/coil/core/widget.hpp` | modify | `paintTree`, `paint` |
| `modules/core/src/widget.cpp` | modify | Traversal |
| `modules/core/CMakeLists.txt` | modify | Link `coil::render` |
| `modules/core/tests/widget_paint_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-6 |
| `docs/epics/EPIC-008-widget-tree.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **Two painters on one list.** The clip painter stays open while the widget's painter records,
  but only one of them appends at a time, and each keeps its own clip count, so their commands
  nest correctly. The clip painter's own pop is explicit; its destructor then has nothing left to
  close.
- **`core` now pulls in `render` headers through `widget.hpp`.** Allowed by the layering
  (`core` → `render`) and needed by every widget that paints.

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
- [x] AC-1 → `WidgetPaint.AC1_AppendsAClipPerWidget`
- [x] AC-2 → `WidgetPaint.AC2_PaintsInRootCoordinates`
- [x] AC-3 → `WidgetPaint.AC3_ChildrenPaintOnTopInOrder`
- [x] AC-4 → `WidgetPaint.AC4_OpenClipsAreClosed`
- [x] AC-5 → `WidgetPaint.AC5_ExtraPopsAreIgnored`
- [x] AC-6 → `WidgetPaintDeathTest.AC6_OffThreadPaintDies`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-06 | Spec created (Draft) | |
| 2026-12-06 | Spec and Q1–Q5 approved as recommended; implementation plan added | Emilio Pomares |
| 2026-12-06 | Implementation plan approved | Emilio Pomares |
| 2026-12-06 | Red: 6 of 6 new tests fail on assertions (full suite 330 of 336 pass). AC-1 to AC-5: empty list (AC-1: only the command already there); AC-6: "failed to die" | |
| 2026-12-06 | Green (`75acb57`): 336 of 336 tests pass on `dev`, `asan` and `tsan`; `tools/check.sh` passes; tests unchanged since Red (`26cc508`). No refactor needed | |
| 2026-12-06 | Done | |
| 2026-12-17 | Rule 7: what is clipped away is left out (10,000 rows in a scroll view: 160,014 commands before). Pixels are the same | |
| 2026-12-17 | Opacity is in scope after all (ROADMAP 5.3): a widget's `opacity()` multiplies the alpha of what it and its subtree recorded; at 0 nothing is recorded | |
| 2026-12-17 | So are scales (ROADMAP 5.3): `renderScale()` scales what the widget and its subtree recorded, seen from the top-left corner of its bounds; rule 7 goes by what shows then | |
