# SPEC-0045: `coil::core_testing`: a shared `RecordingWidget` and intent builders for widget tests

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-07 |
| Module(s) | `coil::core` (its test-support library `modules/core/testing/`) |
| Epic | — (standalone; workflow speed-up D, agreed 2026-12-07) |
| Related ADRs | ADR-0003 (test-support libraries in `modules/<m>/testing/`), ADR-0007 (intents) |
| Depends on | SPEC-0041–0044 (routing, `Reply`, the current `Intent` alternatives) |

> **Scope Gate checklist**
> - [x] One concern: a reusable test widget that records the intents it receives and answers with configured replies, plus builders for the intents tests send
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (7)
> - [x] Touches 1 module (`core`, test support only); no new layering edge
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: Q1–Q5 resolved as recommended)

---

## 1. Problem / Motivation
SPEC-0041 to 0044 each wrote their own `Recorder` widget, `Delivery` log entry, intent-name table
and intent builders: four slightly different copies, and the intent-name tables silently print "?"
when `Intent` grows. Every coming widget, the window's input pipeline (EPIC-013), the automation
service (EPIC-014) and the button (EPIC-011) need the same tools. One tested copy in
`coil::core_testing`, the library ADR-0003 already foresees for `core`, makes each new test file
cheaper and keeps them consistent.

## 2. Scope
- New test-support library `coil::core_testing` (`modules/core/testing/`), linked only by tests.
- `RecordingWidget`: records each intent it receives into a shared log; answers with a default
  reply or a per-intent-type reply; runs an optional per-type action; can ignore intent types.
- `Delivery` (one log entry) with equality and a readable `operator<<`; `DeliveryLog`.
- `intentName(const Intent&)`: the name of every `Intent` alternative, checked at compile time to
  cover them all.
- `addRecordingChild`: adds a `RecordingWidget` child with a modifier chain.
- Intent builders: `pointerMove`, `pointerDown`, `pointerUp`, `scrollAt`.

## 3. Out of Scope
- Migrating the existing test files (SPEC-0041–0044): they are tested and stay as they are; new
  tests use the library.
