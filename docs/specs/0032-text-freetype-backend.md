# SPEC-0032: `text_freetype` backend: HarfBuzz shaping, FreeType rasterization, bundled default font

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-05 |
| Module(s) | `backends/text_freetype` (new adapter) |
| Epic | [EPIC-010](../epics/EPIC-010-text.md) (spec 2) |
| Related ADRs | ADR-0018 (FreeType + HarfBuzz only in `backends/text_freetype`), ADR-0009 (text ports), ADR-0004 (adapters), ADR-0003 (contract suites) |
| Depends on | SPEC-0031 (text ports and contract suite) |

> **Scope Gate checklist**
> - [x] One concern: a real implementation of the two text ports, with a font that ships with Coil
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria
> - [x] Touches 1 module (the new `text_freetype` backend); its layering edge (`render`) and its vcpkg dependencies are approved through this spec (§8)
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is resolved (§9: all as recommended)

---

## 1. Problem / Motivation
SPEC-0031 defined the text ports and tested them against a fake. This spec adds the real adapter:
HarfBuzz shapes text and FreeType rasterizes glyphs, both confined to `backends/text_freetype`
(ADR-0018). It ships a default font compiled into the library, so any Coil app (and every test)
has text without finding font files on the system. It must pass SPEC-0031's contract suite
unchanged, which is what lets the layers above trust the fake.

## 2. Scope
- New backend `backends/text_freetype` (library `coil::text_freetype`).
- `FreeTypeTextEngine`: implements `render::TextShaper` and `render::FontRasterizer` in one object
  (SPEC-0031 Q2); FreeType and HarfBuzz types stay out of its public header (pimpl).
- `createFreeTypeTextEngine()` factory.
- A bundled default font (§9 Q1), compiled into the library, with `defaultFontData()` returning its
  bytes, its licence file next to it, and `defaultFontLicense()` returning that licence's text.
- vcpkg dependencies `freetype` and `harfbuzz` (allowed by ADR-0018), with minimal features (§9 Q6).
- Layering entry `"text_freetype": ["render"]` in `tools/layering.json`.
- The SPEC-0031 contract suite instantiated for the engine, plus backend-specific tests.

## 3. Out of Scope
- Glyph runs in the `DrawList` and the glyph atlas (spec 3); measurement (spec 4).
- System fonts, font lookup by family or name, fallback chains: a code point the font lacks shapes to
  its `.notdef` glyph (glyph 0).
- Hinting, LCD (sub-pixel) anti-aliasing, colour glyphs and emoji, gamma correction of coverage.
- Faces other than face 0 of a collection; variable-font axes other than the default instance.
- Compressed font formats (WOFF, WOFF2).
- Bidirectional text, explicit scripts, languages or OpenType features (HarfBuzz defaults apply,
  so kerning and standard ligatures are on).
- Caching of shaped runs or rasterized glyphs.
- A shared UTF-8 utility (§9 Q5).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// backends/text_freetype/include/coil/text_freetype/freetype_text_engine.hpp
namespace coil::text_freetype {

/// Text shaping with HarfBuzz and glyph rasterization with FreeType (ADR-0018, SPEC-0032).
/// One object implements both text ports, sharing one FontId space. Not thread-safe.
class FreeTypeTextEngine final : public render::TextShaper, public render::FontRasterizer {
public:
    ~FreeTypeTextEngine() override;
    // copy and move deleted

    [[nodiscard]] Expected<render::FontId> loadFont(std::span<const std::byte> data) override;
    [[nodiscard]] Expected<render::FontMetrics> metrics(render::FontId font,
                                                        float size) const override;
    [[nodiscard]] Expected<render::ShapedRun> shape(render::FontId font, float size,
                                                    std::string_view utf8) const override;
    [[nodiscard]] Expected<render::GlyphBitmap> rasterize(render::FontId font,
                                                          render::GlyphId glyph,
                                                          float pixelSize) const override;

