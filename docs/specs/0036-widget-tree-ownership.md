# SPEC-0036: Widget tree: parents own children; adding, inserting, removing and detaching

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-05 |
| Module(s) | `coil::core` |
| Epic | [EPIC-008](../epics/EPIC-008-widget-tree.md) (spec 2) |
| Related ADRs | ADR-0005 (parents own children; Amendment 1: composition through the public tree API), ADR-0010 (UI-thread affinity), ADR-0013 (preconditions, death tests) |
| Depends on | SPEC-0035 (`UiContext`, `Widget`, `WidgetHandle`) |

> **Scope Gate checklist**
> - [x] One concern: widgets form a tree in which each parent owns its children, and the tree can be changed; destroying a widget destroys its subtree, whose handles go stale
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (7)
> - [x] Touches 1 module (`core`); no new dependency or layering edge
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
A retained UI is a tree: a window holds panels, a panel holds rows, a button holds its label
(ADR-0005). Each parent owns its children, so destroying a panel destroys everything in it, and
every handle to those widgets goes stale. Composite widgets (a `Button` holding a `Label`) and
applications build trees through the same public API (ADR-0005 Amendment 1), and later specs walk
it: layout (spec 3), paint (spec 4), hit testing and focus (specs 5–6), automation (spec 7). This
spec adds the ownership and the operations that change the tree.

## 2. Scope
- `Widget` owns an ordered list of children; each child knows its parent.
- Appending and inserting a child, removing (destroying) one, and detaching one to move it
  elsewhere.
- Reading the tree: `parent()`, `childCount()`, `childAt(index)`.
- Destruction order of a subtree (rule 6).
- Preconditions for invalid mutations, proved by death tests.

## 3. Out of Scope
- A root widget owned by the `UiContext`, and binding a tree to a window (§9 Q2). Top-level
  widgets are owned by whoever created them, as in SPEC-0035.
- Changing the tree while it is being walked (during layout, paint or intent routing). Specs 4–6
  define what traversals allow; deferred destruction, if needed, comes with them.
