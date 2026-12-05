# SPEC-0033: Glyph runs in the `DrawList`; the software renderer draws them through a glyph cache

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-05 |
| Module(s) | `coil::render` (`DrawGlyphRun`, `Painter::drawGlyphRun`), `backends/render_software` |
| Epic | [EPIC-010](../epics/EPIC-010-text.md) (spec 3) |
| Related ADRs | ADR-0009 (glyph runs in the `DrawList`; text behind ports), ADR-0009 Amendment 1 (software renderer), ADR-0017 (capture) |
| Depends on | SPEC-0031 (text ports, `FakeTextEngine`), SPEC-0021 (software rasterizer) |

> **Scope Gate checklist**
> - [x] One concern: shaped text travels through the `DrawList` and the software renderer turns it into pixels
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria
> - [x] Touches 2 modules (`render`, `render_software`); no new dependency or layering edge
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
Text can be shaped (SPEC-0031, SPEC-0032), but nothing draws it. ADR-0009 says the `DrawList` carries
glyph runs, by font id and positioned glyphs, so widgets record text like any other shape and
renderers turn it into pixels. This spec adds that command, records it through the `Painter`, and
teaches the software renderer to draw it. The renderer gets glyph bitmaps from an injected
`FontRasterizer` and caches them, so a frame redrawn with the same text doesn't rasterize again.

## 2. Scope
- `DrawGlyphRun`: a new `DrawCommand` holding a baseline origin, a `ShapedRun` and a colour.
- `Painter::drawGlyphRun`.
- `SoftwareRenderBackend`:
  - a constructor taking a `const FontRasterizer&` and a glyph cache budget;
  - drawing glyph runs with the existing coverage, clip and blending rules (SPEC-0021);
  - a glyph cache, least recently used first out, bounded by bytes.
- `rasterize` (internal) reports errors, so a glyph failure can fail `submit`.

## 3. Out of Scope
- Measurement (spec 4), `Label` (spec 5), the example and FreeType golden images (spec 6).
- Sub-pixel glyph positioning: pen positions are rounded to whole pixels (rule 5).
- Gradient-filled text, outlines, shadows, decorations (underline, strikethrough).
- Gamma-correct or linear-light blending of coverage (SPEC-0021 rule 5 blending applies as is).
- A texture atlas. Packing glyphs into one texture is a GPU-backend concern; the software
  renderer's equivalent is a cache of glyph bitmaps (§9 Q3).
- Changes to the `RenderBackend` port or its contract suite. The recording backend records glyph
  runs as data, unchanged.
- Transforms (EPIC-012).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/render/include/coil/render/draw_list.hpp (additions)
namespace coil::render {

/// Draws `run`'s glyphs in `color`: glyph i is drawn with its pen at `origin + glyphs[i].position`.
/// `origin` is the start of the baseline, in DIPs (ADR-0009).
struct DrawGlyphRun {
    Point origin;
    ShapedRun run;
    Color color;

    friend bool operator==(const DrawGlyphRun&, const DrawGlyphRun&) = default;
};

using DrawCommand =
    std::variant<FillRect, FillRoundedRect, StrokeBorder, PushClip, PopClip, DrawGlyphRun>;

} // namespace coil::render

// modules/render/include/coil/render/painter.hpp (addition)
class Painter {
public:
    /// Records a DrawGlyphRun. Skipped if `run` has no glyphs, its size is not finite and > 0, or
    /// `origin` is not finite.
    void drawGlyphRun(Point origin, const ShapedRun& run, Color color);
};