- Ready-made trees or fixtures (each test's tree is specific to its criteria).
- Test support for other modules.
- Any change to production code in `core`.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/core/testing/include/coil/core/testing/recording_widget.hpp
namespace coil::core::testing {

/// The name of `intent`'s alternative ("PointerDown", …). Covers every alternative: the header
/// fails to compile (static_assert) if `Intent` gains one without a name.
[[nodiscard]] std::string_view intentName(const Intent& intent);

/// One delivery to a RecordingWidget.
struct Delivery {
    std::string receiver;      ///< The receiving widget's name.
    std::string_view type;     ///< intentName() of the intent.
    std::uint64_t pointer = 0; ///< The intent's pointer id, or 0 if it carries none.
    WidgetHandle target;       ///< RoutedIntent::target().
    friend bool operator==(const Delivery&, const Delivery&) = default;
    /// "{receiver, type, P<pointer>}": readable GoogleTest failure output.
    friend std::ostream& operator<<(std::ostream& os, const Delivery& delivery);
};
using DeliveryLog = std::vector<Delivery>;

/// A widget that records every intent it receives into `log` and answers with configured replies.
class RecordingWidget final : public Widget {
public:
    /// `log` must outlive the widget.
    RecordingWidget(UiContext& context, std::string name, DeliveryLog& log);

    [[nodiscard]] const std::string& name() const noexcept;
    /// The reply to intents with no per-type reply (initially unhandled).
    void setDefaultReply(Reply reply);
    /// The reply to intents of type `IntentType`, replacing any earlier one for that type.
    template <typename IntentType> void setReply(Reply reply);
    /// Runs `action` after logging an intent of type `IntentType` and before replying. The action
    /// may destroy this widget; nothing of it is touched afterwards.
    template <typename IntentType> void setAction(std::function<void()> action);
    /// Intents of these types are answered unhandled, without logging or actions.
    template <typename... IntentTypes> void ignore();

    [[nodiscard]] Reply onIntent(const RoutedIntent& event) override;
};

/// Adds a RecordingWidget child to `parent` with `chain`, and returns it. Precondition: `chain` is
/// accepted by setModifiers (COIL_EXPECTS).
RecordingWidget& addRecordingChild(Widget& parent, std::string name, DeliveryLog& log,
                                   layout::ModifierChain chain = {});

/// Intent builders: default window; buttons are Primary; a scroll is one step down.
[[nodiscard]] Intent pointerMove(platform::PointerId pointer, Point position);
[[nodiscard]] Intent pointerDown(platform::PointerId pointer, Point position);
[[nodiscard]] Intent pointerUp(platform::PointerId pointer, Point position);
[[nodiscard]] Intent scrollAt(Point position);

} // namespace coil::core::testing
```

### 4.2 Behavioral rules
1. Each intent delivered to a `RecordingWidget` and not ignored appends one `Delivery` to its log:
   its name, `intentName`, the intent's pointer id (0 for intents without one) and the target.
2. The reply is the per-type reply for the intent's type if one was set (the latest), otherwise the
   default reply (initially unhandled).
3. A per-type action runs after the log entry is appended and before the reply is returned; the
   reply is chosen before the action runs, so an action that destroys the widget is safe.
4. Ignored types return unhandled with no log entry and no action.
5. `intentName` returns a distinct, non-empty name for every alternative of `Intent`.
6. The builders return the named alternative with the given pointer and position, the default
   window, `PointerButton::Primary`, and for `scrollAt` deltas (0, 1).
7. `Delivery`'s `operator<<` writes `{receiver, type, P<pointer>}`.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| `setReply<T>` twice for the same type | The latest wins (rule 2) |
| An action destroys the widget | Its chosen reply is still returned; nothing of it is touched (rule 3, ASan) |
| `addRecordingChild` with a chain `setModifiers` rejects | Precondition violation |

### 4.4 Threading and lifetime
UI thread only, like every widget. The log must outlive its widgets.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable (test support).

## 5. Acceptance Criteria
Tests use an `IntentRouter` over a root `RecordingWidget` R with children made by
`addRecordingChild`, laid out at 200 × 100.

- **AC-1** — Given R ⊃ A (A centred 100 × 50) and A handles `PointerDown`, when `pointerDown(P1,
  (100, 50))` is routed, then the log is exactly one `Delivery{"A", "PointerDown", 1, A}` (hover
  intents ignored by both), and the router returns handled (rules 1, 2).
- **AC-2** — Given A's default reply is handled and its `PointerMove` reply unhandled, when a move
  and a down are routed over A, then the move bubbles to R and the down stops at A; after
  `setReply<PointerMove>(handled)` the next move stops at A (rule 2).
- **AC-3** — Given A's `PointerDown` action removes A from R and A handles downs, when a down is
  routed over A, then the log is `{A, PointerDown}` only, the router returns handled, and R has no
  children (rule 3, ASan).
- **AC-4** — Given A ignores `PointerEnter`, `PointerLeave` and `PointerDown`, has a `PointerDown`
  action, and handles everything, when a down is routed over A, then A logs nothing, its action does
  not run, and the down bubbles to R (rule 4).
- **AC-5** — `intentName` of one value of each `Intent` alternative gives 12 distinct non-empty
  names, among them "Activate", "PointerDown", "FocusLost" (rule 5).
- **AC-6** — `pointerMove`, `pointerDown`, `pointerUp` with P2 and (3, 4) and `scrollAt((3, 4))`
  equal the corresponding alternatives built by hand as rule 6 describes (rule 6).
- **AC-7** — Streaming `Delivery{"A", "PointerUp", 2, {}}` gives `{A, PointerUp, P2}` (rule 7).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `RecordingWidget.AC1_LogsEachDelivery` | unit | — | |
| AC-2 | `RecordingWidget.AC2_DefaultAndPerTypeReplies` | unit | — | |
| AC-3 | `RecordingWidget.AC3_ActionMayDestroyTheWidget` | unit | — | ASan preset |
| AC-4 | `RecordingWidget.AC4_IgnoredTypesAreInvisible` | unit | — | |
| AC-5 | `RecordingWidget.AC5_EveryIntentHasAName` | unit | — | |
| AC-6 | `RecordingWidget.AC6_IntentBuilders` | unit | — | |
| AC-7 | `RecordingWidget.AC7_DeliveryPrintsReadably` | unit | — | |

## 7. Non-Functional Requirements
- Header plus one source file; no dependency beyond `coil::core` (no GoogleTest in the library, so
  any test framework can use it).

## 8. Architectural Impact
- Modules: `core` only: new `modules/core/testing/` (header, source), a `coil_core_testing` target in
  `modules/core/CMakeLists.txt`, its test in `modules/core/tests/`.
- New dependencies: none (`coil::core_testing` links `coil::core`, like `platform_testing` links
  `platform`).
- ADR-0003: Amendment 1 (Q2).

## 9. Open Questions
Resolved 2026-12-07: all as recommended; ADR-0003 Amendment 1 written (Q2).
- **Q1 — Leave the existing test files alone.** *Recommended:* yes; they are tested, and migrating
  them is churn that touches tests of done specs. New tests use the library.
- **Q2 — ADR-0003 wording.** ADR-0003 describes `modules/<m>/testing/` as holding fakes of ports.
  *Recommended:* a one-line amendment to ADR-0003 saying the testing libraries also hold test
  doubles of extension points (such as widgets) and shared test builders. Alternative: just note it
  in this spec.
- **Q3 — Types, not strings, select replies and actions.** *Recommended:*
  `setReply<PointerMove>(…)` (a typo fails to compile), unlike the old copies' string names.
- **Q4 — Builders without a window.** *Recommended:* the default `WindowId`, as every test so far
  uses; tests needing a window build the intent by hand.
- **Q5 — Not a "routine" spec.** It touches an ADR (Q2), so it takes the two approvals: this spec,
  then its plan.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0045): …`):
   - **Library skeleton:** `modules/core/testing/include/coil/core/testing/recording_widget.hpp`
     complete (§4.1), with the `static_assert` that `intentName`'s table covers
     `std::variant_size_v<Intent>`; `modules/core/testing/src/recording_widget.cpp`; target
     `coil_core_testing` (alias `coil::core_testing`) in `modules/core/CMakeLists.txt`, as
     `platform_testing` is.
   - **Written in full** (plumbing the tests stand on, not behaviour under test): the constructor,
     `name()`, and `addRecordingChild`.
   - **Stubs:** `intentName` returns ""; `operator<<` writes nothing; `onIntent` logs nothing and
     returns unhandled; `setDefaultReply`, `setReply`, `setAction`, `ignore` store nothing; the
     builders return `Activate{}`.
   - **Tests:** `modules/core/tests/recording_widget_test.cpp` (AC-1 to AC-7); `coil_add_tests(core
     …)` gains the file and `DEPENDS coil::core_testing`.
   - **Expected Red:** all 7 fail on assertions: empty logs and unhandled results (AC-1 to AC-3);
     AC-4's "A logs nothing" and "action doesn't run" would pass against the stub, so it fails on
     its positive check, R logging the down that bubbled to it; empty names (AC-5); wrong builder
     alternatives (AC-6); an empty stream (AC-7).
