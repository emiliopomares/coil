# SPEC-0039: Automation nodes: every widget describes itself, and a tree snapshot can be taken

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-07 |
| Module(s) | `coil::core` |
| Epic | [EPIC-008](../epics/EPIC-008-widget-tree.md) (spec 7) |
| Related ADRs | ADR-0015 (semantic automation tree), ADR-0005 (handles; Amendment 1), ADR-0010 (UI thread) |
| Depends on | SPEC-0036 (tree), SPEC-0037 (bounds) |

> **Scope Gate checklist**
> - [x] One concern: every widget publishes an `AutomationNode`, with a stable `AutomationId` unique in its tree, and the tree can be captured as an immutable snapshot
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (8)
> - [x] Touches 1 module (`core`); no new dependency or layering edge
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
Agents, integration tests and, later, screen readers need to know what is on screen without
guessing from pixels (ADR-0015). Every widget must therefore describe itself: what it is (role),
what it is called (name), its value, state and actions, and where it is. Each description needs an
`AutomationId` that stays the same from one frame to the next, so a test can find "the OK button"
again. This spec adds that description to every widget and a snapshot of the whole tree as plain
data. EPIC-014's `AutomationService` builds `find` and `perform` on these snapshots, and Milestone
2's "Click me" test presses the button through them.

## 2. Scope
- Value types: `AutomationRole`, `AutomationValue`, `AutomationState`, `AutomationInfo` (what a
  widget says about itself), `AutomationNode` (a snapshot entry), `AutomationId`.
- `Widget::automationInfo()`: the virtual hook a widget overrides; by default a plain group.
- `Widget::setAutomationId(segment)`: an explicit id segment.
- `AutomationId`s: a path of one segment per widget from the root, explicit or derived, unique in
  the tree.
- `Widget::automationSnapshot()`: the subtree as an immutable `AutomationNode` tree.
- Sensitive widgets never expose their value in a snapshot.

## 3. Out of Scope
- **Virtual sub-elements** (parts that aren't widgets, such as a node editor's links): proposed as a
  new EPIC-008 spec 9 (§9 Q1).
- The `AutomationService` (`find`, `perform`, versions, change events, `waitFor`): EPIC-014.
- Custom (plugin) roles (§9 Q4); the MCP server and masking in captures (ADR-0016, ADR-0017).
- Focus state: `focused` stays false until focus exists (EPIC-016 spec 5).
- Platform accessibility bridges.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/automation.hpp
namespace coil::core {

/// What a widget is (ADR-0015): a closed core set. Its text form is used in derived ids.
enum class AutomationRole : std::uint8_t {
    Group, Panel, Window, Label, Button, CheckBox, TextField, Slider,
    List, ListItem, Tree, TreeItem, Tab, Menu, MenuItem, Viewport, Image
};
/// "group", "panel", "window", "label", "button", "checkbox", "textfield", "slider", "list",
/// "listitem", "tree", "treeitem", "tab", "menu", "menuitem", "viewport", "image".
[[nodiscard]] std::string_view toString(AutomationRole role) noexcept;

/// A widget's value: none, text, a number or a boolean.
using AutomationValue = std::variant<std::monostate, std::string, double, bool>;

/// State flags (ADR-0015).
struct AutomationState {
    bool enabled = true;
    bool focused = false;
    bool selected = false;
    bool expanded = false;
    bool checked = false;
    bool busy = false;
    bool hidden = false;
    /// Its value is never exposed (rule 7).
    bool sensitive = false;
    friend bool operator==(const AutomationState&, const AutomationState&) = default;
};

/// What a widget says about itself (Widget::automationInfo).
struct AutomationInfo {
    AutomationRole role = AutomationRole::Group;
    std::string name;
    std::string description;
    AutomationValue value;
    AutomationState state;
    /// Action ids such as "press", in the order offered.
    std::vector<std::string> actions;
    friend bool operator==(const AutomationInfo&, const AutomationInfo&) = default;
};

/// A path of segments joined by '/', one per widget from the root (rule 3).
class AutomationId {
public:
    AutomationId() = default;
    [[nodiscard]] const std::string& value() const noexcept;
    friend bool operator==(const AutomationId&, const AutomationId&) = default;
    // Constructed only by the snapshot.
};

/// One widget in a snapshot. Plain data: copyable, comparable, safe to keep.
struct AutomationNode {
    AutomationId id;
    AutomationInfo info;
    /// The widget's bounds from the last layout (root coordinates, DIPs).
    Rect bounds;
    /// The widget, for routing actions to it later (EPIC-014). May be stale by the time it's used.
    WidgetHandle widget;
    /// Its children's nodes, in child order.
    std::vector<AutomationNode> children;
    friend bool operator==(const AutomationNode&, const AutomationNode&) = default;
};

} // namespace coil::core

