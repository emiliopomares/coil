# Notes for Claude (Serpent Editor Integration Changes)

This note summarizes a small set of Windows/MSVC portability fixes and two backwards-compatible feature extensions made in Coil while building **Serpent Engine Editor** (`c:\Projects\serpent-engine\editor`, Windows 11 + MSVC 14.44 + 4K @ 150% DPI).

## 1. Windows / MSVC 14.44 Portability Fixes
1. **`modules/foundation/src/assert.cpp`** — `std::to_chars(line.data(), line.data() + line.size(), ...)` instead of `line.begin(), line.end()`. On MSVC STL, `std::array::iterator` is `_Array_iterator`, not a raw `char*`.
2. **`modules/widgets/src/color_model.cpp`** — `std::from_chars(digits.data(), digits.data() + digits.size(), ...)` instead of `digits.begin(), digits.end()` (`std::string_view::iterator` is `_String_view_iterator` on MSVC STL).
3. **`modules/widgets/src/timeline_view.cpp`** — `const auto fits = std::ranges::find_if(...)` instead of `const auto* const fits` (same MSVC STL `std::array::const_iterator` reason).
4. **`backends/text_freetype/cmake/embed_file.cmake`** — Added `cmake_minimum_required(VERSION 3.28)` at the top of the `-P` script so `CMP0054` is `NEW`; otherwise `if(KIND STREQUAL "bytes")` dereferenced the variable `bytes` created on line 9 and failed during build.

## 2. Windows High-DPI OpenGL Viewport Fix
- **`backends/platform_sdl3/src/sdl_window_system.cpp`** — Switched `SDL_GetWindowDisplayScale` → `SDL_GetWindowPixelDensity` in `SdlWindowSystem`.
  - **Why:** On macOS Retina, `SDL_GetWindowSize()` returns DIPs and `SDL_GetWindowPixelDensity() == SDL_GetWindowDisplayScale() == 2.0`. On Windows 4K @ 150% with `SDL_WINDOW_HIGH_PIXEL_DENSITY`, `SDL_GetWindowSize()` already returns physical pixels (`3840x2054`), `SDL_GetWindowPixelDensity()` is `1.0`, while `SDL_GetWindowDisplayScale()` is `1.5`. Because `OpenGlRenderBackend::pixelSizeOf` computes `ceil(size * scale)`, using display scale produced a `5760x3081` GL viewport on a `3840x2054` backbuffer, clipping the top/right third of the window (including the menu bar). Using `SDL_GetWindowPixelDensity()` guarantees `size * scale == pixelSize` across macOS, Windows, and Linux; apps on Windows High-DPI can wrap their UI root in `ScaleBox` using `GetDpiForWindow(hwnd) / 96.0f`.

## 3. Native Folder Picker (`FileDialogKind::PickFolder`)
- **`modules/platform/include/coil/platform/file_dialogs.hpp`**
- **`backends/platform_sdl3/src/sdl_file_dialogs.hpp`**
- **`backends/platform_sdl3/src/sdl_file_dialogs.cpp`**
  - Added `FileDialogKind::PickFolder` backed by `SDL_ShowOpenFolderDialog` (already part of SDL3) so editors can pick project destination folders natively. Fully backwards-compatible with existing `Open`/`Save` callers and tests.

## 4. 4-Sided Ports & Vertical Wires in `GraphCanvas` (`GraphPinSide`)
- **`modules/widgets/include/coil/widgets/graph_canvas.hpp`**
- **`modules/widgets/src/graph_canvas.cpp`**
  - Added `enum class GraphPinSide : std::uint8_t { Auto, Left, Right, Top, Bottom }` and `GraphPin::side = GraphPinSide::Auto`.
  - **Why:** Serpent's hierarchical **Game Graph** uses vertical connections (`Top` inlet / `Bottom` outlet) for lifecycle transitions between Stages (load/unload) and horizontal connections (`Left` / `Right`) for simultaneous composition (Overlay / Render-to-Texture).
  - **Backwards compatibility:** Default `GraphPinSide::Auto` preserves exact existing behavior (`inlets` on `Left`, `outlets` on `Right`, horizontal Bezier curves). The original 2-argument `wireCurve(from, to)` overload is preserved; a 4-argument overload `wireCurve(from, to, fromSide, toSide)` computes vertical or horizontal Bezier tangents according to each port's edge.