// backends/render_software/include/coil/render_software/software_render_backend.hpp (additions)
namespace coil::render_software {

/// Default glyph cache budget: 8 MiB of coverage.
inline constexpr std::size_t kDefaultGlyphCacheBytes = std::size_t{8} * 1024 * 1024;

class SoftwareRenderBackend final : public render::RenderBackend {
public:
    /// A renderer without text: frames with glyph runs fail to submit (rule 8).
    SoftwareRenderBackend(); // defined out of line: it owns the cache through a pointer
    /// A renderer that draws glyph runs with `glyphs`, caching up to `glyphCacheBytes` of glyph
    /// coverage. Precondition: `glyphs` outlives the renderer.
    explicit SoftwareRenderBackend(const render::FontRasterizer& glyphs,
                                   std::size_t glyphCacheBytes = kDefaultGlyphCacheBytes);
    // ... existing members unchanged ...
};

} // namespace coil::render_software
```

### 4.2 Behavioral rules
**`render`**
1. `drawGlyphRun` appends `DrawGlyphRun{origin, run, color}` (a copy of the run), unless it is
   skipped (§4.1). It never fails, like the rest of the `Painter`.
2. A `DrawGlyphRun` is plain data like every command: copyable, comparable, and recorded by
   `RecordingRenderBackend` unchanged.

**`render_software`** (SPEC-0021 rules 1–8 still apply)
3. **Glyph size.** Each glyph of a run is rasterized at `pixelSize = run.size × scale`, so text is
   rasterized at the target's resolution, not scaled from a lower one.
4. **Placement.** For glyph i, the pen in pixels is `(origin + glyphs[i].position) × scale`. The
   bitmap's top-left pixel is at `(round(pen.x) + left, round(pen.y) − top)`. `round` rounds halves
   away from zero, as `std::round` does.
5. **Coverage.** Bitmap pixel coverage `c` (0–255) gives that target pixel a coverage of `c / 255`,
   multiplied by the clip coverage (SPEC-0021 rule 4). It is blended with `color` by SPEC-0021
   rule 5. Bitmap pixels outside the target are ignored.
6. **Cache.**
   - The renderer keeps the bitmaps it rasterizes, keyed by (font, glyph, pixel size).
   - A cached glyph is not rasterized again while it is in the cache.
   - The cache holds at most `glyphCacheBytes` bytes of coverage (`width × height` per bitmap).
     When adding a bitmap would go over, the least recently used bitmaps are evicted first.
   - A bitmap larger than the whole budget is drawn but not cached.
   - The cache is shared by all targets of the renderer.
7. **Errors.** If the rasterizer fails for a glyph, `submit` fails with that error. The back
   buffer's content is then unspecified, and the front buffer is unchanged (it changes only on
   `present`).
8. **No rasterizer.** A renderer built without a `FontRasterizer` fails `submit` with Unavailable
   for any frame that contains a `DrawGlyphRun`, without drawing that frame. Frames without glyph
   runs behave as before.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| `drawGlyphRun` with no glyphs, a size that is not finite and > 0, or a non-finite origin | Skipped (nothing recorded) |
| Frame with glyph runs, renderer without a rasterizer | `submit` fails with Unavailable; nothing drawn (rule 8) |
| The rasterizer fails for a glyph (unknown font, unknown glyph, …) | `submit` fails with the rasterizer's error (rule 7) |
| An empty bitmap (a space) | Nothing drawn; the next glyph's position already includes its advance |
| Glyph partly or fully outside the target or the clip | Clipped (rule 5) |
| A colour with components outside [0, 1] | Clamped (SPEC-0021 rule 5) |
| `glyphCacheBytes` of 0 | Valid: nothing is cached and every glyph is rasterized each time |

### 4.4 Threading and lifetime
- UI thread, as for all `RenderBackend` calls. The cache is owned by the renderer and dies with it.
- The `FontRasterizer` is borrowed and must outlive the renderer (precondition). It is called only
  from inside `submit`.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable: rendering only. Text is exposed through widgets' automation nodes (spec 5).

## 5. Acceptance Criteria
All software-renderer ACs use a `FakeTextEngine` font `{advance 0.5, ascent 0.8, descent 0.2}`
(solid boxes), an opaque black background `FillRect` over the whole target, and opaque white
glyphs, unless stated otherwise. Expected pixels are worked out by hand.

- **AC-1** — Given a `Painter`, when `drawGlyphRun` is called with a run of glyphs and with each
  degenerate input of §4.3, then exactly one `DrawGlyphRun` is recorded, equal to its inputs; and a
  frame containing it, submitted to `RecordingRenderBackend`, is recorded unchanged (rules 1, 2).
- **AC-2** — Given a 40×30 target at scale 1, when `"AB"` shaped at size 10 is drawn at origin
  (2, 20), then pixels x ∈ [2, 12), y ∈ [12, 22) are white and every other pixel is black: two 5×10
  boxes side by side, tops 8 pixels above the baseline (rules 3–5).
- **AC-3** — Given the same frame on a 40×30 target at scale 2, then the white pixels are
  x ∈ [4, 24), y ∈ [24, 44): glyphs rasterized at pixel size 20 (10×20 boxes), not 10-pixel boxes
  scaled up (rule 3).
- **AC-4** — Given scale 1, when `"A A"` (with a space) at size 10 is drawn at origin (2.4, 20.6),
  then the pen is rounded to (2, 21): white pixels are x ∈ [2, 7) and x ∈ [12, 17), for
  y ∈ [13, 23), and the space draws nothing (rule 4, §4.3).
- **AC-5** — Given a glyph run in colour (1, 0, 0, 0.5) over the black background, and a second run
  under a clip covering only the left 2 pixels of its first glyph, then the first run's pixels are
  the SPEC-0021 rule 5 blend (128, 0, 0, 255), and the clipped run draws only inside the clip
  (rule 5).
- **AC-6** — Given a renderer with a counting `FontRasterizer` (a test decorator over
  `FakeTextEngine`):
  - Submitting `"AAB"` twice rasterizes exactly 2 glyphs.
  - After resizing the target to scale 2, the next submit rasterizes 2 more.
  - With a budget of 60 bytes (one 5×10 bitmap is 50 bytes), submitting `"AB"` twice rasterizes 4
    times: each glyph evicts the other.
  - With a budget of 0, it rasterizes 4 times too, and the pixels are the same as with a cache
    (rule 6).
- **AC-7** — Given a frame whose glyph run uses a `FontId` the rasterizer doesn't know, when it is
  submitted, then `submit` fails with NotFound, and the front buffer captured afterwards is the
  previously presented frame (rule 7).
- **AC-8** — Given a default-constructed renderer, when a frame with a glyph run is submitted, then
  it fails with Unavailable; a frame of shapes still submits and draws as before (rule 8).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `Painter.AC1_DrawGlyphRunRecordsOrSkips` | unit | `RecordingRenderBackend` | In `modules/render/tests` |
| AC-2 | `SoftwareText.AC2_GlyphBoxesAtTheirPositions` | unit | `FakeTextEngine` | Exact pixels |
| AC-3 | `SoftwareText.AC3_GlyphsRasterizedAtTargetScale` | unit | `FakeTextEngine` | |
| AC-4 | `SoftwareText.AC4_PenRoundedToWholePixels` | unit | `FakeTextEngine` | |
| AC-5 | `SoftwareText.AC5_GlyphsBlendAndClip` | unit | `FakeTextEngine` | |
| AC-6 | `SoftwareText.AC6_GlyphCacheReusesAndEvicts` | unit | counting decorator over `FakeTextEngine` | |
| AC-7 | `SoftwareText.AC7_RasterizerErrorFailsSubmit` | unit | `FakeTextEngine` | |
| AC-8 | `SoftwareText.AC8_NoRasterizerFailsGlyphFrames` | unit | — | |

## 7. Non-Functional Requirements
- **Memory:** the glyph cache is bounded by its budget (default 8 MiB).
- **Performance:** no budget yet (EPIC-015 ADR E). Drawing a cached glyph does no allocation.
- **ABI:** adding a `DrawCommand` alternative is ABI-relevant for backends (ADR-0009). The only
  backends are `render_software` and `RecordingRenderBackend`, both updated here.

## 8. Architectural Impact
- Modules: `render` (`draw_list.hpp` includes `text.hpp`; `Painter`), `render_software` (renderer,
  rasterizer, cache).
- New public API: `DrawGlyphRun`, `Painter::drawGlyphRun`, the `SoftwareRenderBackend` constructor,
  `kDefaultGlyphCacheBytes`.
- New dependencies: none. `render_software` already depends on `render`, where `FontRasterizer` lives.
- Existing public API: `DrawCommand` gains an alternative. Code that visits `DrawCommand` exhaustively
  must handle it. In the tree that's the software rasterizer, which this spec updates; the recording
  backend only stores commands. `SoftwareRenderBackend()` keeps working.

## 9. Open Questions
Resolved 2026-12-05: all as recommended.
- **Q1 — Colour, not `Paint`.** *Recommended:* `DrawGlyphRun` takes a `Color`. Gradient-filled text is
  rare in editors, and the software renderer doesn't draw gradients yet (SPEC-0021 rule 6). It can
  become a `Paint` later if needed.
- **Q2 — How the renderer gets glyphs.** *Recommended:* a `const FontRasterizer&` passed to its
  constructor, borrowed, so the app shares one engine between shaping and rendering, as SPEC-0031
  Q2 intends. A renderer without one keeps today's default constructor.
- **Q3 — "Atlas" means a cache here.** *Recommended:* the software renderer caches bitmaps keyed by
  (font, glyph, pixel size), least recently used first out, bounded by bytes. Packing into one
  texture only pays off for GPU backends, whose atlas is planned with ADR B (EPIC-015). The EPIC-010
  table's wording "glyph atlas in the software renderer" is changed to "glyph cache" when this spec
  is approved.
- **Q4 — Pixel snapping.** *Recommended:* round each glyph's pen to whole pixels (rule 4). Baselines
  stay crisp, at the cost of uneven spacing of up to half a pixel, the usual trade-off without
  sub-pixel positioning (out of scope, SPEC-0031).
- **Q5 — Failures.** *Recommended:* a glyph failure fails the whole `submit` (rule 7), and so does a
  frame with text sent to a renderer without a rasterizer (rule 8). Silently skipping text would
  hide a misconfigured app; a failed submit leaves the last presented frame on screen.
- **Q6 — Cache budget.** *Recommended:* 8 MiB by default, configurable through the constructor.
  That's about 20,000 glyphs at 20 px, enough for an editor at two display scales.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0033): …`):
   - **Stubs:**
     - `DrawGlyphRun` and the extended `DrawCommand` (complete: they are data).
     - `Painter::drawGlyphRun` records nothing.
     - The software rasterizer gets a `DrawGlyphRun` overload that draws nothing.
     - The new `SoftwareRenderBackend` constructor ignores its arguments, and
       `kDefaultGlyphCacheBytes` is defined.
   - **Tests:**
     - AC-1 in `modules/render/tests/painter_test.cpp`.
     - AC-2 to AC-8 in a new `backends/render_software/tests/software_text_test.cpp`, with a
       counting `FontRasterizer` decorator over `FakeTextEngine` defined in that file.
     - `backends/render_software/tests/CMakeLists.txt` adds the source and links
       `coil::render_testing` (for `FakeTextEngine`).
   - **Expected Red:** all 8 tests fail on assertions.
     - AC-1: nothing is recorded.
     - AC-2 to AC-5: no white or red pixels are drawn.
     - AC-6: the rasterizer count is 0, not 2.
     - AC-7 and AC-8: `submit` succeeds.
     - The parts that hold against the stub (AC-6's equal pixels with a budget of 0, AC-8's shapes
       frame) are paired with parts that fail, so no test passes as a whole.
