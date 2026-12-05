# SPEC-0035: `UiContext`, the `Widget` base and generational `WidgetHandle`s

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-05 |
| Module(s) | `coil::core` |
| Epic | [EPIC-008](../epics/EPIC-008-widget-tree.md) (spec 1) |
| Related ADRs | ADR-0005 (retained tree, handles; Amendment 1), ADR-0010 (UI-thread affinity), ADR-0013 (preconditions, death tests), ADR-0014 (continuations capture handles) |
| Depends on | EPIC-007 spec 3 (`core` exists) |

> **Scope Gate checklist**
> - [x] One concern: every widget is registered in its `UiContext` and gets a handle that resolves to it while it lives, and to nothing afterwards
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (7)
> - [x] Touches 1 module (`core`); no new dependency or layering edge
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
Code that outlives a single call (async continuations, the automation service, the focus and
hover state, commands) must refer to widgets without holding raw pointers, which dangle when a
widget is destroyed (ADR-0005, ADR-0014). This spec adds the `UiContext`, which owns a registry of
live widgets, the `Widget` base class every widget derives from, and the `WidgetHandle`: a slot and
a generation that resolves to its widget while it lives, and to nothing once it has been destroyed,
even if a new widget reuses its slot. Every later spec of the epic builds on these three types.

## 2. Scope
- `WidgetHandle`: a small value type (slot + generation); the default handle is null.
- `Widget`: the abstract base class. Constructing one registers it in a `UiContext`; destroying it
  unregisters it.
- `UiContext`: the registry. It resolves a handle to its widget, or to `nullptr` when the handle is
  null or stale, and counts live widgets.
- UI-thread affinity: the registry may be used only on the thread that created the `UiContext`
  (ADR-0010), checked with `COIL_EXPECTS` and proved by death tests (§9 Q4).

## 3. Out of Scope
- Parents, children and tree mutation (spec 2). In this spec every widget is a standalone object,
  owned by whoever created it (typically a `std::unique_ptr`).
- Layout, paint, input and automation members of `Widget` (specs 3–7). `Widget` has no virtual
  functions besides its destructor yet.
- The widget **type** registry (`WidgetTypeId` and factories, ADR-0005) (§9 Q1).
- A typed resolve (`resolve<Button>(handle)`) (§9 Q3).
- Hashing handles (`std::hash<WidgetHandle>`), until a spec needs handles as map keys.
- Dirty flags, properties, `UiDispatcher` integration, shutting down outstanding async work when a
  `UiContext` is destroyed (EPIC-009).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/include/coil/core/widget_handle.hpp
namespace coil::core {

/// Refers to a widget without owning it (ADR-0005). Resolve it with UiContext::resolve, which
/// gives nullptr once the widget is gone. Meaningful only for the UiContext that issued it.
class WidgetHandle {
public:
    /// The null handle: refers to no widget.
    constexpr WidgetHandle() noexcept = default;

    /// True for the null handle (a default-constructed one). A non-null handle may still be stale.
    [[nodiscard]] constexpr bool isNull() const noexcept;

    friend constexpr bool operator==(WidgetHandle, WidgetHandle) noexcept = default;

private:
    // Implementation-defined: a slot index and a generation (rule 3). Generation 0 means null.
};

} // namespace coil::core

// modules/core/include/coil/core/widget.hpp
namespace coil::core {

class UiContext;

/// Base class of every widget, built-in or custom (ADR-0005 Amendment 1). Construction registers
/// the widget in `context`; destruction unregisters it. Neither copyable nor movable.
class Widget {
public:
    virtual ~Widget();
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;
    Widget(Widget&&) = delete;
    Widget& operator=(Widget&&) = delete;

    /// This widget's handle, issued at construction. Never null.
    [[nodiscard]] WidgetHandle handle() const noexcept;
    /// The context this widget is registered in.
    [[nodiscard]] UiContext& context() const noexcept;

protected:
    /// Registers this widget in `context`. Precondition: called on `context`'s UI thread.
    explicit Widget(UiContext& context);
};

} // namespace coil::core

// modules/core/include/coil/core/ui_context.hpp
namespace coil::core {

/// Owns the registry of live widgets (ADR-0005) and is bound to the thread that creates it, its
/// UI thread (ADR-0010). Neither copyable nor movable. Must outlive every widget registered in it.
class UiContext {
public:
    UiContext();
    /// Precondition: no widget is registered (rule 7).
    ~UiContext();
    UiContext(const UiContext&) = delete;
    UiContext& operator=(const UiContext&) = delete;
    UiContext(UiContext&&) = delete;
    UiContext& operator=(UiContext&&) = delete;

