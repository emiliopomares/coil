# SPEC-0034: Text measurement for layout: a single line's size and baseline

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-05 |
| Module(s) | `coil::render` |
| Epic | [EPIC-010](../epics/EPIC-010-text.md) (spec 4) |
| Related ADRs | ADR-0006 and ADR-0019 (measure and arrange, `BoxConstraints`), ADR-0009 (text behind ports) |
| Depends on | SPEC-0031 (text ports, `FakeTextEngine`) |

> **Scope Gate checklist**
> - [x] One concern: how much room a single line of text needs, and where its baseline sits, so layout can size it
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria
> - [x] Touches 1 module (`render`); no new dependency
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
Layout sizes every element by measuring it (ADR-0019): `measureContent` returns the size its
content needs. For text that size comes from shaping (the run's advance) and the font's vertical
metrics (the line height). Widgets also need the baseline, to draw the run at the right height,
and the shaped run itself, so they don't shape twice. This spec adds one function that gives all
three for a single line. `Label` (spec 5) will call it from its `measureContent` and draw the run
it returns.

## 2. Scope
- `MeasuredText`: a single line's size in DIPs, its baseline, and its shaped run.
- `measureText(shaper, font, size, text)`.

## 3. Out of Scope
- A `LayoutElement` for text, and `Label` itself: spec 5, once EPIC-008 settles how widgets take
  part in layout (§9 Q1).
- Line breaking, wrapping, multiple lines, ellipsis (EPIC-010 non-goals).
- Ink bounds (glyphs that overhang their advance, such as italics) (§9 Q3).
- Rounding sizes to whole pixels (§9 Q6).
- Caching measurements.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/render/include/coil/render/text_measure.hpp
namespace coil::render {

/// A single line of text, measured for layout (SPEC-0034).
struct MeasuredText {
    /// width = the run's advance; height = ascent + descent + lineGap (the line height). DIPs.
    Size size;
    /// From the top of `size` down to the baseline: lineGap / 2 + ascent (half the gap above,
    /// half below, as CSS does). DIPs.
    float baseline = 0.0F;
    /// The shaped text, to draw with Painter::drawGlyphRun at (left, top + baseline).
    ShapedRun run;

    friend bool operator==(const MeasuredText&, const MeasuredText&) = default;
};

/// Shapes `utf8` with `font` at `size` DIPs and measures it as one line. Fails with the shaper's
/// error: NotFound for an unknown font, InvalidArgument for an invalid size or text.
[[nodiscard]] Expected<MeasuredText> measureText(const TextShaper& shaper, FontId font, float size,
                                                 std::string_view utf8);

} // namespace coil::render
```

### 4.2 Behavioral rules
1. `run` is exactly what `shaper.shape(font, size, utf8)` returns.
2. `size.width` is `run.advance`. `size.height` is `ascent + descent + lineGap` from
   `shaper.metrics(font, size)`.
3. `baseline` is `lineGap / 2 + ascent`.
4. Empty text gives width 0 and the full line height and baseline. An empty line keeps its height,
   so an empty label doesn't collapse its row.
5. The result depends only on the shaper's results, so it inherits their properties: no dependence
   on display scale, and linear in size (SPEC-0031 rules 4, 5 and 8).

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| Unknown font | NotFound (from the shaper) |
| Size not finite and > 0 | InvalidArgument (from the shaper) |
| Text that is not valid UTF-8 | InvalidArgument (from the shaper) |
| Empty text | Success: width 0, line height, baseline (rule 4) |

### 4.4 Threading and lifetime
Whatever thread may use the shaper (one at a time, SPEC-0031 §4.4). The result is a plain value.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable.

## 5. Acceptance Criteria
All use a `FakeTextEngine` font `{advance 0.5, ascent 0.8, descent 0.2, lineGap 0.1}`.

- **AC-1** — Given the font at size 10, when `"Hello"` is measured, then the size is 25 × 11, the
  baseline is 8.5, and the run equals `shape(font, 10, "Hello")` (rules 1–3).
- **AC-2** — Given the font at size 10, when `""` is measured, then the size is 0 × 11, the baseline
  is 8.5, and the run has no glyphs (rule 4).
- **AC-3** — Given the font, when `"Hello"` is measured at sizes 10 and 20, then every size and the
  baseline at 20 are twice those at 10 (rule 5).
- **AC-4** — Given the engine, when measuring with an unknown font, a size of 0 or NaN, or the
  invalid UTF-8 `"\xFF"`, then each fails with NotFound, InvalidArgument and InvalidArgument
  respectively (§4.3).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `MeasureText.AC1_SizeBaselineAndRun` | unit | `FakeTextEngine` | Exact values |
| AC-2 | `MeasureText.AC2_EmptyTextKeepsLineHeight` | unit | `FakeTextEngine` | |
| AC-3 | `MeasureText.AC3_LinearInSize` | unit | `FakeTextEngine` | |
| AC-4 | `MeasureText.AC4_ShaperErrorsPropagate` | unit | `FakeTextEngine` | |

## 7. Non-Functional Requirements
- One `shape` and one `metrics` call per measurement; no caching (out of scope).

## 8. Architectural Impact
- Modules: `render` only (new header and source).
- New public types: `MeasuredText`, `measureText`.
- New dependencies: none.
- Existing public API: unchanged.

## 9. Open Questions
Resolved 2026-12-05: all as recommended.
- **Q1 — A function, not a layout element.** *Recommended:* a function in `render` that any
  element's `measureContent` can call. A text `LayoutElement` would need both `layout` and
  `render`, which puts it in `core`, whose widget design (EPIC-008) doesn't exist yet. `Label`
  (spec 5) becomes that element, once EPIC-008 decides how widgets take part in layout.
- **Q2 — Line height and baseline.** *Recommended:* line height = ascent + descent + line gap, with
  half the gap above the text and half below (rule 3), as CSS does. Text then centres in its line
  box whatever the font's line gap. The alternative, ignoring the line gap, packs lines tighter
  than the font designer intended.
- **Q3 — Width from advances.** *Recommended:* width = the run's advance, as every toolkit uses for
  layout. Glyphs that overhang their advance (italic `f`, some accents) may be clipped by a pixel or
  two at a label's edge. Ink bounds would need a new shaper call and can come later if labels look
  clipped.
- **Q4 — Return the run.** *Recommended:* yes, so `Label` shapes once per text or font change and
  draws the run it measured. Without it, it would shape twice: once to measure, once to draw.
- **Q5 — Empty text.** *Recommended:* it keeps the line height (rule 4), so an empty label holds its
  place in a row or column.
- **Q6 — No rounding.** *Recommended:* sizes stay as fractional DIPs, like every other layout size.
  The renderer already snaps glyphs to pixels (SPEC-0033 rule 4).

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0034): …`):
   - **Stubs:** `text_measure.hpp` complete, and a `measureText` that returns an empty
     `MeasuredText{}` as a success without calling the shaper.
   - **Tests:** `modules/render/tests/measure_text_test.cpp` (AC-1 to AC-4), added to
     `modules/render/tests/CMakeLists.txt`.
   - **Expected Red:** all 4 tests fail on assertions:
     - AC-1 and AC-2: the size, baseline and run are zero or empty.
     - AC-3: its positive control fails. It checks the size at 10 is 25 × 11 before comparing it
       with the size at 20, so two zero results can't pass.
     - AC-4: the errors come back as successes.