- Dirty flags when the tree changes (spec 3 onwards).
- Reordering children in place (`moveChild`); detaching and re-inserting does the same (§9 Q3).
- Automation change events (`nodeAdded`/`nodeRemoved`, spec 7 and the `AutomationService`).
- Iterating children as a range (§9 Q5).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/widget.hpp (additions to SPEC-0035's Widget)
namespace coil::core {

class Widget {
public:
    // ... SPEC-0035 members ...

    /// Appends `child` as the last child and takes ownership of it. Returns the child.
    /// Preconditions: on the UI thread; `child` is not null and belongs to this widget's context.
    template <std::derived_from<Widget> W>
    W& addChild(std::unique_ptr<W> child);

    /// Inserts `child` before the child at `index` (`index == childCount()` appends) and takes
    /// ownership of it. Returns the child.
    /// Preconditions: as addChild; `index <= childCount()`.
    template <std::derived_from<Widget> W>
    W& insertChild(std::size_t index, std::unique_ptr<W> child);

    /// Destroys `child` and its whole subtree (rule 6). Their handles go stale.
    /// Preconditions: on the UI thread; `child.parent() == this`.
    void removeChild(Widget& child);

    /// Detaches `child` (with its subtree) and gives up ownership of it. Nothing is destroyed;
    /// every handle in the subtree still resolves. The child has no parent until it is added again.
    /// Preconditions: as removeChild.
    [[nodiscard]] std::unique_ptr<Widget> takeChild(Widget& child);

    /// The parent, or nullptr for a top-level widget.
    [[nodiscard]] Widget* parent() const noexcept;
    /// The number of children.
    [[nodiscard]] std::size_t childCount() const noexcept;
    /// The child at `index`, in order. Precondition: `index < childCount()`.
    [[nodiscard]] Widget& childAt(std::size_t index) const;

private:
    // Non-template implementation that addChild and insertChild forward to.
    Widget& insertOwned(std::size_t index, std::unique_ptr<Widget> child);
};

} // namespace coil::core
```

### 4.2 Behavioral rules
1. `addChild` and `insertChild` MUST make the parent own `child`: `child.parent()` is the parent, and
   the child appears in `childAt` at the given position (the end for `addChild`). Children after it
   move up by one. They return a reference to the same object they were given.
2. A child MUST keep its handle when it is added, inserted, detached or re-added: the tree doesn't
   change identities.
3. `removeChild` MUST destroy the child and every descendant. Afterwards their handles resolve to
   `nullptr`, `widgetCount()` has shrunk by the size of the subtree, and the remaining children keep
   their relative order.
4. `takeChild` MUST detach the child without destroying anything: it returns the child, whose
   `parent()` is `nullptr`; the subtree below it is unchanged, and every handle in it still
   resolves.
5. Destroying a widget by any means (removal, destroying its parent, or its owner releasing a
   top-level widget) MUST destroy its subtree, as `removeChild` does.
6. Destruction order: the widget's own (derived) destructor runs first, while its children still
   exist. Then the widget is unregistered, so its handle no longer resolves, and its children are
   destroyed one by one, **last child first**, each detached before it is destroyed. A widget being
   destroyed therefore never sees a half-destroyed ancestor: in its destructor its `parent()` is
   `nullptr` and its ancestors' handles are stale.
7. Every function in §4.1 that changes the tree MUST be called on the context's UI thread (ADR-0010).
8. Each precondition in §4.1 and §4.3 is checked with `COIL_EXPECTS` in every build.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| `addChild` / `insertChild` with a null `child` | Precondition violation |
| `addChild` / `insertChild` with a child from another `UiContext` | Precondition violation |
| `insertChild` with `index > childCount()` | Precondition violation |
| `removeChild` / `takeChild` of a widget that is not a child of this one | Precondition violation |
| `childAt` with `index >= childCount()` | Precondition violation |
| Any mutation off the UI thread | Precondition violation (rule 7) |
| A widget made a child of itself or of its own descendant | Impossible: only a widget without a parent, held by a `std::unique_ptr`, can be added, and none of the tree's widgets is held that way |

### 4.4 Threading and lifetime
- UI thread only (rule 7). Reads (`parent`, `childCount`, `childAt`) are also UI-thread only, but
  not checked: they are hot in traversals and touch only the widget itself.
- A parent owns its children through `std::unique_ptr`. `takeChild` hands ownership back to the
  caller. Top-level widgets are owned by their creator, and must still be destroyed before their
  `UiContext` (SPEC-0035 rule 7).

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable yet: spec 7 publishes the tree as `AutomationNode`s, following this spec's parent and
child order.

## 5. Acceptance Criteria
All use `Probe` widgets defined in the test (public headers only). A `Probe` can record its
destruction in a shared log, noting whether its `parent()` was null and which handles still
resolved.

- **AC-1** — Given a parent, when a `Probe` is added, then `addChild` returns that same `Probe`, its
  `parent()` is the parent, `childCount()` is 1, `childAt(0)` is the child, and its handle is the one
  it had before (rules 1, 2).
- **AC-2** — Given a parent with children A and C, when B is inserted at 1, D at 3 (the end) and E
  at 0, then `childAt` gives E, A, B, C, D (rule 1).
- **AC-3** — Given a parent with children A, B and C, where B has a child B1 with a child B2, when B
  is removed, then B, B1 and B2 no longer resolve, `widgetCount()` dropped by 3, and the children
  are A, C, both still resolving (rule 3).
- **AC-4** — Given parents P and Q, where P has children A and B and B has a child B1, when B is taken
  from P and added to Q, then nothing was destroyed (`widgetCount()` unchanged), B resolves to B
  between the two calls with `parent()` null, and afterwards P's children are A, Q's are B, and B
  still owns B1 (rules 2, 4).
- **AC-5** — Given a top-level P with children A and B, where B has a child B1, when P is destroyed,
  then the destructors ran in the order P, B, B1, A; in each child's destructor `parent()` was null
  and every ancestor's handle was stale; and afterwards `widgetCount()` is 0 (rules 5, 6).
- **AC-6** — Given a parent, when it is given a null child, a child from another context, an insert
  index past the end, a `removeChild` or `takeChild` of a widget that isn't its child, or a
  `childAt` past the end, then each dies with a precondition failure (death tests; rule 8).
- **AC-7** — Given a parent and a child created on the UI thread, when the child is added on another
  thread, then the process dies with a precondition failure (death test; rule 7).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `WidgetTree.AC1_AddChildTakesOwnership` | unit | — | |
| AC-2 | `WidgetTree.AC2_InsertChildKeepsOrder` | unit | — | |
| AC-3 | `WidgetTree.AC3_RemoveChildDestroysSubtree` | unit | — | |
| AC-4 | `WidgetTree.AC4_TakeChildMovesSubtree` | unit | — | |
| AC-5 | `WidgetTree.AC5_DestructionOrder` | unit | — | `Probe` destructor log |
| AC-6 | `WidgetTreeDeathTest.AC6_InvalidMutationsDie` | unit (death) | — | One `EXPECT_DEATH` per case, `"precondition failed"` |
| AC-7 | `WidgetTreeDeathTest.AC7_OffThreadMutationDies` | unit (death) | — | Thread joined inside the death statement |

## 7. Non-Functional Requirements
- `childAt`, `parent` and `childCount` are O(1). `addChild` is amortized O(1); `insertChild`,
  `removeChild` and `takeChild` are O(number of siblings).
- No allocation per child beyond the parent's vector of `std::unique_ptr`s.

## 8. Architectural Impact
- Modules: `core` only (`widget.hpp` and `widget.cpp`; tests).
- New public API: the members in §4.1. `UiContext` gains `isUiThread()` (§9 Q6).
- New dependencies: none.
- Existing public API: SPEC-0035's API unchanged; `Widget`'s destructor now destroys its children.

## 9. Open Questions
Resolved 2026-12-05: all as recommended.
- **Q1 — Detaching (`takeChild`).** The epic asks only for adding and removing. *Recommended:*
  include `takeChild`. Moving a subtree without destroying it keeps its handles, focus and state,
  which docking (moving a panel between tab stacks) and drag-and-drop reordering need, and it costs
  one rule and one AC. Alternative: leave it to the docking epic.
- **Q2 — Who owns the root.** *Recommended:* no root in `UiContext` yet; top-level widgets belong to
  their creator. A window's root will be bound when a spec first draws a tree into a window
  (spec 8, the example), and an application may have several roots (one per window). Alternative:
  `UiContext` owns a single root now, which presumes one window per context.
- **Q3 — Removing by reference.** *Recommended:* `removeChild(Widget&)` and `takeChild(Widget&)`,
  with "is my child" as a precondition. Code holding a handle resolves it first, which also handles
  the stale case explicitly. Alternatives: by index (`removeChildAt`), or by handle with a
  `bool`/`Expected` result for stale handles, which hides programming errors as runtime results.
- **Q4 — Destruction order (rule 6).** *Recommended:* derived destructor first, then unregister, then
  children last first, each detached before it dies, so no destructor can reach a half-destroyed
  ancestor through `parent()` or a handle. Last-first mirrors how C++ destroys members.
  Alternative: children first (before the parent's own destructor), which lets a parent's
  destructor no longer see its children.
- **Q5 — Reading children.** *Recommended:* `childCount()` and `childAt(i)` only, for now. A range
  (`children()`) would expose the container type or need a custom view; it can come when a traversal
  (spec 3 or 4) shows the shape it needs.
- **Q6 — Thread check from `Widget`.** `Widget`'s mutations need to check the UI thread, which only
  `UiContext` knows. *Recommended:* a public `[[nodiscard]] bool UiContext::isUiThread() const`,
  which other `core` code and applications can use too (for example to assert before touching the
  tree). Alternative: another passkey-protected function, keeping it out of the public surface.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0036): …`):
   - **Stubs:** `widget.hpp` complete (§4.1), with the templates in the header: they check
     `child != nullptr`, keep the raw pointer, forward to `insertOwned`, and return the child
     (no downcast). `UiContext::isUiThread()` declared, stubbed to return `true`. In `widget.cpp`:
     - `insertOwned` appends the child to the vector (so it is owned and freed, keeping ASan
       quiet) and ignores the index; it neither sets the parent nor checks anything.
     - `parent()` returns `nullptr`, `childCount()` returns 0, `childAt()` returns `*this`.
     - `removeChild` does nothing; `takeChild` returns `nullptr`.
     - The destructor is SPEC-0035's: the children die afterwards, first to last, with the vector.
   - **Tests:** `modules/core/tests/widget_tree_test.cpp` (AC-1 to AC-7), added to
     `modules/core/tests/CMakeLists.txt`. In every death statement, contexts are declared before
     widgets, so nothing but the intended precondition can fail (a stub that doesn't die must not
     trip SPEC-0035's "context outlived" check by accident).
   - **Expected Red:** all 7 fail on assertions:
     - AC-1, AC-2: `parent()` null, count 0, `childAt` gives the parent itself, order ignored.
     - AC-3: the removed subtree still resolves and the count is unchanged.
     - AC-4: `takeChild` returns null (the test asserts non-null before using it).
     - AC-5: the destruction order is P, A, B, B1 instead of P, B, B1, A.
     - AC-6, AC-7: "failed to die". The null-child case dies in Red too, from the template's real
       check; the other five cases fail to die, so the test still fails.
2. **Green:** `widget.cpp` and `ui_context.cpp`:
   - `isUiThread()` compares thread ids; SPEC-0035's internal check uses it.
   - `insertOwned`: checks the thread, the context and the index, sets the child's parent and
     inserts it at `index`.
   - `removeChild` / `takeChild`: check the thread and that `child.parent() == this`, find it
     (linear), move its `unique_ptr` out of the vector, clear its parent; `removeChild` then
     destroys it.
   - `~Widget`: unregister, then pop children from the back one at a time, clearing each parent
     before destroying it (rule 6).
   - `childAt` checks the index.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/core/include/coil/core/widget.hpp` | modify | Tree API |
| `modules/core/include/coil/core/ui_context.hpp` | modify | `isUiThread()` |
| `modules/core/src/widget.cpp`, `src/ui_context.cpp` | modify | Implementation |
| `modules/core/tests/widget_tree_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-7 |
| `docs/epics/EPIC-008-widget-tree.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **The null-child check sits in the header template.** It must run before the pointer is read, and
  the template reads it to return the child without a downcast (clang-tidy forbids
  `static_cast` downcasts). One `COIL_EXPECTS` in a header is acceptable; the rest stay in the
  source file.
- **A Red death test passing for the wrong reason.** Mitigated by the declaration order above, and
  by matching `"precondition failed"` only.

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
- [x] AC-1 → `WidgetTree.AC1_AddChildTakesOwnership`
- [x] AC-2 → `WidgetTree.AC2_InsertChildKeepsOrder`
- [x] AC-3 → `WidgetTree.AC3_RemoveChildDestroysSubtree`
- [x] AC-4 → `WidgetTree.AC4_TakeChildMovesSubtree`
- [x] AC-5 → `WidgetTree.AC5_DestructionOrder`
- [x] AC-6 → `WidgetTreeDeathTest.AC6_InvalidMutationsDie`
- [x] AC-7 → `WidgetTreeDeathTest.AC7_OffThreadMutationDies`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-05 | Spec created (Draft) | |
| 2026-12-05 | Spec and Q1–Q6 approved as recommended; implementation plan added | Emilio Pomares |
| 2026-12-05 | Implementation plan approved | Emilio Pomares |
| 2026-12-05 | Red: 7 of 7 new tests fail on assertions (full suite 316 of 323 pass). AC-1, AC-2: `parent()` null, count 0, order ignored; AC-3: removed subtree still resolves; AC-4: `takeChild` returns null; AC-5: order P, A, B, B1 with ancestors still registered; AC-6: five of six cases fail to die (the null child dies from the template's real check, as planned); AC-7: fails to die. Stub change from the plan: the destructor stub destroys children first to last before unregistering, because libc++'s vector already destroys elements last first, which made the plan's stub pass AC-5 by accident. Tests unaffected | |
| 2026-12-05 | Green (`8c4d45a`): 323 of 323 tests pass on `dev`, `asan` and `tsan`; `tools/check.sh` passes; tests unchanged since Red (`50b9565`). No refactor needed | |
| 2026-12-05 | Done | |
