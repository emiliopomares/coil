# SPEC-0037: Widget layout: every widget is a layout element, with a default stacking layout

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-05 |
| Module(s) | `coil::core` |
| Epic | [EPIC-008](../epics/EPIC-008-widget-tree.md) (spec 3) |
| Related ADRs | ADR-0019 (layout module, constraints, modifier chains; §6: widgets expose the same chain), ADR-0006 (two passes, DIPs), ADR-0005 Amendment 1 (custom widgets lay out like built-ins) |
| Depends on | SPEC-0036 (widget tree); SPEC-0016 to SPEC-0018 (layout elements, modifiers) |

> **Scope Gate checklist**
> - [x] One concern: widgets take part in layout through the layout engine, with their modifier chains, and a widget with children lays them out by default
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (7)
> - [x] Touches 1 module (`core`); no new dependency or layering edge (`core` → `layout` exists)
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
Before a widget can paint (spec 4) or be hit-tested (spec 5), it needs a rectangle. EPIC-004 built
the layout engine: `LayoutElement` (measure and arrange through a modifier chain), the modifiers
(`padding`, `size`, `align`, …) and `layoutRoot`. ADR-0019 §6 says widgets expose the same chain, and
that the automation tree sees one widget with a modifier list, never wrapper nodes. This spec makes
every `Widget` a `LayoutElement`, so a widget tree is its own layout tree, and gives widgets with
children a default layout. A composite such as `Button` (one `Label` child, EPIC-011) then needs no
layout code of its own.

## 2. Scope
- `Widget` derives from `layout::LayoutElement`: modifiers, `measure`, `arrange`, `bounds()` and
  `contentBounds()` come from the layout engine unchanged.
- Default `measureContent` and `arrangeContent` for widgets: a **stack**. Each child gets the
  widget's content constraints and its whole content rectangle; the widget is as big as its largest
  child. A childless widget takes the minimum size it is allowed.
- Custom widgets override `measureContent` / `arrangeContent`, as built-ins will (ADR-0005
  Amendment 1).
- Laying out a tree with `layout::layoutRoot(widget, size)`.

## 3. Out of Scope
- `Row` and `Column` **widgets** (§9 Q3). `layout::Row` / `Column` own their children, so they can't
  lay out widgets the tree already owns.
