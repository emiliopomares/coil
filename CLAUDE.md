# CLAUDE.md — Coil

Coil is a cross-platform C++ UI library (retained-mode, in the spirit of Unreal Slate / Qt) designed
to be the foundation of a game engine editor. It must be extensible via plugins, input-device
agnostic, renderer agnostic, and usable either in-process or as a remote frontend for another program.

This file holds the **non-negotiable rules**. The architecture is in
[docs/architecture/OVERVIEW.md](docs/architecture/OVERVIEW.md) and the decisions behind it are in
[docs/adr/](docs/adr/). If a rule here conflicts with a request, stop and raise the conflict with the
user. Do not quietly work around it.

---

## 1. Workflow: Pragmatic Vertical Slices (with Formal Specs only for architecture)

Use the lightest process that keeps quality high. Do **not** create bureaucratic spec/plan/red-commit ceremonies for widgets, examples, or straightforward features.

### Track A — Vertical Slice (DEFAULT for widgets, examples, backends, bugfixes, refactors)
1. **Align briefly:** If the request has genuine ambiguity, ask 1–3 concise questions; otherwise state a short bulleted plan (files, API, tests) and proceed (wait for a "go" only if the change is large or invasive).
2. **Implement + Test together:** Build the working slice end-to-end (production code + meaningful unit/integration tests). No separate Red-commit ceremony required; tests must still prove real behavior.
3. **Verify:** Run `tools/check.sh` (format, layering, build, clang-tidy, full `ctest` suite).
4. **Report honestly** with real test/build output.

### Track B — Formal Spec / ADR (ONLY for load-bearing architectural changes)
Draft a short ADR (`docs/adr/`) or Spec (`docs/specs/`) and get user approval **only** when a change:
- Adds a new module or changes `tools/layering.json` dependency direction,
- Changes the plugin ABI, threading model, or remote/MCP security boundary, or
- Is explicitly requested as a formal spec by the user.

## 2. Scope & Delivery Bias: working slices over premature generalization