2. **Green:**
   - **`Painter::drawGlyphRun`:** the skip checks, then append.
   - **`src/glyph_cache.{hpp,cpp}`:** a `GlyphCache` holding entries in a `std::list`, most
     recently used first, indexed by a `std::map` keyed on (font id, glyph id, pixel size). It
     tracks total bytes and evicts from the back.
     - `lookup(rasterizer, font, glyph, pixelSize)` returns `Expected<const GlyphBitmap*>`, valid
       until the next lookup.
     - A bitmap larger than the budget is kept in a one-entry side slot, so it can be drawn
       without being cached.
   - **`rasterize`:**
     - It returns `Expected<void>` and takes an optional glyph source (the cache plus the
       rasterizer).
     - `drawCommand(DrawGlyphRun)` places each bitmap by rules 3 and 4 and blends each pixel with
       the existing `blend`, times the clip coverage.
     - The first glyph error stops the frame and is returned.
   - **`SoftwareRenderBackend::submit`:** if there's no rasterizer, check the frame for a
     `DrawGlyphRun` and fail with Unavailable before drawing (rule 8). Otherwise rasterize with the
     cache and return its result.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `modules/render/include/coil/render/draw_list.hpp` | modify | `DrawGlyphRun`, `DrawCommand` |
| `modules/render/include/coil/render/painter.hpp`, `src/painter.cpp` | modify | `drawGlyphRun` |
| `modules/render/tests/painter_test.cpp` | modify | AC-1 |
| `backends/render_software/include/coil/render_software/software_render_backend.hpp` | modify | Constructor, budget constant, cache member |
| `backends/render_software/src/software_render_backend.cpp` | modify | Rule 8 check; pass the cache |
| `backends/render_software/src/rasterizer.{hpp,cpp}` | modify | `Expected<void>`; glyph drawing |
| `backends/render_software/src/glyph_cache.{hpp,cpp}` | create | Least-recently-used cache, bounded by bytes |
| `backends/render_software/CMakeLists.txt` | modify | New source |
| `backends/render_software/tests/{software_text_test.cpp, CMakeLists.txt}` | create / modify | AC-2 to AC-8 |
| `docs/epics/EPIC-010-text.md` | modify | Spec table ("glyph cache", Q3) |