- Dirty flags and cached layout: every `layoutRoot` lays out the whole tree (§9 Q4).
- Hidden or collapsed widgets.
- Calling layout from a window or frame loop (EPIC-013), and per-window roots (spec 8).
- A text-measuring widget (`Label`, EPIC-010 spec 5).
- Changing the tree during layout: undefined until traversal rules exist (specs 4–6).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/widget.hpp (changes to SPEC-0035/0036's Widget)
#include <coil/layout/layout_element.hpp>

namespace coil::core {

/// ... (SPEC-0035/0036 text) ... Every widget is a layout element (ADR-0019 §6, SPEC-0037): it has
/// a modifier chain, and is measured and arranged by the layout engine.
class Widget : public layout::LayoutElement {
public:
    // ... SPEC-0035/0036 members unchanged ...
    // Inherited from LayoutElement: setModifiers, modifiers, measure, arrange, measuredSize,
    // bounds, contentBounds.

protected:
    /// Default: stack. Measures every child with `constraints` and returns the largest width and
    /// height among them, constrained; with no children, the smallest size `constraints` allow.
    [[nodiscard]] Size measureContent(const layout::BoxConstraints& constraints) override;
    /// Default: stack. Arranges every child in the whole `contentBounds`.
    void arrangeContent(Rect contentBounds) override;
};

} // namespace coil::core
```

### 4.2 Behavioral rules
1. Every `Widget` MUST be a `layout::LayoutElement`, so `setModifiers`, `measure`, `arrange`,
   `bounds()`, `contentBounds()` and `layout::layoutRoot` work on widgets exactly as on any element
   (SPEC-0016 to SPEC-0018). Rectangles are in the root's coordinate space, in DIPs.
2. The default `measureContent` MUST measure each child, in order, with the constraints it receives,
   and return `constraints.constrain(Size{maxWidth, maxHeight})`, where the maxima are taken over
   the children's measured sizes. With no children it returns `constraints.constrain(Size{0, 0})`:
   the minimum size.
3. The default `arrangeContent` MUST arrange each child, in order, with the whole content rectangle
   it receives. A child that wants to be smaller or placed elsewhere says so with its own modifiers
   (`size`, `align`, `center`, …).
4. Parent-data modifiers on a child (`weight`) MUST NOT change the default layout (ADR-0019 §3: other
   parents ignore them).
5. A widget that overrides `measureContent` and `arrangeContent` is laid out through them, with its
   modifier chain still applied around them, exactly like a built-in (ADR-0005 Amendment 1).
6. Layout MUST use the tree as it is when layout runs: the children present, in their current order.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| Invalid modifier chain passed to `setModifiers` | The chain's error, current chain kept (SPEC-0016) |
| `layoutRoot` with a size that is not finite and ≥ 0 | InvalidArgument, nothing laid out (SPEC-0016) |
| Unbounded constraints and a childless widget | Size 0 × 0 (rule 2: the minimum) |
| A child whose own modifiers make it smaller than the content rectangle | Its modifiers place it (rule 3); the stack doesn't |

### 4.4 Threading and lifetime
Layout runs on the UI thread (ADR-0010), like every other use of the tree. `measure` and `arrange`
belong to `layout::LayoutElement`, so `core` doesn't check the thread there (§9 Q5).

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable yet. Spec 7 takes each `AutomationNode`'s bounds from `bounds()`.

## 5. Acceptance Criteria
`Probe` is a widget defined in the test, using the default layout. `Fixed` is a widget defined in the
test whose `measureContent` returns `constraints.constrain({30, 10})` and whose `arrangeContent`
does nothing.

- **AC-1** — Given a childless `Probe` with `padding(10)`, when `layoutRoot(probe, 200 × 100)` runs,
  then its bounds are (0, 0, 200, 100) and its content bounds are (10, 10, 180, 80) (rule 1).
- **AC-2** — Given a childless `Probe`, when it is measured with loose constraints up to 200 × 100,
  then it is 0 × 0; with constraints from 50 × 20 to 200 × 100, it is 50 × 20 (rule 2).
- **AC-3** — Given a `Probe` with children sized `size(60 × 30)` and `size(40 × 50)`, when it is
  measured with loose constraints up to 200 × 100, then it is 60 × 50; up to 50 × 100, it is 50 × 50
  (rule 2).
- **AC-4** — Given a root `Probe` with `padding(10)` and children A (no modifiers) and B
  (`center()` then `size(40 × 20)`), where B has a child B1, when `layoutRoot(root, 200 × 100)` runs,
  then A's bounds are (10, 10, 180, 80), B's content bounds are (80, 40, 40, 20), and B1's bounds
  are (80, 40, 40, 20) (rules 1, 3).
- **AC-5** — Given a root `Probe` with a `Fixed` child that has `center()`, when
  `layoutRoot(root, 200 × 100)` runs, then the `Fixed` child's content bounds are (85, 45, 30, 10);
  and a `Fixed` measured alone with loose constraints up to 200 × 100 is 30 × 10 (rule 5).
- **AC-6** — Given two `Probe` roots, each with a child that has `center()` then `size(40 × 20)`, one
  of them also with `weight(2)`, when both are laid out at 200 × 100, then the two children have the
  same bounds and content bounds (rule 4).
- **AC-7** — Given a `Probe` with children sized 60 × 30 and 40 × 50, when the 60 × 30 child is
  removed and the `Probe` is measured again with loose constraints up to 200 × 100, then it is
  40 × 50; when a 70 × 10 child is then inserted at index 0, it is 70 × 50 (rule 6).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `WidgetLayout.AC1_WidgetIsALayoutRoot` | unit | — | |
| AC-2 | `WidgetLayout.AC2_ChildlessWidgetTakesItsMinimum` | unit | — | |
| AC-3 | `WidgetLayout.AC3_LargestChildSizesTheStack` | unit | — | |
| AC-4 | `WidgetLayout.AC4_ChildrenFillTheContentRect` | unit | — | Nested, root coordinates |
| AC-5 | `WidgetLayout.AC5_CustomWidgetMeasuresItself` | unit | — | `Fixed` defined in the test |
| AC-6 | `WidgetLayout.AC6_StackIgnoresParentData` | unit | — | |
| AC-7 | `WidgetLayout.AC7_LayoutFollowsTreeChanges` | unit | — | |

## 7. Non-Functional Requirements
- The default layout measures each child once per `measure` and arranges it once per `arrange`.
- No allocation in the default `measureContent` / `arrangeContent`.

## 8. Architectural Impact
- Modules: `core` only (`widget.hpp`, `widget.cpp`, tests). `core` already depends on `layout`.
- Public API: `Widget` gains `layout::LayoutElement` as its base class, and the two overrides.
- New dependencies: none. `widget.hpp` now includes `coil/layout/layout_element.hpp`.
- Existing public API: SPEC-0035/0036's members unchanged. `Widget` is now also a
  `LayoutElement`, so its layout members appear in its public interface.

## 9. Open Questions
Resolved 2026-12-06: all as recommended.
- **Q1 — Is a widget a layout element?** *Recommended:* yes, by inheritance. One object per visible
  thing, as ADR-0019 §6 asks: the widget's modifiers, bounds and handle are all on the same node.
  The layout engine is reused unchanged. Alternative: each widget owns a separate layout node, which
  doubles the tree and needs keeping the two in step.
- **Q2 — The default layout.** *Recommended:* a stack (rules 2–3). Every child fills the content
  area unless its own modifiers say otherwise, and the widget is as big as its largest child. A
  composite with one child (`Button` and its `Label`) then needs no layout code, and spec 8's panels
  can be placed with `align` and `size`. This is Compose's `Box` with children stretched to the
  parent's constraints. Alternatives:
  - No default (every widget must override both functions). This forces boilerplate on every leaf.
  - Lay out no children by default. A composite would then silently have unplaced children.
- **Q3 — `Row` and `Column` widgets.** *Recommended:* not in this spec. `layout::Row` and `Column` own
  their children (`std::unique_ptr<LayoutElement>`), but widgets are owned by the tree. Widget rows
  need the flex algorithm (`detail::LinearLayout`) to work over children it doesn't own, which is a
  `layout` change. Nothing on the way to the button needs it: the button demo centres one button. It
  becomes its own spec when the first screen needs a row, probably in the `widgets` module.
- **Q4 — Dirty flags.** *Recommended:* none yet; `layoutRoot` lays out the whole tree every time.
  Milestone 2's trees are a handful of widgets. ADR-0005's dirty flags come with a performance spec
  once a real screen needs them.
- **Q5 — Thread checks in layout.** *Recommended:* none in this spec. `measure` and `arrange` are
  `layout::LayoutElement`'s non-virtual functions, and `layout` knows nothing of threads. The default
  overrides could check, but custom ones wouldn't, so the check would be patchy. Layout stays on the UI
  thread by contract (ADR-0010), like everything else that walks the tree.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0037): …`):
   - **Stubs:** `Widget` derives from `layout::LayoutElement` and declares the two overrides
     (§4.1). The stub `measureContent` returns the constraints' **maximum** (the engine turns an
     infinite one into the minimum), and the stub `arrangeContent` does nothing. Returning 0 × 0
     would not do as a stub: the engine already constrains content sizes, so it would pass AC-2 by
     itself.
   - **Tests:** `modules/core/tests/widget_layout_test.cpp` (AC-1 to AC-7), added to
     `modules/core/tests/CMakeLists.txt`. AC-6 first checks the unweighted child's content bounds
     (80, 40, 40, 20), so two unplaced children can't pass by being equal.
   - **Expected Red:**
     - AC-1 passes on the stubs: bounds, padding and `layoutRoot` are the engine's, which this spec
       reuses (rule 1). It is a guard, reported as such.
     - AC-2, AC-3, AC-7: the size is the maximum (200 × 100) instead of the children's.
     - AC-4, AC-5: children are never arranged, so their bounds are all zero.
     - AC-6: its control fails (zero content bounds).
