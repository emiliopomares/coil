# ADR-0016: MCP server for agent control
Status: Accepted (2026-11-01)

## Context
Coil applications must be controllable and inspectable by AI agents from day one, using the Model
Context Protocol (MCP: JSON-RPC 2.0 with tools, resources and notifications).

## Decision
- **Layering.** `modules/mcp` contains the protocol logic as pure, testable code: JSON-RPC message in →
  messages out, mapped onto `AutomationService`, `CommandRouter`, `PropertyStore` and frame capture.
  **Transports** are adapters in `backends/`: Streamable HTTP on loopback (primary, since GUI apps are
  long-running and agents attach to them) and stdio (when the agent host launches the app). The
  supported MCP spec revision is pinned in the module, and the server negotiates during `initialize`.
- **Tools (initial set; each added by its own spec):**
  | Tool | Purpose |
  |------|---------|
  | `ui_snapshot` | Semantic tree (filtered, paginated, depth-limited) with version |
  | `ui_find` | Query nodes by id, role, name or state |
  | `ui_perform` | Perform an action (activate, set_value, focus, scroll, expand, select, drag) on a node |
  | `ui_wait_for` | Wait for a condition with a timeout (async completion) |
  | `ui_screenshot` | PNG of a window, a node's bounds or a region; optional overlay of node ids (“set-of-marks”) |
  | `commands_list` / `command_invoke` | Discover commands (with metadata) and invoke them; returns the async result or an operation id |
  | `operation_status` / `operation_cancel` | Track and cancel async operations (ADR-0014) |
  | `properties_get` / `properties_set` | Read and write bound state |
  | `workspace_list` / `workspace_apply` | Inspect and switch dock layouts |
- **Resources:** `coil://ui/tree`, `coil://windows`, `coil://commands` with subscriptions → change
  notifications driven by automation change events.
- **Threading.** The transport runs on its own I/O thread. Every UI access is marshaled through
  `UiDispatcher`, and responses complete asynchronously. The MCP layer never touches widgets directly.
- **Security (non-negotiable):**
  - **Off by default**; enabled explicitly by the application (and optionally by a CLI flag or env var
    the app chooses to honor).
  - HTTP binds to loopback only, requires a per-session bearer token, and validates `Origin`
    (DNS-rebinding protection).
  - **Capability tiers** configured by the app: `observe` (snapshot, screenshot, read properties),
    `interact` (perform, wait), `command` (invoke commands, set properties). Plus a per-command
    allowlist or denylist via command metadata (`agentExposed`).
  - Sensitive nodes are redacted in snapshots and masked in screenshots. Every agent action is
    audit-logged through the `Logger` port.
- **Implementation.** No mature official C++ MCP SDK is assumed. We implement the JSON-RPC/MCP subset we
  need behind our own interfaces, so protocol revisions only touch `modules/mcp`. Requires a JSON codec
  (nlohmann/json in `modules/json`, ADR-0018).
- **Dogfooding.** Claude Code can attach to example apps through this server to verify features
  end to end.

## Consequences
+ Agents work semantically (ids, roles, actions) with screenshots as visual confirmation.
+ The same surface is a powerful end-to-end test harness.
− A remote-control surface is security-sensitive. Defaults stay locked down, and changes to these
  rules require an ADR.
− We track MCP spec evolution ourselves.

## Amendment 1 (2026-12-18): the first version, as built
Status: Proposed (2026-12-18), for the user's review. The user asked for MCP to come first, with
screenshots, and for components that can be kept out of them; this records how it was built.

