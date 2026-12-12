# ADR-0020: OpenGL render backend, standalone and embedded
Status: Accepted (2026-12-11). Amends ADR-0009 (backend order), ADR-0018 (loader) and the roadmap
(`render_gl46`).

## Context
`render_software` repaints every pixel on the CPU. A 1440×900 window at 2× takes about 650 ms per
frame in Debug and about 16 ms in Release, and the window copy adds more. That is fine for tests and
a poor base for an editor. The roadmap makes a GPU backend the top priority. OpenGL comes first,
because Serpent Engine, Coil's first host, renders with it. Coil must be able to draw into
Serpent's GL context and framebuffer without owning the window, the loop or the context.

Three facts constrain the design:
- **macOS stops at OpenGL 4.1 Core.** It has no 4.5 or 4.6, and GL is deprecated there. A backend
  that needs 4.6 would not run on the main development machine.
- **The port has no direct path to the screen.** Today `UiWindow` reads every frame back with
  `capture` and copies it into the window with `WindowSystem::presentImage`. A GPU backend must
  draw straight into the window's or the host's framebuffer. Reading back each frame would undo
  the gain.
- **CI has no GPU,** and CLAUDE.md §3 forbids skipping tests that cannot run.

## Decision
1. **Backend `backends/render_opengl`, targeting GL 4.1 Core with GLSL `#version 410`.** It uses
   only features that 4.1 Core has. It runs unchanged in any newer core context, including a host's
   4.6 context, and on macOS. 4.5+ features such as DSA and SPIR-V are optional fast paths that a
   later spec may add, behind a runtime version check. The name follows ADR-0018 (`render_opengl`).
   The roadmap's `render_gl46` becomes `render_opengl`.
2. **The backend never creates a context, a window or a swap chain.** It is constructed with:
   - a `GetProcAddress` function, used to load GL functions;
   - a `FontRasterizer`, for glyphs.

   All of its calls assume that its context is current on the UI thread (ADR-0010).
   - **Loader:** a private function table of typed GL function pointers, filled through that
     function. The GL types and enum values it needs are declared privately (they are fixed by the
     GL specification). There is no third-party loader. *Decided 2026-12-11:* vcpkg's glad (0.1.36)
     keeps function pointers in mutable globals, which CLAUDE.md §5 forbids, so glad is dropped. The
     table also makes the fake GL for CPU-side tests a second table, not a wrapper layer.
3. **Targets draw into a framebuffer that the caller names.** The backend adds its own
   `createFramebufferTarget(desc, FramebufferBinding)`. `FramebufferBinding` holds a GL
   framebuffer name (0 = the default framebuffer) and the target's pixel size.
   - `createTarget` from the port keeps its meaning: an offscreen target backed by a texture that
     the backend owns. Tests and `GpuSurface` (ADR-0009) use it.
   - `submit` draws the `DrawList` into the bound framebuffer. `present` finishes the frame. It never
     swaps buffers: the window adapter or the host swaps.
   - `capture` reads pixels back with `glReadPixels`. The first version does this synchronously,
     which ADR-0017 allows because the result "may complete later". A later spec moves it to pixel
     buffer objects (PBOs) completed on the next frame.
4. **Embedded use restores the host's GL state.** Before drawing, `submit` saves the state it is
   about to change, as Dear ImGui's GL backend does, and restores it afterwards:
   - the program, VAO, buffers and texture bindings;
   - blend, scissor, depth, stencil and cull;
   - the viewport.

   The host calls `UiWindow::renderFrame()` from its own frame, between its passes, and then swaps
   itself. With an option set, the backend draws over the host's content instead of clearing it.