// modules/core/include/coil/core/widget.hpp (additions to Widget)
namespace coil::core {

class Widget : public layout::LayoutElement {
public:
    // ... SPEC-0035 to SPEC-0038 members ...

    /// Sets this widget's own id segment (rule 3). Fails with InvalidArgument, keeping the current
    /// one, if `segment` is empty or contains '/' or '#'.
    [[nodiscard]] Expected<void> setAutomationId(std::string_view segment);

    /// This widget and its subtree as plain data, with ids relative to this widget as the root
    /// (rules 3–5). Precondition: on the UI thread.
    [[nodiscard]] AutomationNode automationSnapshot() const;

protected:
    /// What this widget is (ADR-0015). Default: role Group, everything else empty or default.
    /// Every widget that shows or does something overrides it.
    [[nodiscard]] virtual AutomationInfo automationInfo() const;
};

} // namespace coil::core
```

### 4.2 Behavioral rules
1. Each node's `info` MUST be what the widget's `automationInfo()` returns, except for rule 7. Its
   `bounds` are the widget's `bounds()`, and `widget` is its `handle()`.
2. A snapshot MUST contain a node for every widget in the subtree, with children in child order.
3. A node's id is the ids of its ancestors' nodes and its own **segment**, joined by `/` (the root's
   id is its segment alone). A widget's segment is its explicit one if set, otherwise derived:
   `<role>#<index>`, where `<role>` is `toString(info.role)` and `<index>` is its position among
   its parent's children (0 for the root). Example: `dialog/buttons/ok`, or `dialog/group#1/ok`.
4. Ids MUST be unique within a snapshot. When siblings have the same explicit segment, the first
   (in child order) keeps it and each later one gets `#n` appended, with n = 1, 2, … in child order.
   Derived segments can't collide with explicit ones, which may not contain `#`.
5. Ids depend only on segments, roles and child positions, never on layout: laying out again
   doesn't change them.
6. A snapshot is a value: later changes to the tree don't affect it.
7. When `info.state.sensitive` is true, the node's `value` MUST be `std::monostate`, whatever the
   widget returned (ADR-0015).
8. `automationSnapshot` MUST be called on the UI thread (`COIL_EXPECTS`, ADR-0010).

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| `setAutomationId` with an empty segment, or one containing `/` or `#` | InvalidArgument; current segment kept |
| Siblings with the same explicit segment | Later ones suffixed `#1`, `#2`, … (rule 4) |
| Widget never laid out | `bounds` all zero |
| Sensitive widget with a value | `value` is `std::monostate` (rule 7) |
| Snapshot off the UI thread | Precondition violation (rule 8) |

### 4.4 Threading and lifetime
UI thread only. The snapshot is plain data and may be kept or sent to any thread. Its handles may
go stale; resolving them is the reader's job (SPEC-0035).

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
This spec is the foundation of agent exposure. No MCP exposure yet (ADR-0016).

| AutomationId pattern | Role | Name source | Value | Actions | Sensitive? |
|----------------------|------|-------------|-------|---------|------------|
| explicit segment or `<role>#<index>`, joined by `/` | widget's `automationInfo()` (default `group`) | widget | widget (hidden if sensitive) | widget | widget's state flag |

## 5. Acceptance Criteria
`Probe` is a test widget with the default `automationInfo()`. `Knob` is a test widget returning
role `Slider`, name `"Volume"`, description `"Master volume"`, value `0.5`, state
`{enabled, selected}` and actions `{"increment", "decrement"}`; it can be made sensitive.

- **AC-1** — Given a childless `Probe` laid out at 200 × 100, when it is snapshotted, then the node
  has id `group#0`, role `Group`, empty name and description, value `monostate`, default state, no
  actions, bounds (0, 0, 200, 100), the probe's handle, and no children (rules 1, 3).
- **AC-2** — Given a `Knob`, when it is snapshotted, then the node's `info` equals what `Knob`
  returns, field by field (rule 1).
- **AC-3** — Given a root `Probe` with explicit segment `dialog`, holding a `Probe` `buttons` that
  holds a `Probe` `ok`, when snapshotted, then the ids are `dialog`, `dialog/buttons` and
  `dialog/buttons/ok`, nested in that order (rules 2, 3).