2. **Green:** `src/text_measure.cpp`: call `shape`, then `metrics`, returning the first error; then
   fill in the size, baseline and run by rules 1–3.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/render/include/coil/render/text_measure.hpp` | create | `MeasuredText`, `measureText` |
| `modules/render/src/text_measure.cpp` | create | Implementation |
| `modules/render/CMakeLists.txt` | modify | New source |
| `modules/render/tests/measure_text_test.cpp`, `tests/CMakeLists.txt` | create / modify | AC-1 to AC-4 |
| `docs/epics/EPIC-010-text.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **Float arithmetic in AC-1.** `0.1F × 10 / 2 + 0.8F × 10` is not exactly 8.5 in `float`. The tests
  compare with `EXPECT_FLOAT_EQ` (4 ULPs), which is exact for practical purposes and tolerates the
  representation of 0.1 and 0.8.
- **Order of the shaper calls.** `shape` runs first, so an invalid text and an invalid size both
  report the shaper's error in the order of SPEC-0031 §4.3 (font, then size, then text).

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
- [x] AC-1 → `MeasureText.AC1_SizeBaselineAndRun`
- [x] AC-2 → `MeasureText.AC2_EmptyTextKeepsLineHeight`
- [x] AC-3 → `MeasureText.AC3_LinearInSize`
- [x] AC-4 → `MeasureText.AC4_ShaperErrorsPropagate`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-05 | Spec created (Draft) | |
| 2026-12-05 | Spec and Q1–Q6 approved as recommended; implementation plan added | Emilio Pomares |
| 2026-12-05 | Implementation plan approved | Emilio Pomares |
| 2026-12-05 | Red: 4 of 4 new tests fail on assertions (full suite 305 of 309 pass). AC-1, AC-2: size, baseline and run empty; AC-3: its control (width 25 at size 10) fails; AC-4: errors come back as successes | |
| 2026-12-05 | Green (`25daddc`): 309 of 309 tests pass on `dev`, `asan` and `tsan`; `tools/check.sh` passes; tests unchanged since Red (`1f73d64`). No refactor needed | |
| 2026-12-05 | Done | |