    /// The live widget `handle` refers to, or nullptr if the handle is null or stale. The pointer
    /// is valid only until the widget is destroyed: don't store it (ADR-0005).
    /// Precondition: called on the UI thread.
    [[nodiscard]] Widget* resolve(WidgetHandle handle) const;

    /// The number of live widgets registered in this context. Precondition: on the UI thread.
    [[nodiscard]] std::size_t widgetCount() const;
};

} // namespace coil::core
```

### 4.2 Behavioral rules
1. Constructing a `Widget` (through any derived class) MUST register it in its context: its
   `handle()` is non-null, `resolve(handle())` returns that widget, and `widgetCount()` grows by 1.
2. Destroying a widget MUST unregister it: `resolve` of its handle returns `nullptr` from then on,
   and `widgetCount()` shrinks by 1. Other widgets' handles are unaffected.
3. A handle MUST NOT resolve to any widget but the one it was issued for. When a slot is reused,
   its generation changes, so a stale handle never resolves to the new widget and never compares
   equal to the new widget's handle.
4. A slot whose generation has reached its maximum MUST be retired, never reused, so generations
   don't wrap (§9 Q5).
5. The null handle MUST resolve to `nullptr`. Copies of a handle compare equal and resolve alike.
6. `Widget`'s constructor and destructor, `resolve` and `widgetCount` MUST be called on the thread
   that created the `UiContext`. A call on any other thread is a precondition violation
   (`COIL_EXPECTS`, in every build; §9 Q4).
7. Destroying a `UiContext` while widgets are still registered in it is a precondition violation:
   those widgets would unregister from a destroyed registry.
8. `Widget` MUST offer custom widgets everything built-ins get: a class defined outside `core`,
   using only its public headers, registers and resolves exactly like any other (ADR-0005
   Amendment 1).

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| `resolve` of the null handle | `nullptr` (rule 5) |
| `resolve` of a stale handle, including one whose slot was reused | `nullptr` (rules 2, 3) |
| `resolve` of a handle issued by another `UiContext` | Unspecified: `nullptr` or one of this context's widgets. Handles are only meaningful for their own context (§9 Q2) |
| Widget constructed or destroyed, `resolve` or `widgetCount` called, off the UI thread | Precondition violation (rule 6) |
| `UiContext` destroyed with live widgets | Precondition violation (rule 7) |

### 4.4 Threading and lifetime
- A `UiContext` is bound to the thread that constructs it (its UI thread). Everything in this spec
  runs on that thread (ADR-0010); other threads reach it through `UiDispatcher::post`.
- `WidgetHandle` is a plain value: it may be copied to and stored on any thread, but resolved only on
  the UI thread.
- Whoever creates a widget owns it (until spec 2 makes parents own their children). The `UiContext`
  never owns widgets; it must outlive them (rule 7).

### 4.5 Async behavior
None. (ADR-0014's continuations will capture handles; that is EPIC-009 spec 4.)

### 4.6 Automation and agent exposure
Not applicable: `Widget` gains its `AutomationNode` in spec 7. This spec gives automation the stable
handles it will refer to widgets by.

## 5. Acceptance Criteria
All use a `UiContext` and a widget class `Probe` defined in the test file, deriving from `Widget`
and using only `core`'s public headers (rule 8).

- **AC-1** — Given a context, when a default `WidgetHandle` is resolved, then it is null and resolves
  to `nullptr`, and `widgetCount()` is 0 (rule 5).
- **AC-2** — Given a context, when a `Probe` is constructed, then its handle is non-null, resolves to
  that `Probe`, its `context()` is the context, and `widgetCount()` is 1 (rules 1, 8).
- **AC-3** — Given two live `Probe`s, then their handles differ and each resolves to its own widget;
  a copy of a handle compares equal to it and resolves to the same widget (rules 1, 5).
- **AC-4** — Given two live `Probe`s, when one is destroyed, then its handle resolves to `nullptr`,
  `widgetCount()` is 1, and the other's handle still resolves to the other (rule 2).
- **AC-5** — Given a `Probe` that was destroyed, when 100 `Probe`s are then created and destroyed
  one at a time, then the first handle resolves to `nullptr` after each creation and differs from
  each new handle, and each new handle resolves to its own `Probe` while it lives (rule 3).
- **AC-6** — Given a context, when a `Probe` is constructed on another thread, then the process dies
  with a precondition failure (death test; rule 6).
- **AC-7** — Given a context with a live `Probe`, when the context is destroyed first, then the
  process dies with a precondition failure (death test; rule 7).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `WidgetRegistry.AC1_NullHandleResolvesToNothing` | unit | — | |
| AC-2 | `WidgetRegistry.AC2_ConstructionRegisters` | unit | — | `Probe` defined in the test |
| AC-3 | `WidgetRegistry.AC3_HandlesAreDistinctAndCopyable` | unit | — | |
| AC-4 | `WidgetRegistry.AC4_DestructionUnregisters` | unit | — | |
| AC-5 | `WidgetRegistry.AC5_ReusedSlotsDontResolveStaleHandles` | unit | — | With one widget alive at a time, an implementation that reuses slots reuses the same one |
| AC-6 | `WidgetRegistryDeathTest.AC6_OffThreadUseDies` | unit (death) | — | `EXPECT_DEATH(..., "precondition failed")`; the thread is joined inside the death statement |
| AC-7 | `WidgetRegistryDeathTest.AC7_ContextOutlivedByWidgetDies` | unit (death) | — | Same matcher |

## 7. Non-Functional Requirements
- `WidgetHandle` is trivially copyable and at most 8 bytes.
- `resolve` is O(1): an index and a generation compare.
- Destroyed widgets' slots are reused (except retired ones, rule 4), so the registry doesn't grow
  with create/destroy cycles.

## 8. Architectural Impact
- Modules: `core` only (three new headers, sources, tests). No new layering edge: `core` already
  depends on `foundation`.
- New public types: `WidgetHandle`, `Widget`, `UiContext`.
- New dependencies: none.
- Existing public API: unchanged.
- First death tests in the repository (ADR-0003 and ADR-0013 provide for them).

## 9. Open Questions
Resolved 2026-12-05: all as recommended.
- **Q1 — The widget type registry.** ADR-0005 also asks for a type registry (`WidgetTypeId` such as
  `"coil.Button"` and a factory per class), for serialization, remote construction and plugins. No
  spec in EPIC-008 covers it, and nothing on the way to Milestone 2 constructs widgets by name.
  *Recommended:* leave it out of this epic. It belongs with its first user (the remote or plugin
  epic), and EPIC-008's notes say so. In the epic's done-when list, "registered and used
  exactly like a built-in" then means this spec's registration (rule 8). Alternative: add it as an
  EPIC-008 spec, which takes the epic past eight specs and splits it.
- **Q2 — Handles from another context.** ADR-0005 says a handle is a slot and a generation. With
  several `UiContext`s (one per UI thread), a foreign handle could resolve to a widget of the wrong
  context. *Recommended:* follow the ADR, and document that a handle is meaningful only for its own
  context (§4.3). Adding a context tag would make the handle bigger than 8 bytes, or need a global
  counter of contexts, which CLAUDE.md §5 forbids as mutable global state.
- **Q3 — Typed resolve.** *Recommended:* not yet. Callers that need a `Button` from a handle use
  `dynamic_cast` on the `Widget*`. A `resolve<W>()` helper can come with its first user (EPIC-009
  spec 4), so its exact form is chosen by real use.
- **Q4 — Thread checks and death tests.** ADR-0010 says debug builds assert thread affinity;
  ADR-0013 says death tests check preconditions; SPEC-0024 skipped death tests. *Recommended:* check
  with `COIL_EXPECTS` in every build (the thread-id compare is negligible next to everything else a
  widget does), and add the repository's first death tests (AC-6, AC-7), since these two mistakes
  would otherwise corrupt memory silently. gtest's `threadsafe` death-test style re-runs the test
  binary for each death test, which works under ASan and TSan. Alternative: no death tests, as in
  SPEC-0024, leaving rules 6 and 7 untested.
- **Q5 — Generation width.** *Recommended:* 32-bit slot and 32-bit generation, retiring a slot after
  2³² − 1 reuses (rule 4). Retirement is not tested: it needs four billion cycles, or a test-only
  hook. It costs one compare on unregistration. Alternative: let generations wrap, accepting a
  one-in-four-billion chance that a stale handle resolves to the wrong widget.
- **Q6 — How a widget joins its context.** *Recommended:* through `Widget`'s protected constructor,
  `explicit Widget(UiContext&)`, so a custom widget is created with `std::make_unique<MyWidget>(ui,
  …)` like any class, and a widget can't exist unregistered. Alternative: a factory,
  `ui.create<MyWidget>(…)`, which lets the context control allocation later but forces every widget
  to be built through it. Spec 2 decides how children are attached either way.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0035): …`):
   - **Stubs:** the three headers complete (§4.1). `WidgetHandle` holds a `std::uint32_t` slot and
     a `std::uint32_t` generation (0 = null); `isNull()` is real (it is a value type, not behavior
     under test). `Widget`'s constructor stores the context and leaves the handle null; its
     destructor does nothing. `UiContext::resolve` returns `nullptr`, `widgetCount` returns 0, and
     neither the constructor nor the destructor checks anything.
   - **Tests:** `modules/core/tests/widget_registry_test.cpp` (AC-1 to AC-7), added to
     `modules/core/tests/CMakeLists.txt`. The death tests set
     `GTEST_FLAG_SET(death_test_style, "threadsafe")`.
   - **Expected Red:** AC-1 passes on the stubs (a null handle resolving to `nullptr` with no
     widgets is also what an empty registry does); it is a guard, not new behavior, as in earlier
     specs' controls. AC-2 to AC-5 fail on assertions (handles null, `resolve` empty, count 0).
     AC-6 and AC-7 fail because the statement doesn't die ("failed to die").
