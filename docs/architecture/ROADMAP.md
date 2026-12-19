# Roadmap: from today's widgets to a Slate-class editor toolkit

> Status: **Active** (2026-12-16). Requested by the user after the comparison with Unreal's Slate.
> It sets the order of work. It does not replace ADRs, and [PRODUCT-SCOPE.md](PRODUCT-SCOPE.md) §2
> still says what Coil leaves out.

## How the work runs
- Each step is one working slice: code, tests, an example that uses it, then one commit after
  `tools/check.sh` passes.
- Steps run in order without asking. Only the decisions in "Needs the user" wait for an answer, and
  steps that depend on them are placed late so nothing else stops.
- A widget goes into `modules/widgets` only when an example uses it. Examples then drop their own
  versions.
- Widgets take callbacks and plain setters first (CLAUDE.md §2). Binding to commands and properties
  comes in stage 5.

## Stages

### 0. Finish what is open
| Step | Result |
|------|--------|
| 0.1 | `material_editor`: canvas with a live preview in every node |
| 0.2 | Native macOS menu bar and file dialogs (ADR-0021) |

### 1. Foundation
| Step | Result |
|------|--------|
| 1.1 | Core: visibility and enabled state for every widget, inherited by children |
| 1.2 | Layout panels as widgets: row, column, grid, wrap, and a switcher that shows one child |
| 1.3 | `ScrollView` with scroll bars |
| 1.4 | Popup layer: tooltips, nested menus, dialogs with any buttons |
| 1.5 | `Theme`: one set of colours and sizes that every widget style can be made from |
| 1.6 | `Image` widget and image brushes: scaled, tinted, nine-slice |

### 2. Text and values
| Step | Result |
|------|--------|
| 2.1 | Clipboard port; editing intents (move by word, select, delete, copy, paste) |
| 2.2 | `TextField`: caret, selection, undo, placeholder, validation |
| 2.3 | `Checkbox`, radio group, `Slider`, `ProgressBar`, draggable `NumberField`, vector fields |
| 2.4 | `Label` wrapping, ellipsis and several lines |
| 2.5 | `Toolbar` and shared commands (name, icon, shortcut, enabled, checked), used by menus too |
| 2.6 | `material_editor` finished with these: files, menus, toolbar, unsaved-changes dialog |

### 3. Data and layout
| Step | Result |
|------|--------|
| 3.1 | Virtualised `ListView`: only visible rows exist; single and multiple selection |
| 3.2 | `TableView` (sorting, column widths), `TileView`, multiple selection and rename in `TreeView` |
| 3.3 | Drag and drop between widgets in `core`: payload, preview, accept or reject |
| 3.4 | Saved and restored dock layouts (ADR-0012) — needs decision B |

### 4. Editor widgets
| Step | Result |
|------|--------|
| 4.1 | Collapsible section; details panel built from a description of the data |
| 4.2 | Colour picker, search box, breadcrumbs, notifications |
| 4.3 | Node graph and timeline moved from the examples into the library |
| 4.4 | Curve editor |
| 4.5 | Widget inspector on the automation tree |
| 4.6 | Menu bar drawn by Coil, for Windows and Linux |

### 5. Depth
| Step | Result |
|------|--------|
| 5.1 | Performance budgets and a stress example (EPIC-015), then partial layout and paint caching |
| 5.2 | Animation: eased values driven by the frame clock |
| 5.3 | Subtree transforms and opacity, shadows |
| 5.4 | Commands and properties with binding (EPIC-009) |
| 5.5 | Font fallback and emoji; input methods; multi-line and rich text editing |
| 5.6 | Right-to-left text and localisation — needs decision C |
| 5.7 | Vulkan backend (ADR-0009 order), then Metal |
| 5.8 | Menus and tooltips that may leave the window (borderless popup windows) |
| 5.9 | Plugin host (ADR-0011), touch, pen and gamepad, screen-reader bridges |