- **AC-4** — Given a root `Probe` `dialog` with children: an unnamed `Probe`, an unnamed `Knob`
  holding a `Probe` `ok`, and a `Probe` `ok`, when snapshotted, then the children's ids are, in
  order, `dialog/group#0`, `dialog/slider#1` and `dialog/ok`, and the grandchild's is
  `dialog/slider#1/ok` (rule 3).
- **AC-5** — Given a root `Probe` `dialog` with three children all named `ok`, when snapshotted, then
  their ids are `dialog/ok`, `dialog/ok#1` and `dialog/ok#2`; and `setAutomationId` with `""`,
  `"a/b"` or `"a#1"` fails with InvalidArgument and leaves the widget's id as it was (rule 4, §4.3).
- **AC-6** — Given a laid-out tree with explicit and derived ids, when it is laid out again at a
  different size and snapshotted, then every id is unchanged and the bounds reflect the new layout;
  and a snapshot taken before a child is removed still holds that child's node afterwards (rules 5,
  6).
- **AC-7** — Given a sensitive `Knob` whose value is `0.5`, when it is snapshotted, then its value is
  `monostate`, and the rest of its `info` is unchanged (rule 7).
- **AC-8** — Given a `Probe`, when `automationSnapshot` is called on another thread, then the process
  dies with a precondition failure (death test; rule 8).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `AutomationSnapshot.AC1_DefaultNode` | unit | — | |
| AC-2 | `AutomationSnapshot.AC2_WidgetDescribesItself` | unit | — | `Knob` defined in the test |
| AC-3 | `AutomationSnapshot.AC3_ExplicitIdsFormAPath` | unit | — | |
| AC-4 | `AutomationSnapshot.AC4_DerivedSegments` | unit | — | |
| AC-5 | `AutomationSnapshot.AC5_IdsAreUniqueAndValidated` | unit | — | |
| AC-6 | `AutomationSnapshot.AC6_IdsSurviveLayoutAndSnapshotsAreValues` | unit | — | |
| AC-7 | `AutomationSnapshot.AC7_SensitiveValueIsHidden` | unit | — | |
| AC-8 | `AutomationSnapshotDeathTest.AC8_OffThreadSnapshotDies` | unit (death) | — | |

## 7. Non-Functional Requirements
- One traversal per snapshot; one `automationInfo()` call per widget.

## 8. Architectural Impact
- Modules: `core` only (new `automation.hpp` / `automation.cpp`; `widget.hpp` / `widget.cpp`).
- New public types: those in §4.1, `Widget::setAutomationId`, `automationSnapshot`,
  `automationInfo`.
- New dependencies: none.
- Existing public API: unchanged.

