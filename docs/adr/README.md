# Architecture Decision Records

Each ADR records one decision: context, decision, consequences. Statuses: `Proposed` → `Accepted`
(by the user) → optionally `Superseded by ADR-XXXX`. Accepted ADRs are binding. To change one, write
a new ADR that supersedes it.

| ADR | Title | Status |
|-----|-------|--------|
| [0001](0001-language-and-toolchain.md) | Language, build system, dependencies | Accepted (incl. Amendment 1) |
| [0002](0002-quality-gates-and-ci.md) | Lint, warnings, sanitizers, CI matrix | Accepted |
| [0003](0003-testing-strategy.md) | Testing framework and strategy | Accepted |
| [0004](0004-layered-hexagonal-architecture.md) | Layered hexagonal architecture | Accepted |
| [0005](0005-retained-widget-tree.md) | Retained widget tree, ownership, handles, registry | Accepted (incl. Amendment 1: built-ins are ordinary clients) |
| [0006](0006-layout-model.md) | Two-pass layout in logical units | Accepted (amended by 0019) |
| [0007](0007-device-agnostic-input.md) | Device-agnostic input via intents | Accepted (incl. Amendment 1: typed raw input events) |
| [0008](0008-commands-out-state-in.md) | Commands out, state in (local or remote) | Accepted (Amendment 1) |
| [0009](0009-rendering-abstraction.md) | DrawList and RenderBackend port; GPU surfaces | Accepted (incl. Amendment 1: software first; Amendment 2: closed vocabulary; linear, radial and sweep gradients; Amendment 3: `render` may depend on `tasks`; Amendment 4: vector paths tessellated in `render`, gradients in every backend) |
| [0010](0010-threading-model.md) | Threading model | Accepted |
| [0011](0011-plugin-abi.md) | Native C++ plugins with a build fingerprint | Accepted |
| [0012](0012-docking-and-workspaces.md) | Docking as model/view; serializable workspaces | Accepted |
| [0013](0013-error-handling.md) | Error handling and contracts | Accepted |
| [0014](0014-async-command-handling.md) | Asynchronous command handling | Accepted |
| [0015](0015-semantic-automation-tree.md) | Semantic automation tree | Accepted (Amendment 1) |
| [0016](0016-mcp-server.md) | MCP server for agent control | Accepted (Amendment 1, the first version as built: Proposed) |
| [0017](0017-frame-capture.md) | Frame capture and software reference renderer | Accepted |
| [0018](0018-third-party-dependencies.md) | Third-party dependencies | Accepted (OpenGL loader row amended by 0020) |
| [0019](0019-layout-engine-and-modifiers.md) | Layout engine module, box constraints, modifier chains (amends 0006) | Accepted |
| [0020](0020-opengl-render-backend.md) | OpenGL render backend, standalone and embedded (amends 0009, 0018) | Accepted |
| [0021](0021-native-menu-bar-and-file-dialogs.md) | Native menu bar and file dialogs | Accepted |
| [0022](0022-vulkan-render-backend.md) | Vulkan render backend (amends 0018, layering) | Accepted |
| [0023](0023-plugin-host.md) | Plugin host: loading, registries and the first plugin (builds on 0011; amends layering) | Accepted |