2. **Green:** `recording_widget.cpp` and the header's private part:
   - A compile-time index of an intent type in `Intent` (fold over the alternatives), so the
     templates store per-index: `std::array<std::optional<Reply>, N>` replies,
     `std::array<std::function<void()>, N>` actions, `std::array<bool, N>` ignored; the templates
     forward to private non-template setters taking the index.
   - `onIntent`: ignored → unhandled; append the `Delivery` (pointer id read with a `requires`
     check on `.pointer`); choose the reply; copy and run the action; return the reply.
   - `intentName`: a `constexpr std::array` of the 12 names indexed by `intent.index()`.
   - Builders and `operator<<` as rules 6 and 7.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan` (no threaded code: no `tsan`, §6).

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/core/testing/include/coil/core/testing/recording_widget.hpp`, `testing/src/recording_widget.cpp` | create | The library |
| `modules/core/CMakeLists.txt` | modify | `coil_core_testing` target |
| `modules/core/tests/recording_widget_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-7 |
| `docs/adr/0003-testing-strategy.md` | modify | Amendment 1 (done with approval) |

### 10.3 Risks / alternatives considered
- **`tools/check_layering.py` and the new `testing/` directory:** `platform/testing` and
  `render/testing` already pass it, so `core/testing` including only `coil/core` and its
  dependencies should too; Red runs the layering gate to confirm.
- **clang-tidy on the library:** it is linted like module code (naming, `[[nodiscard]]`,
  include-cleaner); the stubs are linted in Red so Green starts clean.

## 11. Definition of Done
- [x] Red phase: all new tests shown failing on assertions (output recorded in the Change Log)
- [x] Green phase: tests unchanged since the Red commit (`git diff <red> HEAD -- ':(glob)**/tests/**'` empty)
- [x] Full test suite passes
- [x] `clang-format` and `clang-tidy` clean; no new `NOLINT`
- [x] Builds with warnings-as-errors (verified locally on macOS arm64: `dev`, `asan`; no threaded code, so no `tsan` run (§6); the other CI targets run on push)
- [x] Sanitizer presets pass
- [x] Every AC ticked below with its proving test
- [x] Public API documented (Doxygen comments on new public declarations)

### AC verification
- [x] AC-1 → `RecordingWidget.AC1_LogsEachDelivery`
- [x] AC-2 → `RecordingWidget.AC2_DefaultAndPerTypeReplies`
- [x] AC-3 → `RecordingWidget.AC3_ActionMayDestroyTheWidget`
- [x] AC-4 → `RecordingWidget.AC4_IgnoredTypesAreInvisible`
- [x] AC-5 → `RecordingWidget.AC5_EveryIntentHasAName`
- [x] AC-6 → `RecordingWidget.AC6_IntentBuilders`
- [x] AC-7 → `RecordingWidget.AC7_DeliveryPrintsReadably`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-07 | Spec created (Draft) | |
| 2026-12-07 | Q1–Q5 resolved as recommended; ADR-0003 Amendment 1; Status → Approved | Emilio Pomares |
| 2026-12-07 | Red: 7/7 new tests fail on assertions (`dev`: 383 of 390 pass; layering gate passes with `core/testing`). AC-1 to AC-4: empty logs and unhandled results (AC-4 on R's expected log entry); AC-5: empty names; AC-6: builders return `Activate`; AC-7: empty stream. | — |
| 2026-12-07 | Green: 390 of 390 pass on `dev` and `asan` (no threaded code, no `tsan`, §6); `tools/check.sh` passes; tests unchanged since the Red commit. Close: every AC ticked; Status → Done (reported with Green, CLAUDE.md §1). | — |