    // Construction: a public constructor taking a private passkey type, so only
    // createFreeTypeTextEngine can create an engine and it can use std::make_unique.
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    friend Expected<std::unique_ptr<FreeTypeTextEngine>> createFreeTypeTextEngine();
};

/// Creates an engine with its own FreeType library instance. Fails with Unavailable if FreeType
/// cannot be initialized.
[[nodiscard]] Expected<std::unique_ptr<FreeTypeTextEngine>> createFreeTypeTextEngine();

/// The bytes of the bundled default font (§9 Q1). Valid for the life of the program.
[[nodiscard]] std::span<const std::byte> defaultFontData() noexcept;

/// The default font's copyright notice and licence text (SIL Open Font License 1.1), as UTF-8, so
/// applications can show it (an About box, credits). Valid for the life of the program.
[[nodiscard]] std::string_view defaultFontLicense() noexcept;

} // namespace coil::text_freetype
```

### 4.2 Behavioral rules
1. The engine obeys every rule of SPEC-0031 §4.2 (rules 1–8) and §4.3, as checked by its contract
   suite.
2. `loadFont` copies `data`, then opens face 0 with both FreeType and HarfBuzz. Data that either
   library rejects, or that has no glyphs, fails with InvalidArgument. The caller's buffer may be
   freed or changed right after the call.
3. **Metrics** are the font's horizontal extents as HarfBuzz reports them (`hb_font_get_h_extents`:
   OS/2 typographic metrics when the font asks for them, otherwise `hhea`), scaled by
   `size / unitsPerEm`. `descent` is reported positive (downwards).
4. **Shaping** validates the UTF-8 first (SPEC-0031 §4.3). It then shapes with HarfBuzz in
   left-to-right direction, with the script and language HarfBuzz guesses from the text and its
   default features. HarfBuzz works in font units, and every position and advance is multiplied by
   `size / unitsPerEm` in `float`, so results are exactly linear in size apart from float
   rounding, and unhinted (SPEC-0031 rules 5 and 8). `cluster` is HarfBuzz's cluster value, a byte
   offset into the text.
5. A code point the font has no glyph for shapes to glyph 0 (`.notdef`); this is not an error.
6. **Rasterizing** renders the glyph unhinted (`FT_LOAD_NO_HINTING`) in 8-bit greyscale at an em
   height of `pixelSize` pixels, given to FreeType with 26.6 fixed-point precision. `left` and `top`
   are FreeType's `bitmap_left` and `bitmap_top`. Coverage is copied row by row, dropping any row
   padding (`pitch`). A glyph with no outline (a space) gives a 0×0 bitmap.
7. A glyph id ≥ the font's glyph count fails with NotFound.
8. Engines share no state: two engines loading the same font give equal results.
9. `defaultFontData()` returns the same non-empty span on every call; `loadFont` accepts it.
10. `defaultFontLicense()` returns the full text of the licence file shipped next to the font,
    byte for byte, including its copyright line. It is compiled in the same way as the font
    (§9 Q2).

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| FreeType cannot initialize (`FT_Init_FreeType` fails) | `createFreeTypeTextEngine` fails with Unavailable |
| `loadFont` with data FreeType or HarfBuzz can't open, or a font with no glyphs | InvalidArgument |
| All SPEC-0031 §4.3 cases | As there |
| FreeType fails while rendering a valid glyph at a valid size | Internal, with FreeType's error code in the message |
| Code point missing from the font | Success: glyph 0 (rule 5) |

### 4.4 Threading and lifetime
- Each engine owns one FreeType library instance and its fonts, and is used by one thread at a
  time (SPEC-0031 §4.4). Separate engines may be used on separate threads.
- Destroying the engine frees its fonts. Results already returned are plain values and stay valid.

### 4.5 Async behavior
None.

### 4.6 Automation and agent exposure
Not applicable (an adapter).

## 5. Acceptance Criteria
- **AC-1** — Given the engine with the default font loaded, when the SPEC-0031 contract suite runs
  against it, then all six contract tests pass (rule 1).
- **AC-2** — Given `defaultFontData()`, when it is loaded twice and its metrics are queried at size
  16, then both loads succeed with distinct ids, and ascent, descent and line gap equal the font's
  own values scaled by 16 / unitsPerEm, within 1e-4. The expected values are read from the font
  file with an independent tool (fontTools) and recorded in the test. `defaultFontLicense()`
  contains `"SIL Open Font License"` and the font's copyright line (rules 2, 3, 9, 10).
- **AC-3** — Given the default font at size 16, when `"AV"`, `"A"` and `"V"` are shaped, then the
  advance of `"AV"` is less than the sum of the other two (kerning is applied); each glyph of
  `"Hello"` is non-zero and its two `l`s have the same glyph id; and `"日"`, which the font lacks,
  shapes to one glyph with id 0 (rules 4, 5).
- **AC-4** — Given the glyph of `"H"` in the default font, when it is rasterized at pixel sizes 16
  and 32, then the height at 32 is within 2 pixels of twice the height at 16, `top` at each size is
  within 1 pixel of the font's cap height × `pixelSize / unitsPerEm` rounded up, and the 32-pixel
  bitmap has at least one coverage value ≥ 250 and at least one strictly between 0 and 255
  (anti-aliased) (rule 6).
- **AC-5** — Given data that starts like a font but is not one, when it is loaded, then it fails with
  InvalidArgument. Cases: the first 1,024 bytes of the default font, and the 4-byte TrueType header
  `00 01 00 00` (rule 2).
- **AC-6** — Given a buffer holding a copy of the default font, when it is loaded, the buffer is
  overwritten with zeros, and `"Hello"` is shaped and its glyphs rasterized, then the results equal
  those of the font loaded from `defaultFontData()` (rule 2: the engine keeps its own copy).
- **AC-7** — Given two engines that each load the default font, when `"Hello, world"` is shaped and
  the glyph of `"g"` is rasterized at 24 on each, then the results are equal (rule 8).
- **AC-8** — Given a source file that includes only the public header, when it is built without
  FreeType's or HarfBuzz's include paths, then it compiles (ADR-0018 confinement).

## 6. Test Plan
| AC | Test name | Type | Fakes/adapters used | Notes |
|----|-----------|------|---------------------|-------|
| AC-1 | `FreeType/TextContract.AC1_…` to `AC6_…` | unit (contract) | the engine | The SPEC-0031 suite, instantiated |
| AC-2 | `FreeTypeTextEngine.AC2_DefaultFontLoadsWithItsMetrics` | unit | — | Expected numbers from fontTools, recorded in the test; licence text |
| AC-3 | `FreeTypeTextEngine.AC3_ShapingUsesTheFont` | unit | — | |
| AC-4 | `FreeTypeTextEngine.AC4_GlyphsRasterizeAntiAliasedAtScale` | unit | — | Cap height from fontTools |
| AC-5 | `FreeTypeTextEngine.AC5_TruncatedFontDataFails` | unit | — | |
| AC-6 | `FreeTypeTextEngine.AC6_EngineKeepsItsOwnCopy` | unit | — | |
| AC-7 | `FreeTypeTextEngine.AC7_EnginesShareNoState` | unit | — | |
| AC-8 | `gate.text_freetype.AC8_PublicHeaderNeedsNoFreeType` | build gate | — | Like SPEC-0005 AC-6 |

## 7. Non-Functional Requirements
- **Size:** the default font adds its file size (about 400 KB for Inter Regular) to programs that link
  `text_freetype`, and nothing to the others.
- **Determinism:** results depend only on the font and the pinned FreeType and HarfBuzz versions
  (vcpkg baseline). Spec 3's golden tests rely on this; a baseline bump may change pixels.
- **Platforms:** the same code on every CI target; no platform-specific font handling.

## 8. Architectural Impact
- Layers/modules touched: new `backends/text_freetype`. Edits to the root `CMakeLists.txt`,
  `vcpkg.json` and `tools/layering.json`. No change to `render`.
- New public types: `FreeTypeTextEngine`, `createFreeTypeTextEngine`, `defaultFontData`,
  `defaultFontLicense`.
- New dependencies:
  - **Third-party:** `freetype` and `harfbuzz` from vcpkg, already allowed in this location by
    ADR-0018; no ADR change.
  - **Layering:** `"text_freetype": ["render"]`. A backend depending on the port module it
    implements adds no new path through the architecture (like `render_software`), so per
    CLAUDE.md §1 it needs only approval in this spec.
- **Licences:** the font's licence (SIL Open Font License 1.1 for the recommended font) allows
  bundling it in MIT-licensed software. Every distribution containing the font (so every app linking
  `text_freetype`) must carry its copyright notice and licence text: it ships next to the font,
  `defaultFontLicense()` makes it available at run time, and README.md gets a third-party notice
  saying so. The font is used unmodified, so OFL's rules on Reserved Font Names don't apply; the
  release is checked for one when it is downloaded. FreeType (FTL) and HarfBuzz (MIT) are compatible with Coil's MIT licence;
  FreeType's FTL asks for a credit in documentation, added to the same notice.
- Existing public API: unchanged.

## 9. Open Questions
Resolved 2026-12-05: Q1 as recommended with `defaultFontLicense()` added; Q2–Q7 as recommended.
- **Q1 — The bundled font.** *Resolved 2026-12-05: Inter Regular, as recommended, with
  `defaultFontLicense()` added (rule 10).* *Recommended:* **Inter Regular** (static TTF, OFL 1.1, about 400 KB). It was
  designed for user interfaces, is legible at small sizes, and covers Latin, Greek and Cyrillic.
  Alternatives:
  - **Noto Sans:** wider script coverage, but larger, and still no CJK.
  - **Roboto:** smaller, but more Android-flavoured.
  - **DejaVu Sans:** the widest coverage, but an older look.

  Bold and other weights wait for styling (EPIC-015, ADR C).
- **Q2 — How the font ships.** *Recommended:* compiled into `text_freetype` as a byte array. CMake
  generates the source from the `.ttf` at build time, since C++23 has no `#embed`. Text then works
  with no file paths, headless, and in tests. The alternative, loading the file at run time, needs
  install and lookup rules that nothing else needs yet.