### 10.3 Risks / alternatives considered
- **Exact float keys.** The cache key uses the pixel size as a `float`. The same run at the same
  scale gives the same value, so hits are exact. Sizes that differ only by float noise would be
  separate entries, which costs memory but never gives a wrong bitmap.
- **A pointer into the cache.** `lookup` returns a pointer that the next lookup may invalidate. Each
  glyph is drawn before the next lookup, and `glyph_cache.hpp` documents this.
- **Exhaustive visits of `DrawCommand`.** Every `std::visit` over it must handle the new
  alternative. In the tree, only the software rasterizer does, and the compiler enforces it.
- **Alternative: the cache keyed in an `std::unordered_map`.** Rejected for now: `std::map` needs no
  hash for the float in the key, and iteration order never matters.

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
- [x] AC-1 → `Painter.AC1_DrawGlyphRunRecordsOrSkips`
- [x] AC-2 → `SoftwareText.AC2_GlyphBoxesAtTheirPositions`
- [x] AC-3 → `SoftwareText.AC3_GlyphsRasterizedAtTargetScale`
- [x] AC-4 → `SoftwareText.AC4_PenRoundedToWholePixels`
- [x] AC-5 → `SoftwareText.AC5_GlyphsBlendAndClip`
- [x] AC-6 → `SoftwareText.AC6_GlyphCacheReusesAndEvicts`
- [x] AC-7 → `SoftwareText.AC7_RasterizerErrorFailsSubmit`
- [x] AC-8 → `SoftwareText.AC8_NoRasterizerFailsGlyphFrames`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-05 | Spec created (Draft) | |
| 2026-12-05 | Spec and Q1–Q6 approved as recommended; EPIC-010 wording changed to "glyph cache" (Q3). Implementation plan added | Emilio Pomares |
| 2026-12-05 | Implementation plan approved | Emilio Pomares |
| 2026-12-05 | Red: 8 of 8 new tests fail on assertions (full suite 297 of 305 pass). AC-1: nothing recorded; AC-2 to AC-5: glyph pixels black (e.g. "100 pixels differ"); AC-6: 0 rasterizations; AC-7: its positive control (the presented glyph) is not drawn; AC-8: submit succeeds without a rasterizer. Test name note: `Painter.AC1_…` sits beside SPEC-0019's `Painter.AC2_…` to `AC7_…`, with a comment saying which spec it belongs to | |
| 2026-12-05 | §4.1: the default constructor and the destructor are defined out of line, because the renderer holds its glyph cache through a `std::unique_ptr` to a private type. No behavioural change | Emilio Pomares |
| 2026-12-05 | Green (`3998f40`): 305 of 305 tests pass on `dev`, `asan` and `tsan`; `tools/check.sh` passes (tidy on 65 translation units); tests unchanged since Red (`430cfd9`). No refactor needed | |
| 2026-12-05 | Done | |