### 6. Agents (MCP, ADR-0016)
| Step | Result |
|------|--------|
| 6.1 | `automation`: snapshots, finding by id, actions through a virtual input device, screenshots that cover what is hidden from them |
| 6.2 | `json`: values to JSON and back |
| 6.3 | `mcp`: JSON-RPC and the tools, by tier, with an audit log |
| 6.4 | `mcp_http`: loopback, token and Origin checks |
| 6.5 | `--mcp` in every example |
| 6.6 | `ui_wait_for`, commands in the examples, tree rows, all tabs, the viewport's icons and view buttons as nodes; the stdio transport (ADR-0016 Amendment 2) |

### 7. What a Unity-like editor needs from its interface
The engine's own side (play mode, assets, scenes, scripting) is not Coil's. These are what its
editor's interface still lacks.

| Step | Result |
|------|--------|
| 7.1 | Undo and redo: `core::UndoHistory` (steps, groups, merging, the saved point), used by both editors |
| 7.2 | Scene view tools: move, rotate and scale handles, snapping, rectangle selection, one selection shared by outliner, view and details |
| 7.3 | Details panel extensions: an application's own editor for a type of property, assets dropped onto fields |
| 7.4 | The viewport's own toolbar, content browser and console replaced by the library's `Toolbar`, `TileView` and `ListView` |

## Needs the user
| | Decision | Recommended | Blocks |
|-|----------|-------------|--------|
| C | A library for right-to-left text (ADR-0018) | SheenBidi (Apache-2.0) for the bidirectional order, libunibreak (zlib) for line breaks; HarfBuzz already shapes | 5.6 |

Decided on 2026-12-18 by the user: A (ADR-0021 accepted), B (`docking` may depend on `json`), D
(clang-tidy runs several files at once and covers `.mm` files), E (ADR-0022 accepted; MoltenVK from
Homebrew), F (ADR-0023 accepted; one integration test of the shared build in the gates).

## Progress
A step is listed here once its commit is on `main`, so the list and the gates agree.