- **Q3 — Who shapes from what.** *Recommended:* HarfBuzz opens the font bytes itself
  (`hb_face_create`) at a scale of `unitsPerEm`, and FreeType is used only to rasterize. This gives
  exactly linear, unhinted positions (rule 4). The alternative, HarfBuzz reading through FreeType
  (`hb_ft_font`), works in 26.6 fixed point, whose rounding could break the contract's 1e-4
  linearity at small sizes.
- **Q4 — Hinting.** *Recommended:* none (rule 6). Glyph shapes then match the unhinted layout, and
  Retina displays don't need hinting. Light hinting could sharpen small text on 1× displays; revisit
  it with spec 6's screenshots.
- **Q5 — UTF-8 validation.** *Recommended:* a private validator in the backend, like the fake's (the
  two are about 60 lines each). A shared UTF-8 utility in `foundation` waits for a third user (text
  input, `Label`), in a spec of its own; adding it here would touch three modules.
- **Q6 — vcpkg features.** *Recommended:* `freetype` without its default features (zlib, bzip2,
  libpng, brotli: needed only for WOFF/WOFF2 and PNG colour glyphs, both out of scope), and
  `harfbuzz` without its default features (its only default is `freetype` integration, which Q3
  makes unnecessary; ICU and GLib are not defaults). This keeps the build fast
  and the dependency tree to two libraries.
