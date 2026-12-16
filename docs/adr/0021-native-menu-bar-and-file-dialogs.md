# ADR-0021: Native menu bar and file dialogs
Status: Proposed (2026-12-16). The user chose the native macOS menu bar over a bar drawn by Coil on
2026-12-16; the rest of this record awaits their review.

## Context
An editor needs File, Edit and Window menus, and a way to pick files. On macOS the menus belong in
the bar at the top of the screen. Windows and Linux desktops put them inside the window, where Coil
can draw them itself. SDL3, our window adapter, has file dialogs on every platform but no menu API.

## Decision
1. **Two new ports in `platform`.**
   - `MenuBar` shows a list of menus that the application describes as plain data, and reports the
     commands chosen.
   - `FileDialogs` shows an open or save dialog and reports the files picked.

   Both are polled on the UI thread, like `InputSource`. `platform` gains no dependency.
2. **A platform without its own menu bar has no `MenuBar`.** `menuBarOf` then fails with
   `Unavailable`, as the port does not pretend. The same menu description can feed a bar drawn by
   Coil later. That bar is not part of this decision.
3. **Shortcuts are key presses, not menu choices.** The menu bar shows them, but a shortcut always
   reaches the application as `KeyPressed`, on every platform. The application passes it to
   `commandFor(menus, press)`. Two reasons:
   - On macOS both SDL and AppKit see the key, so acting on both would run a command twice.
   - The application can give a key to a focused text field before it treats it as a shortcut.
4. **The macOS menu bar is AppKit code in `backends/platform_sdl3`**, in one Objective-C++ file
   behind a C++ header. It keeps the application and Window menus that SDL creates and puts ours
   between them. A menu titled "Window" adds its entries to the top of the system's Window menu.
5. **File dialogs use SDL3's**, which adds no dependency to ADR-0018. SDL may answer on another
   thread, so the adapter passes outcomes to the UI thread through a locked list.
6. **Choosing an entry and answering a dialog end a wait for events**, so an idle application reacts
   at once.
7. **Quitting the application (Command+Q, or an interrupt signal) becomes `CloseRequested` for every
   window.** Until now the adapter dropped it. Closing a window no longer implies a quit request.

## Consequences
- On macOS the build needs the Objective-C++ compiler, which comes with Xcode's tools.
- The format and lint gates cover `.hpp` and `.cpp` files only, so the `.mm` files are outside them.
  They are still built with the full warning set as errors. Extending the gates needs approval under
  CLAUDE.md §3.
- The event loop stops while a menu is open, as in any AppKit application without its own thread for
  drawing.
- Until Coil draws a menu bar, applications on Windows and Linux offer their commands through
  shortcuts and toolbars only.

## Alternatives
- **A menu bar drawn by Coil everywhere.** The same on all platforms, but foreign on macOS. The user
  decided against it as the first step.
- **Let AppKit run the shortcuts.** It would need a second path for other platforms, and it takes
  keys away from text fields.
- **Callbacks in place of polling.** AppKit calls from inside the event pump and SDL's dialogs may
  call from another thread. Polling keeps application code out of both.