2. **Green:** `modules/core/src/{widget.cpp, ui_context.cpp}`:
   - `UiContext` holds a private registry: a `std::vector` of slots `{Widget*, generation}`, a
     free list of slot indices, the live count and the creating `std::thread::id`.
   - Registration and unregistration go through private `UiContext` members that only `Widget`
     can call, through a passkey type `WidgetRegistration` whose constructor is private to
     `Widget`'s implementation. This is `core` talking to itself, not a privilege for any widget
     class (ADR-0005 Amendment 1): custom and built-in widgets reach it identically, through
     `Widget`'s constructor.
   - Unregistration bumps the slot's generation and returns the slot to the free list, unless the
     generation reached its maximum (rule 4: retired).
   - `COIL_EXPECTS(std::this_thread::get_id() == m_uiThread)` in the four calls of rule 6;
     `COIL_EXPECTS(m_liveCount == 0)` in `~UiContext` (rule 7).
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/core/include/coil/core/{widget_handle.hpp, widget.hpp, ui_context.hpp}` | create | Public API |
| `modules/core/src/{widget.cpp, ui_context.cpp}` | create | Registry |
| `modules/core/CMakeLists.txt` | modify | New sources |
| `modules/core/tests/widget_registry_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-7 |
| `docs/epics/EPIC-008-widget-tree.md` | modify | Spec table; note on the type registry (Q1) |