- **Q7 — The public type.** *Recommended:* a concrete `FreeTypeTextEngine` with a pimpl, so callers
  get one object to use as both ports and see no FreeType types. The alternative, two factories
  returning port pointers, can't express that the two share fonts.

---

## 10. Implementation Plan
### 10.1 Steps
1. **Red** (commit `test(0032): …`):
   - **Font and licence:**
     - Download the Inter 4.1 release from its official GitHub repository (rsms/inter). Commit
       `fonts/Inter-Regular.ttf` (the static TTF) and its `OFL.txt` unchanged, recording the archive's
       SHA-256 in the Change Log.
     - Check the licence for a Reserved Font Name.
     - Read the expected metrics and cap height with fontTools. The numbers go in the tests, with the
       fontTools command in a comment.
   - **Build:**
     - `vcpkg.json` gains `{"name": "freetype", "default-features": false}` and
       `{"name": "harfbuzz", "default-features": false}`.
     - `tools/layering.json` gains `"text_freetype": ["render"]`.
     - The root `CMakeLists.txt` gains `add_subdirectory(backends/text_freetype)`.
   - **Stubs:**
     - The full public header.
     - A `createFreeTypeTextEngine` that returns an engine whose methods all succeed with neutral
       values: `FontId{0}`, zero metrics, an empty run, an empty bitmap.
     - `defaultFontData()` and `defaultFontLicense()` return empty values.
     - FreeType and HarfBuzz are found and linked privately, but not called yet.
   - **Tests:**
     - `tests/freetype_text_engine_test.cpp` instantiates the contract suite (AC-1) and holds AC-2
       to AC-7.
     - `tests/public_header_only.cpp` plus a build-gate test (AC-8).
     - `tests/.clang-tidy` is the same as `render`'s.
   - **Expected Red:**
     - The six contract tests and AC-2 to AC-7 fail on assertions: the ids are 0, the metrics are 0,
       there are no glyphs, and bad data succeeds. AC-6 and AC-7 assert that their runs have glyphs
       before comparing them, so they can't pass on two empty results.
     - AC-8 passes against the stub, because the stub header already obeys it. As a positive
       control, I'll show it failing once with `#include <ft2build.h>` added to the header, then
       remove the include, and record both outputs.