## 9. Open Questions
Resolved 2026-12-07: all as recommended. Virtual sub-elements are EPIC-008 spec 9, after Milestone 2.
- **Q1 — Split out virtual sub-elements.** EPIC-008 spec 7 also lists virtual sub-elements. With
  them, this spec passes 8 acceptance criteria. Nothing on the way to Milestone 2 needs them (they
  serve the node editor). *Recommended:* move them to a new EPIC-008 spec 9, "Virtual automation
  sub-elements", Planned, depending on this spec. EPIC-008 then has six live specs (1–4, 7, 9)
  and is done when spec 9 is; whether spec 9 runs before or after Milestone 2 is your call
  (I'd recommend after). Alternative: drop them from EPIC-008 and add them to EPIC-012 or a node
  editor epic.
- **Q2 — One segment per widget, even unnamed ones.** *Recommended:* yes (rule 3). Skipping
  unnamed widgets would give prettier ids (`dialog/ok` through an unnamed row), but two unnamed rows
  each holding an `ok` would then collide, and unique ids would need a second rule. Naming the
  widgets a test cares about, and their containers, gives readable ids anyway.
- **Q3 — Derived segments from role and position.** *Recommended:* `<role>#<index>` (`button#2`).
  There is no type name to use (the type registry was deferred, SPEC-0035 Q1), and the role is
  what a reader would call it. The index changes if earlier siblings are inserted or removed, so
  derived ids are only as stable as the tree; widgets that must be found reliably get explicit ids.
- **Q4 — Roles as a closed enum.** *Recommended:* the ADR's core set as an enum now; plugins' custom
  roles (namespaced strings) come with the first plugin that needs one. Alternative: a
  string-backed role type now, which costs validation rules no one uses yet.
- **Q5 — Value type.** *Recommended:* `variant<monostate, string, double, bool>`: enough for labels,
  text fields, sliders and checkboxes. Ranges (min/max/step) come with the slider widget.
- **Q6 — Duplicate explicit segments.** *Recommended:* suffix later duplicates (`ok#1`) rather than
  fail. The tree changes at runtime and siblings can end up with the same name through no single
  call's fault; aborting or failing the snapshot would make automation brittle. The suffix keeps ids
  unique, and the first `ok` keeps its id.
- **Q7 — Default `automationInfo`.** ADR-0015 calls semantic info mandatory. *Recommended:* a
  default (role `Group`) rather than a pure virtual. A pure virtual would break every existing test
  widget (SPEC-0035 to SPEC-0038 tests are frozen), and containers that only group things are
  correctly described as groups. Built-in widget specs define their own info (the template's DoD
  requires it).

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0039): …`):
   - **Stubs:** `automation.hpp` complete (§4.1); `AutomationId` gets a private constructor from a
     string, with `Widget` as its only friend (only snapshots make ids). In `automation.cpp`,
     `toString` returns `""`. In `widget.cpp`, the default `automationInfo()` returns
     `AutomationInfo{}` (the spec's defaults; it is data, not behavior under test),
     `setAutomationId` succeeds without storing anything, and `automationSnapshot` returns an empty
     `AutomationNode{}`.
   - **Tests:** `modules/core/tests/automation_snapshot_test.cpp` (AC-1 to AC-8), added to
     `modules/core/tests/CMakeLists.txt`. AC-7 checks the `Knob`'s name before its value, so an
     empty node can't pass by having no value.
   - **Expected Red:** all 8 fail on assertions: ids empty, `info` default, bounds zero, handle null,
     no children (AC-1 to AC-7; AC-5's invalid segments are accepted), and AC-8 "failed to die".
2. **Green:**
   - `automation.cpp`: `toString` for every role.
   - `widget.cpp`: `setAutomationId` validates and stores an `std::optional<std::string>` segment.
     `automationSnapshot` checks the thread, then builds the node tree recursively. A parent
     computes its children's segments in child order (explicit, or `<role>#<index>`), counting
     explicit segments seen so far to add `#n` to repeats (rule 4), and passes each child its id
     prefix. Rule 7 clears the value of sensitive nodes.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/core/include/coil/core/automation.hpp`, `src/automation.cpp` | create | Types, `toString` |
| `modules/core/include/coil/core/widget.hpp`, `src/widget.cpp` | modify | Hook, segment, snapshot |
| `modules/core/CMakeLists.txt` | modify | New source |
| `modules/core/tests/automation_snapshot_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-8 |
| `docs/epics/EPIC-008-widget-tree.md` | modify | Spec table (spec 9 added) |

### 10.3 Risks / alternatives considered
- **`double` in `AutomationValue` compared with `==`.** The tests compare values the widget returned
  unchanged (0.5, exactly representable), so equality is exact.
- **Recursion depth.** The snapshot recurses once per tree level, like `paintTree`; editor trees are
  tens of levels deep at most.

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
- [x] AC-1 → `AutomationSnapshot.AC1_DefaultNode`
- [x] AC-2 → `AutomationSnapshot.AC2_WidgetDescribesItself`
- [x] AC-3 → `AutomationSnapshot.AC3_ExplicitIdsFormAPath`
- [x] AC-4 → `AutomationSnapshot.AC4_DerivedSegments`
- [x] AC-5 → `AutomationSnapshot.AC5_IdsAreUniqueAndValidated`
- [x] AC-6 → `AutomationSnapshot.AC6_IdsSurviveLayoutAndSnapshotsAreValues`
- [x] AC-7 → `AutomationSnapshot.AC7_SensitiveValueIsHidden`
- [x] AC-8 → `AutomationSnapshotDeathTest.AC8_OffThreadSnapshotDies`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-07 | Spec created (Draft) | |
| 2026-12-07 | Spec and Q1–Q7 approved as recommended; implementation plan added | Emilio Pomares |
| 2026-12-07 | Implementation plan approved | Emilio Pomares |
| 2026-12-07 | Red: 8 of 8 new tests fail on assertions (full suite 336 of 344 pass). AC-1 to AC-7: ids empty, info default, bounds zero, handle null, no children; AC-5's invalid segments accepted; AC-6 and AC-7 fail on their controls; AC-8 "failed to die" | |
| 2026-12-07 | Green (`0e7a26e`): 344 of 344 tests pass on `dev`, `asan` and `tsan`; `tools/check.sh` passes; tests unchanged since Red (`06cd16c`). Each widget computes its own segment, so `automationInfo()` is called once per widget (§7) | |
| 2026-12-07 | Done | |