- **Prefer end-to-end working vertical slices** (something you can compile, run, and see/click) over building deep abstract infrastructure before its first real consumer exists.
- **Do not refuse reasonable feature requests** (e.g. "add a Button widget and Click-me demo" or "add a Slider") by forcing them into multi-spec epics. Break large requests internally into clean steps and deliver a working increment.
- **Defer v2.0 concerns out of the critical path:** Remote transports, async `CommandRouter` continuations, `PropertyStore` reactive bindings, `AutomationService` / MCP, and golden-image harnesses are **optional upgrades**, not prerequisites for basic widgets or demos. A widget may accept simple callbacks (e.g. `onClick`) and plain style parameters first, and be wired to commands/properties later.
- **GPU backends are a first-class priority:** `render_software` is a reference/testing backend, not the end goal. Prioritize real GPU rendering (`backends/render_gl46` first for Serpent Engine embedding, then `render_vulkan` / `render_metal`) — supporting both standalone windows and **embedding into an external host GPU context** (rendering a `DrawList` directly into the host's active framebuffer without owning the OS window loop).

## 3. Test integrity: no test trickery

Tests exist to prove behavior, not to satisfy ceremony. Specifically, **forbidden**:

- Disabling or skipping tests (`DISABLED_`, `GTEST_SKIP()`, commenting out, `#if 0`, excluding from CMake) to hide failures.
- Loosening assertions to fake green: `EXPECT_TRUE(true)`, asserting only "no crash" where behavior matters.
- Special-casing tests in production code (`#ifdef TESTING`, hard-coded expected values, test-mode flags).
- Swallowing errors (`catch (...) {}`, ignoring `std::expected` errors) to avoid a failure.
- Adding `NOLINT`, relaxing `.clang-tidy`/warnings, or editing CI configuration without user approval.

Good testing practices:
- Test public behavior, edge cases, and real invariants deterministically (no sleeps, no wall-clock races; use the existing fakes in unit tests).
- Updating tests alongside code when iterating on a new API is completely normal in Track A.

## 4. Architecture rules (summary; details in OVERVIEW.md)

- **Hexagonal / ports & adapters, layered.** Library modules in `modules/` are pure, portable C++.
  They **never** include OS headers (`windows.h`, Cocoa, X11, …) or graphics/windowing APIs (Vulkan,
  GL, Metal, SDL). Those appear **only** in `backends/` adapters that implement ports.
- **Dependencies point inward only.** A module includes only itself, its **direct** dependencies and
  `foundation` (rules in `tools/layering.json`, enforced by `tools/check_layering.py`).
- **Never assume a device.** Widgets react to semantic **intents** (`Activate`, `Navigate`, `Scroll`,
  `Pointer*`, `TextInput`, `Cancel`, …), never to raw "mouse button left" or "key Enter". Device→intent
  mapping lives in the input mapping layer.
- **Callbacks now, Commands/Properties when needed.** Widgets may expose direct callbacks (e.g.
  `onClick`) and plain setters for immediate usability; `CommandRouter` / `AsyncResult` / `Property`
  bindings can be layered on top without breaking widget encapsulation.
- **Lightweight automation metadata.** Widgets should expose basic `AutomationNode` info (role, name,
  enabled) via existing `Widget` hooks; full `AutomationService` / MCP integration is deferred until
  after the core widget set is usable.
- **Agent access is opt-in and locked down.** When MCP is eventually enabled, it stays off by default,
  loopback only, token-authenticated and tiered (ADR-0016).
- **UI-thread affinity.** The widget tree is touched only on the UI thread. Other threads communicate
  via `UiDispatcher::post()`. Rendering consumes immutable `DrawList` snapshots.
- **Logical units.** Core works in device-independent units (DIPs). Pixel conversion happens only in
  backends.
- **Plugins are native C++, same toolchain** (ADR-0011). No exceptions across the plugin boundary.
- **Third-party libraries stay where ADR-0018 puts them.** Never in public headers of `modules/`.

## 5. C++ rules

- **Standard:** C++23. Toolchains: AppleClang ≥ 21 (verified); Clang ≥ 18, GCC ≥ 14, MSVC ≥ 19.40
  (provisional). See ADR-0001 Amendment 1. **Do not use `std::move_only_function`.**
  No compiler extensions in `modules/` (`CMAKE_CXX_EXTENSIONS OFF`).
- **Ownership:** RAII everywhere. No naked `new`/`delete`. `std::unique_ptr` for ownership,
  `std::shared_ptr` only when justified in review. Long-lived references to widgets use `WidgetHandle`
  (generational), never raw pointers stored beyond a call.
- **Errors:** recoverable errors → `std::expected<T, coil::Error>`. Programmer errors (violated
  preconditions) → `COIL_EXPECTS`. Coil code does not throw; nothing throws across a
  public API or plugin boundary. `[[nodiscard]]` on every function returning a value or error.
- **Interfaces:** ports are abstract classes named after the role (`RenderBackend`, `InputSource`,
  `Transport`) with a virtual destructor, no data members, and copy/move deleted. Prefer composition
  to inheritance outside ports and the widget hierarchy.
- **Headers:** public headers in `modules/<m>/include/coil/<m>/`, private in `modules/<m>/src/`.
  `#pragma once`. Include what you use. No `using namespace` in headers.
- **Naming:** files `snake_case.hpp/.cpp`; namespaces `coil::lower_case`; types/enums/concepts
  `PascalCase`; functions, methods and variables `camelCase`; private/protected members `m_camelCase`;
  constants and enumerators `kPascalCase`/`PascalCase`; macros `COIL_UPPER_CASE`. Enforced by clang-tidy.
- **No globals** with mutable state, no singletons. Dependencies are injected (constructor parameters
  or a `Context`), so everything can be tested with fakes.

## 6. Quality gates (must pass before any phase is declared complete)

- **Format:** `clang-format` ([.clang-format](.clang-format)). No diffs allowed.
- **Lint:** `clang-tidy` ([.clang-tidy](.clang-tidy)) with warnings as errors, LLVM 23 (ADR-0001). `NOLINT` only with a
  specific check name plus a justification comment, and only with user approval.
- **Warnings:** `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror` / `/W4 /WX /permissive-`.
- **Sanitizers:** ASan+UBSan preset, and TSan for threaded code, on Linux/macOS CI.
- **Tests:** full suite green (`ctest --preset <preset>`), not just the new tests.
- **CI matrix:** Windows (x64, arm64), macOS (arm64, x64), Linux (x64, arm64) × Debug/Release.
- Single local entry point: `tools/check.sh` (format check, lint, build, test).

## 7. Commands

Prerequisites: see ADR-0001 (toolchains, LLVM 23) and `VCPKG_ROOT` pointing to a vcpkg clone.
- Configure + build: `cmake --preset dev && cmake --build --preset dev` (also `release`, `asan`)
- Test: `ctest --preset dev` (single test: `ctest --preset dev -R <regex>`)
- All gates (format, layering, configure, build, tidy, tests): `tools/check.sh`
- Single gate: `tools/check.sh format [files…]`, `tools/check.sh layering`, `tools/check.sh tidy [files…]`
- Layering checker directly: `python3 tools/check_layering.py [--root DIR] [--config FILE]` (Python ≥ 3.9)
- Tool overrides: `CLANG_FORMAT=…`, `CLANG_TIDY=…`, `COIL_PRESET=…`
- Run the example (after a `dev` build): `build/dev/examples/hello_window/hello_window`
  (examples build by default; `-DCOIL_BUILD_EXAMPLES=OFF` turns them off)

## 8. Repository layout

```
modules/<name>/{include/coil/<name>/, src/, tests/}   # portable library modules
backends/<name>/{include/coil/<name>/, src/, tests/}   # adapters: OS, windowing, GPU APIs, sockets
examples/                                              # sample apps (not part of the library)
tools/                                                 # check.sh, check_layering.py, scripts
docs/architecture/  docs/adr/  docs/epics/  docs/specs/
```

## 9. Working agreements for Claude

- Keep momentum high: deliver working, tested vertical slices instead of stalling on paperwork.
- Keep diffs clean and focused. Do not refactor unrelated code.
- When you are unsure what the user means, ask briefly instead of writing a 200-line spec to guess.
- Report results honestly: show real test and lint output. Never claim something passes without
  having run it.
- Commit automatically, without asking: one atomic commit per finished step, made once its tests
  and `tools/check.sh` pass, then push. Commit messages: `feat(...)`, `fix(...)`, `test(...)`,
  `refactor(...)`, `docs`, `build`.