2. **Green:** `widget.cpp`: the two overrides by rules 2–3, over `m_children` in order.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/core/include/coil/core/widget.hpp` | modify | Base class, overrides |
| `modules/core/src/widget.cpp` | modify | Stack layout |
| `modules/core/tests/widget_layout_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-7 |
| `docs/epics/EPIC-008-widget-tree.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **Float comparisons.** Every expected value is a small integer or half-integer reached by exact
  float arithmetic; the tests compare rectangles with `EXPECT_EQ`, as SPEC-0017's do.
- **Name clashes.** `LayoutElement` and `Widget` share no member names (`childCount` and friends are
  only on `Widget`), so inheriting adds no ambiguity.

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
- [x] AC-1 → `WidgetLayout.AC1_WidgetIsALayoutRoot`
- [x] AC-2 → `WidgetLayout.AC2_ChildlessWidgetTakesItsMinimum`
- [x] AC-3 → `WidgetLayout.AC3_LargestChildSizesTheStack`
- [x] AC-4 → `WidgetLayout.AC4_ChildrenFillTheContentRect`
- [x] AC-5 → `WidgetLayout.AC5_CustomWidgetMeasuresItself`
- [x] AC-6 → `WidgetLayout.AC6_StackIgnoresParentData`
- [x] AC-7 → `WidgetLayout.AC7_LayoutFollowsTreeChanges`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-05 | Spec created (Draft) | |
| 2026-12-06 | Spec and Q1–Q5 approved as recommended; implementation plan added | Emilio Pomares |
| 2026-12-06 | Implementation plan approved | Emilio Pomares |
| 2026-12-06 | Red: 6 of 7 new tests fail on assertions (full suite 324 of 330 pass). AC-2, AC-3, AC-7: size is the maximum (200 × 100 or 50 × 100) instead of the children's; AC-4, AC-5: children's bounds all zero; AC-6: its control fails. AC-1 passes on the stubs, as planned (the engine's own behavior). Also adds `coil::layout` to `core`'s CMake dependencies (allowed by `tools/layering.json`, not listed in the plan's files) | |
| 2026-12-06 | Green (`1c6b647`): 330 of 330 tests pass on `dev`, `asan` and `tsan`; `tools/check.sh` passes; tests unchanged since Red (`bcdd391`). No refactor needed | |
| 2026-12-06 | Done | |
