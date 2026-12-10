# ADR-0008: Commands out, state in (local or remote)
Status: Accepted (2026-11-01), including Amendment 1

## Context
A button press might be handled by code compiled with the UI, or by another process (Coil as a
frontend). Widget code must not depend on which.

## Decision
- **Commands out.** Widgets emit `Command{CommandId id; Value args;}`, where `CommandId` is a stable
  string such as `"scene.save"` and `Value` is foundation's serializable variant (null, bool, int64,
  double, string, bytes, array, map, plus vectors and colors). The **`CommandRouter`** dispatches to
  registered `CommandHandler`s:
  - `LocalCommandHandler`: in-process callable;
  - `RemoteCommandHandler` (remote module): serializes over a `Transport` port.
  All handlers are asynchronous (ADR-0014): they return `AsyncResult<CommandResult>`, completion is
  delivered on the UI thread, and the UI never blocks on a handler.
- **Commands carry metadata** (label, enabled-state property path, default bindings), so menus,
  toolbars and shortcuts are built from the same command.
- **State in.** `PropertyStore` holds typed values keyed by path. Widgets bind to paths. Writers are
  local application code or the remote module applying `PropertyChanged` messages. Change
  notifications are delivered on the UI thread.
- **Remote protocol** (remote module): versioned handshake, then `InvokeCommand`, `CommandResult`,
  `SetProperty`, `PropertyChanged`, and later `CreateWidget`/`DestroyWidget` for remotely built UIs.
  Transports are adapters: TCP, Unix domain socket or named pipe, and in-memory `LoopbackTransport`
  for tests. Encoding: MessagePack (ADR-0018).

## Consequences
+ The same UI can serve as an in-process editor or a frontend for an external engine or tool.
+ Undo/redo, macro recording and scripting can be added later as router middleware.
− Stringly-typed ids need validation. A command/property registry rejects unknown ids in debug builds.

## Amendment 1 (2026-12-10): callbacks first, commands later
### Context
The roadmap of 2026-12-09 (`docs/epics/README.md`) puts working widgets and GPU rendering ahead of
the `CommandRouter` and `PropertyStore` (EPIC-009), which have no consumer yet. Blocking the first
button on them delays everything else.

### Decision
- **Widgets may expose direct callbacks** (e.g. `Button::onClick`) and plain setters (e.g.
  `Label::setText`) until EPIC-009 lands. Callbacks are invoked synchronously on the UI thread from
  the widget's intent handling, and must stay fast (ADR-0014's rule that slow work is not done in
  intent handling still holds).
- **Commands and bindings layer on top later**, without rewriting widgets: a command is emitted by an
  adapter installed as the callback, and a property binding calls the setter. The widget's own API
  stays callback- and setter-based.
- The rest of this ADR (command and property model, remote protocol) is unchanged and still the
  target for remote frontends.

### Consequences
+ The first interactive widgets and examples ship without waiting for EPIC-009.
− Until EPIC-009, a widget's callbacks are in-process only; a remote frontend needs the command layer.