- **Modules.** `automation` (depends on `core` and `platform`), `json` (its own reader and writer,
  so no third-party header enters `modules/`: ADR-0018's nlohmann/json row is not needed), `mcp` (depends on `automation`, `core`, `json` and `platform`) and the backend
  `mcp_http` (cpp-httplib kept private). `tools/layering.json` gains the edges to `platform`.
- **Acting as a user.** `AutomationService::perform` sends input from a virtual device (its own
  pointer id) through each window's input path, so focus rules, key bindings and the app's
  shortcuts apply. In the examples, `automation::VirtualInput` wraps the real input source: what an
  agent does comes out with what the user does, in the same loop, and the agents' requests run on
  the UI thread before each poll. Actions: click, double_click, right_click, focus, type, key (with
  modifiers), scroll, hover, drag_to.
- **Not in screenshots.** `Widget::setScreenshotHidden(true)` keeps a widget and its subtree out of
  agents' screenshots: they show a plain grey box there. Sensitive widgets (passwords) are covered
  too, and their values never appear in snapshots. With direct presentation (OpenGL), a screenshot
  draws the frame again before reading it back, since the shown buffer cannot be read after a swap.
- **Tools.** Observe: `ui_windows`, `ui_snapshot` (with depth), `ui_find` (by id, or role and part
  of the name), `ui_screenshot` (PNG), `properties_get`, `commands_list`. Interact: `ui_perform`.
  Command: `command_invoke`, `properties_set`. A tool above the server's tier is neither listed nor
  run. Commands are offered only when the application lists them. Every call is written to the
  audit callback.
- **Protocol.** MCP revision 2025-06-18; `initialize`, `ping`, `tools/list` and `tools/call`;
  notifications get no answer. Stateless: no session id and no server-initiated messages yet.
- **Transport.** POST `/mcp` on 127.0.0.1 only, JSON answers (202 for notifications), a bearer
  token (random 32 hex digits unless given; 401 otherwise), an Origin that is not this machine's is
  403, GET is 405. The socket is bound without `SO_REUSEPORT` (httplib's default), so no other
  process can listen on the same port and take the token. Requests wait at most 30 s for the UI
  thread.
- **Examples.** `click_me`, `widget_gallery`, `video_editor`, `material_editor` and `viewport`
  take `--mcp`, `--mcp-tier=observe|interact|command` (default interact) and `--mcp-port=<n>`, and
  print the URL, the token and the `claude mcp add` command on stderr. Off without `--mcp`.
- **Not yet.** `ui_wait_for` and change notifications, resources and subscriptions, commands in
  the examples, menu items and other parts drawn by one widget as nodes of their own, torn-off and
  popup windows, stdio transport, workspace tools.

## Amendment 2 (2026-12-19): waiting, commands and the stdio transport
Status: Proposed (2026-12-19), for the user's review. All four points are built; the user approved
building the stdio transport on 2026-12-19.

- **Waiting (built).** `ui_wait_for` (Observe tier) waits until a widget, by id or by role and
  part of its name, meets a condition (exists, gone, enabled, disabled, focused, selected,
  checked, unchecked, expanded, collapsed, visible, hidden; optionally a value or a name), for at
  most 20 s. The UI thread never blocks: `McpServer::respond` answers "not yet", and the HTTP
  transport hands the same message in again every 50 ms until it is answered or its 30 s run out.
  This takes the place of change notifications, which would need a server-to-client stream.
- **Parts as nodes (built).** `Widget::automationParts` lets a widget show what it draws itself as
  nodes under its own id: menu items, menu-bar titles, tree rows and their fold arrows, dock tabs,
  scene icons. Actions on a part hit its own rectangle. `ui_perform` takes a point inside the
  widget, modifiers on presses, and the start and button of a drag.
- **Commands (built).** An application offers its commands and properties through
  `AutomationService::offerCommands` (or `ScopedCommands`), naming the commands agents may run;
  the server lists the command and property tools only while there is an offer. The material
  editor offers its menu actions this way (`undo`, `save`, `export-image`, ...), at the Command
  tier only, which `--mcp-tier=command` must ask for.
- **Stdio transport (built).** `--mcp-stdio` reads JSON-RPC messages, one per line, from standard
  input and writes each answer on a line of standard output, nothing for a notification, for
  clients that start the application themselves
  (`claude mcp add app -- ./material_editor --mcp-stdio`). Only the process that started the
  application holds the pipes, so there is no token and no port; the tiers apply as with HTTP.
  The examples then log to standard error. `mcp_http::StdioTransport` reads on its own thread and
  hands each message to the UI thread in order, one at a time, so a `ui_wait_for` holds the
  messages after it until it ends (20 s at most). At the end of the input it says so in the log;
  the application stays open until it is closed (agent hosts end it as well). A read blocked on
  standard input cannot be ended portably, so when the application closes first that thread is
  left to end with the process. `--mcp-stdio` alone opens no port; `--mcp` or `--mcp-port` with it
  opens both.