2. **Green:**
   - **Embedding:** `cmake/embed_file.cmake`, a small CMake script local to the backend, turns a
     file into a `.cpp` with a byte array at build time (`add_custom_command`, rebuilt when the
     file changes). It's used for the font and for `OFL.txt`. `src/default_font.cpp` exposes them.
   - **Engine** (`src/freetype_text_engine.cpp`):
     - A pimpl holding the `FT_Library` and, for each font, its owned bytes, its `FT_Face` and its
       `hb_face_t` and `hb_font_t`, with the font scale set to units per em. Each is held in a
       `std::unique_ptr` with a custom deleter.
     - Metrics from `hb_font_get_h_extents`.
     - Shaping: validate the UTF-8, fill an `hb_buffer` (left-to-right, guessed segment
       properties), call `hb_shape`, then scale by `size / unitsPerEm`.
     - Rasterizing: `FT_Set_Char_Size` in 26.6, then `FT_Load_Glyph` with
       `FT_LOAD_NO_HINTING | FT_LOAD_RENDER`, and copy each row (pitch-aware).
   - **UTF-8:** `src/utf8.{hpp,cpp}`, the private validator (Q5).
   - **README.md:** the third-party notice for Inter (OFL 1.1), FreeType (FTL credit) and HarfBuzz.
3. **Refactor:** `tools/check.sh`; `ctest --preset asan`; `ctest --preset tsan`.

### 10.2 Files
| File | Action | Purpose |
|------|--------|---------|
| `backends/text_freetype/include/coil/text_freetype/freetype_text_engine.hpp` | create | Public API |
| `backends/text_freetype/src/freetype_text_engine.cpp` | create | Engine (pimpl) |
| `backends/text_freetype/src/utf8.hpp`, `src/utf8.cpp` | create | Private UTF-8 validator |
| `backends/text_freetype/src/default_font.cpp` | create | `defaultFontData`, `defaultFontLicense` |
| `backends/text_freetype/cmake/embed_file.cmake` | create | File to byte-array source |
| `backends/text_freetype/fonts/Inter-Regular.ttf`, `fonts/OFL.txt` | add | The font and its licence, unchanged |
| `backends/text_freetype/CMakeLists.txt` | create | Backend target, embedding |
| `backends/text_freetype/tests/{CMakeLists.txt, freetype_text_engine_test.cpp, public_header_only.cpp, .clang-tidy}` | create | AC-1 to AC-8 |
| `CMakeLists.txt`, `vcpkg.json`, `tools/layering.json` | modify | Subdirectory, dependencies, layering entry |
| `README.md` | modify | Third-party notices |
| `docs/epics/EPIC-010-text.md` | modify | Spec table |

