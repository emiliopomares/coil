# ADR-0022: Vulkan render backend
Status: Accepted (2026-12-18, by the user, with decision E: MoltenVK from Homebrew). Amends ADR-0018 (Vulkan row) and `tools/layering.json`. Roadmap step
5.7.

## Context
Coil draws on the GPU through `render_opengl` (ADR-0020). OpenGL is deprecated on macOS and stops at
4.1 there, and engines are moving to Vulkan. ADR-0009 always planned a Vulkan backend. ADR-0018
reserved `backends/render_vulkan` for it, with the Vulkan headers, volk and Vulkan Memory
Allocator (VMA).

What we learned from the OpenGL backend shapes this design:
- **No mutable globals (CLAUDE.md §5).** glad was dropped because it keeps function pointers in
  globals. volk does the same by default: `volkInitialize` sets global function pointers.
- **The backend must not own the window or the loop.** It draws into a window that an adapter made,
  or into a host's images.
- **One drawing model.** `render_opengl` turns a `DrawList` into instanced quads whose fragment
  shader computes the same coverage as `render_software`. Parity tests hold it to ±1 per channel.
  Vulkan should reuse that model, not invent another one.
- **CI has no GPU.** GPU tests carry the `gpu` label and are off in the CI presets.

macOS has no Vulkan driver of its own. Vulkan runs there through MoltenVK, a translation layer onto
Metal. vcpkg has the Vulkan headers and the loader, but not MoltenVK.

## Decision
1. **Backend `backends/render_vulkan`**, written against **Vulkan 1.2** plus two extensions:
   - `VK_KHR_dynamic_rendering`, so the backend needs no render pass or framebuffer objects;
   - `VK_KHR_portability_subset`, which MoltenVK requires (with the portability bit set when the
     instance is enumerated).

   Nothing newer is required, so it runs on MoltenVK, Mesa (including lavapipe) and current desktop
   drivers.
2. **Our own function table, no volk.** The Vulkan headers are used with `VK_NO_PROTOTYPES`. The
   backend is given `vkGetInstanceProcAddr` and loads everything else into instance and device tables
   that it owns, as `render_opengl` does with GL. ADR-0018's Vulkan row drops volk.
3. **No VMA at first.** A UI renderer makes few allocations: an atlas, instance buffers per frame,
   offscreen targets and surfaces. The backend allocates each one itself from the memory type it
   needs. VMA stays allowed in this backend, in case profiling shows it is needed; that would not
   need another ADR.
4. **The backend never makes the instance, the device or the window.**
   - It is built from a `VulkanDevice` that the caller supplies: instance, physical device, device,
     graphics queue and its family, and the function `vkGetInstanceProcAddr`.
   - For apps that have none, a helper in the backend, `createVulkanDevice(options)`, makes one. It
     turns on the validation layer in Debug builds where the layer exists.
   - A host engine passes its own device, so Coil shares its queue.
5. **Targets:**
   - `createTarget` from the port makes an offscreen image. Tests, `capture` and the `Viewport`
     widget's surfaces use it, as with GL.
   - The backend's own `createSwapchainTarget(desc, surface)` draws into a window. It owns the
     swapchain made from a `VkSurfaceKHR` that the window adapter made. `present` queues the image,
     and `resizeTarget` remakes the swapchain. `UiWindow` uses it with direct presentation and a
     `frameDone` that does nothing.
   - Embedding into a host's frame (the host's image and command buffer, its semaphores) is a later
     slice. It needs its own spec, like the GL embedding of ADR-0020 decision 4.
6. **Frames in flight.** Two frames are recorded ahead, each with its own command buffer, fence and
   instance buffer. `submit` records and submits one frame. The UI thread waits only when both are
   still on the GPU (ADR-0010 is unchanged: all of this runs on the UI thread).
7. **Shaders.**
   - The GLSL of `render_opengl` is ported to `#version 450`: the coverage formulas, gradients, glyph
     and colour-glyph sampling, surfaces and meshes.
   - The shaders are compiled to SPIR-V at build time by `glslangValidator`, which vcpkg builds as a
     host tool, and embedded as generated arrays. No shader compiler goes into the library.
   - ADR-0018 gains a row: glslang, a build-time tool for `backends/render_vulkan` only.
8. **Window surfaces.** `platform_sdl3` gains `createVulkanSurface(window, instance)` and
   `vulkanGetInstanceProcAddr()` in its own public API, next to its GL functions. Vulkan handles
   cross that API as plain 64-bit values, so no Vulkan header enters `platform_sdl3`'s public
   headers. Windows are made with `SDL_WINDOW_VULKAN` when the option asks for it.
9. **Pixel parity and tests.**
   - Same tolerance against `render_software` as GL: ±1 per channel at shape edges, ±2 on glyphs.
   - The CPU side (building instances and batches) is shared with or mirrors `render_opengl`, and
     is unit-tested against a fake function table.
   - The GPU tests live in `integration/vulkan/`, carry the `gpu` label and are behind
     `COIL_GPU_TESTS`. When the option is on and no device can be made, they fail; they never
     skip.
   - Linux CI could run them on lavapipe (Mesa's CPU Vulkan) without a GPU. That is a CI change, so
     it waits for the user's approval.
10. **Layering.** `tools/layering.json` gains `"render_vulkan": ["render", "tasks"]`. There is no
    other new edge.
11. **Metal comes later, in its own ADR.** Until then, MoltenVK covers macOS.

## Consequences
+ A path off OpenGL on every desktop, and into a Vulkan engine's own device and queue.
+ The drawing model, the tests and the parity checks are the ones already proven with GL.
− On macOS, developers need MoltenVK and the Vulkan loader installed outside vcpkg (decision E
  below), or GPU tests cannot run there.
− Vulkan needs much more setup code than GL: swapchains, synchronisation and image layouts.
− A second GPU backend to keep in step with every new `DrawList` command (ADR-0009 Amendment 2).

## Needs the user
- **E. How macOS gets MoltenVK.** Recommended: Homebrew (`brew install vulkan-loader molten-vk`) on
  the development machine. The build uses vcpkg's `vulkan-headers`, and glslang as a tool. The other
  way is the LunarG Vulkan SDK, a larger install with more tools.
- **Lavapipe in CI** (decision 9), later and optional.

## Delivery (Track A slices after acceptance)
1. `createVulkanDevice`, offscreen targets, then rects, rounded rects, borders and clips in one
   shader. GPU parity tests against `render_software`.
2. The glyph atlas: text, and colour glyphs (emoji).
3. Gradients, images, meshes (vector paths) and surfaces, to match `render_opengl`.
4. `platform_sdl3` Vulkan windows and surfaces, `createSwapchainTarget`, and direct presentation.
   `click_me` and `widget_gallery` run on Vulkan when asked to with a command-line switch.
5. `Viewport` surfaces with native Vulkan handles (ADR-0009's `nativeHandles<VulkanHandles>()`), and
   the viewport example's grid in Vulkan.
6. Later: embedding into a host's Vulkan frame (its own spec), then Metal (its own ADR).