### 10.3 Risks / alternatives considered
- **Death tests under the sanitizers.** The `threadsafe` style re-executes the test binary, so each
  death test runs in a fresh process; ASan and TSan support that. If TSan reports the abort itself
  as an error, the death test still sees the process die, which is what it checks.
- **AC-1 passes in Red.** It tests the null handle against an empty registry, which the stubs
  already satisfy. Reported as such rather than forced to fail.
- **Passkey vs `friend`.** A `friend class Widget` in `UiContext` would also work; the passkey keeps
  the registration functions callable only from `Widget`'s own code, and keeps them out of the
  public surface widget authors see.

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
- [x] AC-1 → `WidgetRegistry.AC1_NullHandleResolvesToNothing`
- [x] AC-2 → `WidgetRegistry.AC2_ConstructionRegisters`
- [x] AC-3 → `WidgetRegistry.AC3_HandlesAreDistinctAndCopyable`
- [x] AC-4 → `WidgetRegistry.AC4_DestructionUnregisters`
- [x] AC-5 → `WidgetRegistry.AC5_ReusedSlotsDontResolveStaleHandles`
- [x] AC-6 → `WidgetRegistryDeathTest.AC6_OffThreadUseDies`
- [x] AC-7 → `WidgetRegistryDeathTest.AC7_ContextOutlivedByWidgetDies`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-05 | Spec created (Draft) | |
| 2026-12-05 | Spec and Q1–Q6 approved as recommended; implementation plan added | Emilio Pomares |
| 2026-12-05 | Implementation plan approved | Emilio Pomares |
| 2026-12-05 | Red: 6 of 7 new tests fail (full suite 310 of 316 pass). AC-2 to AC-5 fail on assertions (handles null, `resolve` empty, count 0); AC-6 and AC-7 "failed to die". AC-1 passes on the stubs, as planned (an empty registry already resolves the null handle to `nullptr`) | |
| 2026-12-05 | Green (`2781b8b`): 316 of 316 tests pass on `dev`, `asan` and `tsan`, including both death tests; `tools/check.sh` passes; tests unchanged since Red (`cd17d80`). No refactor needed | |
| 2026-12-05 | Done | |