5. **`UiWindow` gets a direct presentation mode.**
   - **`CopyToWindow` (today's behaviour):** capture, then `WindowSystem::presentImage`. Used by
     the software backend.
   - **`Direct`:** after `present`, `UiWindow` calls a "frame done" callback. For a standalone window
     that callback is the platform adapter's buffer swap; for an embedded host it does nothing.

   The mode is chosen in the composition root. No widget code changes.
6. **`platform_sdl3` gains GL window support in its own public API**, not in the ports, alongside
   `inputSourceOf`:
   - a creation option that requests a 4.1 Core, forward-compatible context with high-DPI support;
   - `glContextOf(window)`, `glGetProcAddress` and `swapWindow(window)`.

   SDL calls stay inside the adapter. No GL header enters `platform` or `core`.
7. **Pixel parity with the reference renderer.**
   - **Shapes:** each shape is an instanced quad. The fragment shader computes the same coverage
     formulas as `render_software`:
     - area coverage for rects and clips;
     - the signed-distance ramp for rounded rects and borders.

     Clips go into the shader as a rect rather than the scissor test, so fractional clips keep
     their partial coverage.
   - **Blending:** premultiplied source-over in sRGB-encoded space, as SPEC-0021 Q2 requires, with
     no `GL_FRAMEBUFFER_SRGB`.
   - **Glyphs:** single-channel bitmaps from the `FontRasterizer`, packed into an atlas texture. The
     pen is rounded to whole pixels as in SPEC-0033.

   The tolerance against `render_software` is ±1 per channel at shape edges and ±2 on glyphs.
8. **Testing.**
   - **The CPU side is unit-tested on every CI machine.** It covers turning the `DrawList` into
     instances, batches and clip state, plus atlas packing. It runs against a fake GL function table
     that records calls, so it needs no GPU.
   - **GPU tests run on a real context.** They render offscreen through `createTarget` and compare
     `capture` with `render_software`. They live in `integration/opengl/`, a composition root like
     `examples/`, since only a composition root may combine `platform_sdl3` (which creates the
     context) with renderers. They are registered under the `gpu` CTest label, behind the
     CMake option `COIL_GPU_TESTS`:
     - on by default in the `dev` and `release` presets;
     - off in the CI presets until a GPU runner exists.

     When the option is on and no context can be created, the tests fail. They never skip.
9. **Layering.** `tools/layering.json` gains `"render_opengl": ["render", "tasks"]`. There is no
   other new edge. Examples link `render_opengl` and `platform_sdl3` in their composition roots
   only.

## Consequences
+ The UI renders on the GPU at full frame rate on macOS, Linux and Windows. The same build embeds
  into Serpent's GL 4.6 context.
+ Vulkan and Metal later reuse the instance and batch layout and the shaders' coverage logic.
+ `render_software` stays the reference, and GPU output is checked against it.
− GL 4.1 lacks DSA, compute and debug output on macOS, so the code is more verbose than 4.6-only
  code.
− Saving and restoring GL state costs a few dozen GL calls per frame. That is negligible next to
  drawing.
− GPU tests do not run in CI until a GPU runner exists. Until then, CI catches regressions only on
  the CPU side.
− Dragging a window edge on macOS still blocks the app's event loop. Redrawing during the drag
  needs an SDL event watch, which is a separate decision.

## Delivery (Track A slices after acceptance)
The first goal is an editor-style demo (decided 2026-12-11): a GL viewport showing a world grid,
driven by the mouse, between resizable panels.
1. `render_opengl` with offscreen and framebuffer targets: rects, rounded rects, borders and clips
   in one shader. `platform_sdl3` GL contexts. GPU parity tests against `render_software`.
2. Glyph atlas and `DrawGlyphRun`.
3. `UiWindow` `Direct` mode and SDL GL windows. `click_me` runs on GL.
4. A `Splitter` widget: horizontal or vertical, with a draggable divider, minimum sizes, and
   nesting.
5. A `Viewport` widget for ADR-0009's `GpuSurface`: a `DrawSurface` command in the `DrawList`, and
   backend-owned offscreen targets that the application renders into through native GL handles.
6. `examples/viewport`: panels around a viewport that draws an infinite world grid with axis lines.
   The camera is trackpad-friendly:
   - left-drag orbits;
   - right-drag or Shift+left-drag pans;
   - scrolling zooms towards the cursor.
7. Later: embedding into a host's GL loop (`examples/embedded_gl`), then `render_vulkan`.

### Slice 5 as built (2026-12-12)
- **Port:** `RenderBackend` gains `createSurface`, `resizeSurface` and `destroySurface` (pixel
  sizes). They have default implementations that fail with `Unavailable`, so renderers without
  surfaces need no change. `DrawSurface{rect, surface}` joins the `DrawList`. A frame naming an
  unknown surface fails to submit with `NotFound`.
- **Sampling:** each covered pixel shows the surface pixel its centre maps to (nearest); edges are
  covered by area as `FillRect`. Surface pixels are straight-alpha sRGB, blended source-over. Both
  renderers use the same formula, so they match within the decision-7 tolerance.
- **Application access:** each renderer's own API. `render_software` takes images
  (`writeSurface`). `render_opengl` exposes the surface's RGBA8 texture and framebuffer
  (`glSurface`).
- **Timing:** `UiWindow::setAfterLayout` (SPEC-0048 rule 8) runs after layout and before paint.
  The application sizes surfaces to `Viewport::pixelSize` there and draws into them, so a resize
  never shows a stretched frame.
- **Widget:** `widgets::Viewport` shows a surface over its content bounds and hands every intent to
  an application handler. The handler's reply can capture the pointer for a drag.

### Slice 6 as built (2026-12-12)

- **Demo:** `examples/viewport` lays out an outliner, a 3D viewport and a status bar with two
  nested `Splitter`s. The viewport shows an endless world grid. The camera orbits with a primary
  drag, pans with a secondary or middle drag or Shift + primary drag, and zooms towards the ground
  point under the pointer on scroll (wheel or two-finger trackpad). "Reset view" restores the
  starting camera.
- **Modifiers on presses:** `platform::PointerPressed` and `core::PointerDown` carry the
  `KeyModifiers` held (SPEC-0026 rule 10), so Shift+drag needs no key tracking in widgets.
- **Application GL:** the GL function table (`gl_api.hpp`, namespace `coil::render_opengl::gl`) is
  now public, together with `gl::linkProgram`, so an application drawing into a surface shares
  render_opengl's loader. The approved `bitwise-pointer-cast` exception stays the only one. The
  table gained `glUniform1f`, `glUniform3f` and `glUniformMatrix4fv`.
- **Grid:** one full-screen triangle. The fragment shader unprojects each pixel's ray with the
  inverse view-projection, intersects it with y = 0 and draws 1- and 10-unit lines and the X/Z axes,
  anti-aliased with `fwidth` (computed outside branches), thinned where they would crowd, and faded
  into a sky gradient with distance.
- **Upkeep:** in `UiWindow::setAfterLayout` the app keeps the surface at `Viewport::pixelSize`
  (display scale included) and redraws the scene only when the camera moved or the surface was
  resized. Tests drive the whole app on fakes with a recording scene; GPU tests check the grid's
  axes and sky.