| Step | State |
|------|-------|
| 0.1, 0.2 | Done |
| 1.1 | Done |
| 1.2, 1.3 | Done; used by `material_editor` and the content browser in `viewport` |
| 1.4 | Done: tooltips, nested menus, dialogs with any buttons. Menus still stay inside their window; popup windows move to stage 5 |
| 1.5, 1.6 | Done: `Theme`; `ImageView`; tinted, smooth, partial and nine-slice images in both renderers |
| 2.1, 2.2 | Done: `Clipboard` port, `Edit` intents, `TextField` |
| 2.3 | Done: `Checkbox`, `RadioGroup`, `Slider`, `ProgressBar`, `NumberField`, `VectorField`; shown in the new `widget_gallery` example |
| 2.4 | Done: `render::layoutText`; labels wrap, end in an ellipsis and take several lines; dialogs and tooltips wrap |
| 2.5 | Done: `ActionSet` (one description for menus, tool buttons and shortcuts) and `Toolbar` |
| 2.6 | Done: `material_editor` opens and saves `.coilmat` files, with menus, a toolbar and the unsaved-changes dialog |
| 3.1 | Done: `ItemSelection`, `ItemView` with `ListView` and `TileView`: a million items cost as much as those in view |
| 3.2 | Done: `TableView`, several items and rename in `TreeView`; seen in `widget_gallery` and in the Outliner of `viewport` |
| 3.3 | Done: drags run by `IntentRouter` (`Widget::startDrag`, `dragOver`, `takeDrop`), in lists and trees through `ItemDragging`, shown by `DragLayer`. Within one window; views do not scroll by themselves near an edge yet |
| 4.1 | Done: `Expander`; `DetailsPanel`, built from a description of the properties; it shows the object selected in `viewport` |
| 4.2 | Done: `ColorPicker`, and `ColorField` that opens it in the new `Popup`; `SearchBox` and a filter for `TreeView`; `Breadcrumbs`; `NotificationLayer` |
| 4.3 | Done: `GraphCanvas`, which both node editors now use, and `TimelineView`, used by `video_editor`; an application derives from them and keeps its own data |
| 4.4 | Done: `Curve` and `CurveEditor`; a tone curve over the histogram in `video_editor`, and a row in `widget_gallery`. One key is selected at a time |
| 4.5 | Done: `WidgetInspector`, in `widget_gallery` and `material_editor` (F12): the tree of widgets, a picker, and what each widget says about itself |
| 4.6 | Done: `MenuStrip`, a `platform::MenuBar` inside the window. `material_editor` uses it where the platform has none, and everywhere with `--window-menus` |
| 5.1 | Done: what is clipped away is no longer painted, and `frame_cost` prints what large interfaces cost. With OpenGL (release build, Apple silicon, 1600 x 1000) painting and drawing take about 2 ms or less in every scene, a graph of 2,000 nodes included. So partial layout and paint caching are left out until something needs them: laying out 10,000 rows outside a list, 6 ms, is the only cost they would save |
| 5.2 | Done: `Transition` (an eased value), `Widget::frameTime()`, `requestNextFrame()` and `requestFrameAfter()`. The caret blinks and an `Expander` folds smoothly; `Theme::motion` sets how fast, zero for not at all |
| 5.3 | Done: `Theme::shadow` under menus, lists, dialogs, tooltips, notifications and dragged things; `Widget::setOpacity()` and `Painter::pushOpacity()`; popups and notifications fade. Each thing drawn fades by itself, without a layer in between. `Widget::setRenderScale()` and `ScaleBox` draw and hit a subtree larger or smaller, with sharp text; the gallery's "Interface size" uses it. Rotation is left out: clips and rectangles are axis-aligned in every renderer. A `Viewport` in a `ScaleBox` is stretched |
| 5.4 | Done: `foundation::Value`, `PropertyStore` with `bind()`, `CommandRouter` (the four policies, progress, cancelling), `ThreadPool` behind the `TaskScheduler` port, `UiTaskQueue`, `WindowSystem::wake()`. `material_editor` exports a picture in the background. Left for when something needs them: `Value`s of bytes, vectors and colours, command timeouts, coroutines |
| 5.5 (part 1) | Font fallback: characters the font lacks come from the first fallback font that has them (`FreeTypeTextEngine::setFallbacks`, `useSystemFallbacks` for the system's fonts), each glyph with its own font. Colour glyphs, as layers or PNG pictures, in both renderers: emoji, flags and skin tones show, and a flag is one character when editing. Input methods and multi-line text are still to come |
| 5.5 (part 2) | Input methods: text being composed (accents, Chinese, Japanese and so on) comes as `ComposeText` and shows underlined at the caret of a text field, the part being converted more thickly, until it is entered; the input method's suggestions show next to the caret (`Widget::textInputArea`). Multi-line and rich text are still to come |
| 5.5 (part 3) | Text on several lines: `TextField::createMultiLine` wraps at its width and scrolls with the caret and the wheel; Enter starts a line, Up and Down keep to the caret's x, Home and End go to the edges of the line as it shows, Page Up and Down by the lines that show; selections and compositions show on each line they take. `TextLayout::starts` says where each line starts. The widget gallery has a field of notes. Rich text is still to come |
| 5.5 (part 4) | Rich text: `render::layoutRichText` lays out spans in styles of their own (font, size, colour) on shared baselines, wrapping between words across spans; `widgets::RichLabel` shows markup such as `Press <key>Cmd+E</> to export`, with the styles named by the application. The widget gallery has a row of it. Not yet: links that can be clicked, bold and italic without a font of their own, rich text that can be edited. Step 5.5 is done |
| 5.8 | Menus that may leave the window: a `Popup` or `ContextMenu` that would cross the window's edge goes past it in a popup window of its own (`WindowDesc::popup`, `Widget::requestPopupWindow`, UiWindow rule 9), square and with the OS's shadow; where there are no popup windows it stays inside as before. The material editor's node menu does so near the right edge. Not yet: tooltips, popup windows with OpenGL (direct presentation), and checking it by hand in a real window |
| 6.1–6.5 | Agents over MCP (ADR-0016 Amendment 1): every example takes `--mcp`; an agent can read the semantic tree, act on widgets as a user would (their shortcuts included) and take screenshots in which widgets hidden from them are covered. Checked end to end with the widget gallery and the material editor run headless and driven over HTTP |
| 6.6 (part 1) | Menu items, open submenus and menu-bar titles are nodes of their own (`Widget::automationParts`); `ui_perform` takes a point inside the widget, modifiers on presses, and the start and button of a drag |
| 6.6 (part 2) | What an agent driving `viewport` found it could not see: the rows of every `TreeView` (with their fold arrows), every tab of a dock stack, the scene icons (by object) and the view buttons, the content cards and folders; a text field is named after its placeholder |
| 6.6 (part 3) | `ui_wait_for` waits, without blocking the UI thread, until a widget meets a condition (the HTTP transport asks again every 50 ms); applications offer commands through `AutomationService::offerCommands`, and `material_editor` offers its menu actions (`undo`, `save`, `export-image`, ...) at the Command tier. Change notifications are left out, `ui_wait_for` stands in for them |
| 6.6 (part 4) | Stdio transport (ADR-0016 Amendment 2): every example takes `--mcp-stdio`, for agent hosts that start it (`claude mcp add gallery -- ./widget_gallery --mcp-stdio`), and then logs to standard error. Checked headless with the widget gallery: initialize, tools, a search and a screenshot over its pipes. A notification over HTTP is now answered 202 at once instead of after 30 s |
| 7.1 | Done: `core::UndoHistory` records what the application changed, with groups, steps that join while a value is dragged, and the saved point. `material_editor` keeps its history there now; in `viewport` the outliner's renames and moves and the details' edits are undone with Cmd/Ctrl+Z and redone with Cmd/Ctrl+Shift+Z. Not yet: Edit menus in `viewport`, a panel listing the history |
| 7.2 (part 1) | `widgets::TransformGizmo`: handles that move (arrows), turn (rings) and scale (boxes, and one in the middle for all axes) whatever is selected in a 3D view, given only where a world point shows on screen; drags come out in world units, keep to steps while snapping (Cmd/Ctrl held, or always), and Escape puts them back. In `viewport` they sit on the selected object, W, E and R pick them, a drag is one undo step, and the details show rotation and scale too. Not yet: handles in the object's own axes; checked by hand in a real window |
| 7.2 (part 2) | One selection of several objects, shared: rows chosen in the outliner ring their icons in the view; Cmd/Ctrl+click on an icon adds its object or takes it out; Cmd/Ctrl+drag in the view draws out a rectangle that selects the objects whose icons it covers (with Shift, adds them), while a plain drag still orbits. The handles sit in the middle of the selected objects and move them all, each turning and scaling about its own place, in one undo step; the details show the last one chosen. Step 7.2 is done but for handles in the object's own axes. Not yet: editing several objects at once in the details (7.3), checked by hand in a real window |
| 7.3 (part 1) | `widgets::AssetField` and `AssetProperty`: a details row that refers to something of the application's by name and takes what is dragged onto it (any `DragPayload` the property accepts), ringed while it would, with a cross that clears it. `CustomProperty` editors are now read again with the panel and report their edits (`CustomEditing`), so an application can write its own editor for a type once and use it in every row of that type. `Viewport::setDrop` lets a view take drops. In `viewport` the content cards are core drags now (the drag ghost follows the router; `DragLayer` leaves unlabelled payloads to their source), and a mesh's Mesh and Texture rows take an FBX or texture card dropped on them, one undo step each. Not yet: editing several objects at once (mixed values), lists in the details, a picker that lists the assets |
| 7.3 (part 2) | Several objects in the details: `NumberField::setMixed` and `VectorField::setMixed` show a dash where values differ until the user changes them (that change reaches all, even to the same number); `NumberProperty::mixed`, `VectorProperty::mixed` and `VectorProperty::setPart`, which sets one axis and leaves the others as each object has them. In `viewport` the details of a multiple selection show how many and the transform they share, and one edit (a drag joins) is one undo step for all. Text fields leave Undo and Redo to the application once what was typed is committed, so Cmd/Ctrl+Z after an edit in the details undoes it in the scene. Not yet: mixed booleans, colours, choices and asset fields; lists in the details; a picker that lists the assets |
| 5.9 (part 1) | Touch, pens and gamepads. Each finger and each pen is a pointer of its own, which says what kind it is (`PointerKind`) and how hard it presses; gamepad buttons are bound like keys, and by default move the focus, activate and cancel. Not yet: pinching and panning with two fingers, sticks, repeating a held button, and checking it on a real touch screen, pen or gamepad |
