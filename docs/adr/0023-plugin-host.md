# ADR-0023: Plugin host: loading, registries and the first plugin
Status: Accepted (2026-12-18, by the user, with decision F: one integration test of the shared
build in the gates). Builds on ADR-0011, which it does not change. Amends
`tools/layering.json` (one edge) and OVERVIEW §3. Roadmap step 5.9.

## Context
ADR-0011 decided the plugin ABI:
- Plugins are native C++ shared libraries, built with the same toolchain and settings as the host.
- They export `coil_plugin_fingerprint` and `coil_plugin_create`.
- The host refuses a plugin whose build fingerprint differs from its own.
- `Plugin` has `info()`, `onLoad(PluginRegistry&)` and `onUnload()`.

It left open how libraries are loaded, how Coil is built so that host and plugins share one copy of
it, what a plugin can register, and when things are torn down. `tools/layering.json` already lists a
`plugin` module that depends on `core`, but the module does not exist yet.

Four facts shape this design:
- **Coil builds static libraries today.** `coil_add_module` calls `add_library` with no kind, so the
  kind follows CMake's `BUILD_SHARED_LIBS`, which nobody sets.
- **`modules/` may not include OS headers** (`dlfcn.h`, `windows.h`). SDL already wraps loading a
  library (`SDL_LoadObject`, `SDL_LoadFunction`).
- **Commands and properties exist (EPIC-009):** `CommandRouter` runs commands by id, and the
  application shells turn menu choices and shortcuts into `ActionSet` actions.
- **Docking is blocked** by decision B, so panels cannot yet be docked into a layout.

## Decision
1. **Module `modules/plugin`**, with the plugin-facing headers in `coil/plugin/`:
   - `BuildFingerprint`, and the function that makes the host's own;
   - `Plugin` and `PluginRegistry`, as ADR-0011 describes them;
   - `PluginHost`, which loads, checks, starts and stops plugins.
2. **Loading through a new port, `platform::SharedLibraries`**, with `open(path)`, `symbol(library,
   name)` and `close(library)`, all returning `Expected`. `platform_sdl3` implements it with
   `SDL_LoadObject`. Tests use a fake that hands out functions from the test binary. No new backend
   is needed.
3. **Layering:** `plugin` depends on `core` and `platform`, because it uses the new port directly
   (CLAUDE.md §4: direct dependencies only). That edge is the only change to `tools/layering.json`.
4. **A shared build.**
   - A `dev-shared` preset sets `BUILD_SHARED_LIBS`.
   - On macOS and Linux, symbols keep their default visibility, so no export macros are needed.
   - On Windows, `CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS` is used for now. It is provisional, like the rest
     of Windows support (ADR-0001 Amendment 1).
   - The fingerprint records whether Coil was built shared. A host built with static libraries
     reports plugins as `Unavailable` and loads none.
   - `coil_add_plugin(name SOURCES …)` builds a plugin with the host's settings.
5. **What a plugin registers (first version).** Everything it registers is plain data and functions,
   so the module needs nothing from `widgets`:
   - **commands:** handlers added to the application's `CommandRouter`, with their policies;
   - **menu items:** a menu title, a label, an optional shortcut and the id of a command. The
     application turns them into its own actions and menus, sent through the router;
   - **panel factories:** a name, and a function that makes the panel's widget. Until docking lands,
     the application shows a plugin's panel where it chooses, for example in a window of its own.

   More kinds (widget types for saved layouts, input bindings, automation roles) come with the
   features that need them.
6. **Lifetimes.**
   - Each registration returns a token that the registry keeps per plugin.
   - Unloading a plugin first closes its panels, then calls its `onUnload`, then drops its tokens,
     which takes its commands and menu items away. The library is closed last, once nothing it made
     is alive.
   - Plugins load at start-up and unload at shutdown. There is no hot reloading, as ADR-0011 says.
7. **Discovery.** The application names one folder. The host loads the files with the platform's
   library extension (`.dylib`, `.so`, `.dll`) in name order. One plugin that fails (missing symbol,
   fingerprint mismatch, an error from `onLoad`) is reported and skipped; the others still load.
8. **Threads.** Plugins are loaded and called on the UI thread. Their slow work goes through the
   `TaskScheduler`, like any command (ADR-0014).
9. **Trust.** A plugin is native code with the host's rights, and there is no sandbox. Plugins load
   only from the folder the application names, never on request from MCP or a remote client. The
   remote and MCP security boundary (ADR-0016) is unchanged.
10. **The first consumer.** The material editor loads plugins from a `plugins` folder next to it. A
    sample plugin, `examples/plugins/material_tools`, adds a command with a menu item and a small
    panel. The material editor is chosen because it already has commands, menus and a status bar.

## Consequences
+ An editor built on Coil can be extended without rebuilding it, with plugins written in the
  ordinary Coil API.
+ Plugins reach commands and menus through the same router and actions as the application itself.
− A second build kind (shared) to keep working. The gates build and test it only through the
  plugin integration test (decision F).
− Plugins only load into a host built with the same toolchain and settings, as ADR-0011 accepted.

## Needs the user
- **F. How the gates cover the shared build.** Recommended: one integration test, under its own
  CTest label, that configures `dev-shared`, builds the sample plugin and the host, and loads the
  plugin. It runs in `tools/check.sh` locally, which changes the gates, so it needs your approval.
  The alternative is to test the shared build only by hand.

## Delivery (Track A slices after acceptance)
1. `modules/plugin`: the fingerprint, `Plugin`, `PluginRegistry` with tokens, and `PluginHost`. The
   `SharedLibraries` port, its fake, and host tests against the fake (load, mismatch, failure in
   `onLoad`, unload order).
2. `platform_sdl3` implements `SharedLibraries`. The `dev-shared` preset and `coil_add_plugin`.
3. The sample plugin and loading it in the material editor, with its command, menu item and panel.
   The integration test of decision F.
4. Later: more kinds of registration as docking and saved layouts arrive.