### 10.3 Risks / alternatives considered
- **Generated sources and clang-tidy.** The generated byte arrays (about 2.5 MB of source) must not
  be linted or formatted. If `tools/check.sh` picks them up from `compile_commands.json`, I'll stop
  and propose how to exclude the build directory, rather than add a `NOLINT` or weaken the check.
- **Font binary in git.** About 400 KB, added once. Git LFS is not used anywhere in the repository,
  and one font doesn't justify it.
- **Unknown leaks from FreeType or HarfBuzz under ASan.** Each handle has a deleter. If a library
  reports a leak that isn't ours, I'll stop and show it before adding any suppression.
- **Rounding in AC-4.** Unhinted rendering at 16 px can spread an edge over two pixels. The AC
  allows ±1 or ±2 pixels; if real output falls outside that, it's a spec problem, raised as an
  amendment.
- **Alternative to the byte-array generator:** `#embed` or `__has_embed`, a C++26 compiler
  extension. Rejected: no compiler extensions (CLAUDE.md §5).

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
- [x] AC-1 → `FreeType/TextContract.*` (six tests)
- [x] AC-2 → `FreeTypeTextEngine.AC2_DefaultFontLoadsWithItsMetrics`
- [x] AC-3 → `FreeTypeTextEngine.AC3_ShapingUsesTheFont`
- [x] AC-4 → `FreeTypeTextEngine.AC4_GlyphsRasterizeAntiAliasedAtScale`
- [x] AC-5 → `FreeTypeTextEngine.AC5_TruncatedFontDataFails`
- [x] AC-6 → `FreeTypeTextEngine.AC6_EngineKeepsItsOwnCopy`
- [x] AC-7 → `FreeTypeTextEngine.AC7_EnginesShareNoState`
- [x] AC-8 → `gate.text_freetype.AC8_PublicHeaderNeedsNoFreeType`

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-05 | Spec created (Draft) | |
| 2026-12-05 | Q1 resolved (Inter Regular, OFL 1.1 accepted for an MIT project); `defaultFontLicense()` added | Emilio Pomares |
| 2026-12-05 | Spec and Q2–Q7 approved as recommended. Q6 wording: HarfBuzz's only default feature is `freetype`, so it builds with none. Implementation plan added | Emilio Pomares |
| 2026-12-05 | Implementation plan approved | Emilio Pomares |
| 2026-12-05 | §4.1 private section: a passkey constructor instead of a private constructor, so the factory can use `std::make_unique` (no naked `new`, CLAUDE.md §5). No change to the public behaviour | |
| 2026-12-05 | Font: Inter 4.1 from github.com/rsms/inter (release archive `Inter-4.1.zip`, SHA-256 `9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e`); `extras/ttf/Inter-Regular.ttf` (SHA-256 `40d692fce188e4471e2b3cba937be967878f631ad3ebbbdcd587687c7ebe0c82`) and `LICENSE.txt` (as `OFL.txt`) committed unchanged. The licence declares no Reserved Font Name. fontTools: unitsPerEm 2048, typo ascender 1984, descender −494, line gap 0 (USE_TYPO_METRICS set; hhea equal), cap height 1490 | |
| 2026-12-05 | Red: the 12 behaviour tests (six contract tests, AC-2 to AC-7) fail on assertions; full suite 285 of 297 pass. AC-8 passes against the stub; positive control: with `#include <ft2build.h>` added to the public header it failed (`'ft2build.h' file not found`), then passed with the include removed | |
| 2026-12-05 | Green: each font keeps two copies of its bytes, `unsigned char` for FreeType and `char` for HarfBuzz, filled by value. `cppcoreguidelines-pro-type-reinterpret-cast` and `bugprone-casting-through-void` together reject every pointer cast between the two, and this avoids a `NOLINT` at the cost of about 2× font memory (≈ 820 KB per loaded Inter). Rule 2 unchanged | Emilio Pomares |
| 2026-12-05 | Green (`8e8c2f2`): 297 of 297 tests pass on `dev`, `asan` and `tsan`; `tools/check.sh` passes (tidy on 63 translation units); tests unchanged since Red (`3078763`). README gains the third-party notices. No refactor needed | |
| 2026-12-05 | Done | |
