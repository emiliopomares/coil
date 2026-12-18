---
name: coil
description: How to build editor-style UI in Coil — which library widgets to use (Theme, lists, tables, trees, fields, actions, toolbar, drag and drop) and how to draw custom ones that match the look and feel of the viewport demo — the node editor (nodes, ports, curved wires, palette drag-in), the content browser icons and cards, and the drag ghost. Use when adding or restyling a Coil widget, panel, card, icon, drag-and-drop interaction or node/graph view, so new UI matches the existing aesthetic.
---

# Coil editor look and feel

The reference implementations are in `examples/viewport/` (and, for paths, gradients and charts, `examples/video_editor/`):

| What | Files |
|---|---|
| Node editor (a `coil::widgets::GraphCanvas` over its own graph, ghost preview) | `node_canvas.hpp/.cpp`, `node_graph.hpp/.cpp` |
| Node palette (drag a node type into the canvas) | `node_palette.hpp/.cpp` |
| Scene outliner (a `coil::widgets::TreeView` of the scene, kind swatches) | `scene_outline.hpp/.cpp`, `connectOutliner` in `viewport_app.cpp` |
| Icons pinned over the 3D view (projected per frame, shared selection with the outliner) | `scene_icons.hpp/.cpp` |
| Floating navigation buttons in a view corner (zoom, reset, overlay toggle) | `view_toolbar.hpp/.cpp` |
| Content cards, icons, drag ghost and drop highlight | `content_browser.hpp/.cpp`, `content_icons.hpp/.cpp` |
| Icon source art (PNG, RGBA) | `examples/viewport/assets/` |

Read the matching file before you build something similar. Copy its structure, not just its colours.

## 0. Use the library first

Most of what an editor needs is in `modules/widgets` already. Look there before you draw anything, and write a custom widget only for what is really special (a canvas, a chart, a card).

| Need | Use |
|---|---|
| Colours, sizes and widget styles | `Theme` (`theme.hpp`): take styles from `theme.buttonStyle()` and its siblings, and change a colour once, in the theme |
| Text, wrapped or cut with an ellipsis | `Label` + `setFlow`; in your own `paint`, `render::layoutText` and `drawText` |
| Values | `TextField`, `NumberField`, `VectorField`, `Slider`, `Checkbox`, `RadioGroup`, `ProgressBar`, `Dropdown` |
| Colours | `ColorField`, or `ColorPicker` where there is room for it |
| The properties of something | `DetailsPanel`: describe them, and it makes the rows |
| Finding and going back | `SearchBox` with `matchesSearch` (and `TreeView::setFilter`), `Breadcrumbs` |
| Something over the rest | `Popup` for any content, `NotificationLayer` for messages |
| Commands in menus, tool bars and shortcuts | `ActionSet` + `Toolbar`, `ContextMenu`, `platform::MenuBar` (the platform's, or else a `MenuStrip`): describe each action once |
| Many items | `ListView`, `TileView`, `TableView` (only items in view have a widget), `TreeView` |
| Choosing items | `ItemSelection`, with `SelectionMode::Multiple` for Shift and the command modifier |
| Nodes and wires | `GraphCanvas`: derive from it, give it the graph with `setGraph`, and take its hooks (connect, move, menu, a node's body); see `node_canvas.cpp` (small) and `material_editor/canvas.cpp` (sliders and previews in nodes) |
| Clips over time | `TimelineView`, in the same way; see `video_editor/timeline_view.cpp` |
| A value along a line (animation, falloff, tone) | `Curve` + `CurveEditor`; without background and grid it lies over something else, as over the histogram in `video_editor` |
| Other scripts and emoji | `text_freetype::useSystemFallbacks(engine)` and `engine.setPngDecoder(image_spng::decodePng)` in `main`; nothing else changes |
| Text in several styles (key hints, names in another colour) | `widgets::RichLabel::create(context, shaper, baseStyle, {{"key", keyStyle}}, "Press <key>Cmd+E</> to export")`; it wraps at its width like a wrapped Label |
| Text on several lines (notes, descriptions) | `TextField::createMultiLine(context, shaper, clipboard, style, rows, text)`: same callbacks as a one-line field; it commits when focus leaves, not on Enter |
| Letting coding agents drive an app (MCP) | Take `--mcp` with `agent_access::AgentAccess` (examples/common) in `main`, give the app its `input()`, and show each UiWindow with `coil::automation::ScopedWindow{automation, ui, "main"}`. Keep private content out of screenshots with `widget.setScreenshotHidden(true)`; give widgets stable ids with `setAutomationId` |
| A widget of your own that shows something past the window's edge | `requestPopupWindow(core::PopupRequest{.kind = platform::PopupKind::Menu, .area = box})` while it would cross the edge and `context().popupWindowsAvailable()`; nullopt when it closes. Paint square when `isInPopupWindow()`. `Popup` and `ContextMenu` already do this |
| Input methods in a widget of your own that takes text | Handle `core::ComposeText` (show `text` at the caret, replacing the selection, until a `TextInput` enters it or an empty one drops it), and return the caret from `textInputArea()`. `LineEditor` does both |
| Short texts in your own `paint` | `TextCache` |
| Dragging | `ItemDragging` on lists and trees; else `Widget::startDrag`, `dragOver`, `dragLeft`, `takeDrop`, with a `DragLayer` at the root |
| Pictures and icons | `ImageView`; the view of `Painter::drawSurface` for tint, smoothing, a part of the picture and nine-slice |
| Scrolling, splitting, tabs | `ScrollView`, `Splitter`, `docking::DockSpace` |
| Questions and hints | `AlertDialog`, `Widget::setTooltip` + `TooltipLayer` |
| Something that moves by itself | a `Transition`, read with `frameTime()` while measuring or painting; ask for the next frame with `requestNextFrame()` (an `invalidate()` made there is lost). See `Expander` |
| Something that floats over the rest | `painter.drawShadow(box, radii, style.shadow)` before the box, with `Theme::shadow`; fade it with `Widget::setOpacity()`, or a part of it with `painter.pushOpacity()` |
| Something to zoom | put it in a `ScaleBox`. Between widgets then use root coordinates: `toRoot(bounds())` when you open a popup, `fromRoot()` when you place something at a given point |
| Work that takes longer than a frame | a command: `CommandRouter::add` a handler that returns `tasks::runOn(background, ...)`, `send()` it, and `PropertyStore::bind` its `progress` or `running` to a setter. Copy what the work reads. See `material_editor/export_image.cpp` |
| Finding out what is on the screen | `WidgetInspector`: F12 in `widget_gallery` and `material_editor` |

Examples that use them: `examples/widget_gallery/` (every value widget and a table), `examples/material_editor/` (actions, menus, toolbar, files, dialogs) and `examples/viewport/` (outliner with rename and dragging).

## 1. Palette

The UI is dark and low in contrast. Surfaces are blue-grey, and colour appears only where it means something: a kind, a state or a target. Write colours as `constexpr Color kName = Color::fromHex(0xRRGGBBAAU);` in the anonymous namespace of the `.cpp`.

**Surfaces, darkest to lightest**

| Role | Hex |
|---|---|
| 3D viewport fill | `101014` |
| Console fill | `141418` |
| Canvas / grid area background | `15151A` |
| Status bar | `17171C` |
| Panel header (dropdown strip) | `1A1A20` |
| Side pane (folders) | `1B1B21` |
| Panel / palette fill | `1E1E24` |
| Grid lines (1 DIP, every 24 DIPs) | `1D1D24` |
| Card fill | `24242C` |
| Node body, palette row | `2A2A33` |
| Row hover | `2E2E3A` |
| Row pressed | `3A3A48` |
| Node border (1 DIP) | `4A4A56` |
| Card hover / drag border (1 DIP) | `6A6A7A` |

**Text:** primary `E8E8EC`, node titles `F2F2F5`, row text `D0D0D8`, port labels `B4B4C0`, dim text `9A9AA6`, and text on a light header `1A1A1A`.

**Kind colours** (header strips, swatches, accent bars):
- Node kinds: Source `2E7D32` (green), Add `1565C0` (blue), Result `6A1B9A` (purple).
- Content kinds: texture `C62828` (red), FBX `F2C230` (amber).
- Give each new kind its own saturated mid-tone in the same family (Material 700–800 shades). Use the same colour everywhere that kind appears: the palette swatch, the node header and the drag ghost.

**State colours:**
- Idle port `6A6A78`.
- Connected wire or port `8AB4F8` (soft blue).
- Wire being dragged, and its anchor port, `F2C230` (amber).
- Valid drop target port `66BB6A` (green).
- Drop-zone highlight `4C9AFF`, drawn as a 3-DIP border around the target rect.

## 2. Shapes

The `Painter` draws rectangles (`fillRect`, `fillRoundedRect`, `strokeBorder`), text (`drawGlyphRun`), surfaces (`drawSurface`), and, since SPEC-0054, paths:

- `fillPath(path, paint, rule)` fills a `render::Path`.
- `strokePath(path, StrokeStyle{width, cap, join, miterLimit, dashes}, paint)` strokes one.

Every paint can be a solid `Color` or a linear, radial or sweep gradient. Prefer the rect primitives for boxes, because they are cheaper. Use paths for anything curved or diagonal.

- **Card or node:** `fillRoundedRect(rect, CornerRadii::all(6), body)`. Then fill the header strip with only the top corners rounded, `CornerRadii{.topLeft = 6, .topRight = 6}`, in the kind colour. Then `strokeBorder(rect, all(6), 1, border)`.
  - Node header height 26, card header height 22.
  - Corner radius 6 for cards and nodes, 4 for list rows.
- **List row with a kind swatch:** a rounded row with radius 4. Over its left edge, fill a 4-DIP-wide strip rounded only on the left (`.topLeft`, `.bottomLeft`) in the kind colour. Start the text at 2× padding.
- **Disc:** `fillRoundedRect` of a `2r × 2r` square with `CornerRadii::all(r)`. Use it for ports (r = 6, hit radius 10). A `Path::addCircle` filled with `fillPath` works too, for example with a sweep gradient for a colour wheel.
- **Curve (wire):** one `Path` per wire, `moveTo(from).cubicTo(c1, c2, to)` with the control points from `coil::widgets::wireCurve(from, to)`, stroked 3 DIPs wide with round caps and joins.
  - The control points sit horizontally at ±max(40, |dx| · 0.5). A wire therefore always leaves an outlet to the right and enters an inlet from the left, even when it runs backwards.
- **Selection and guides:** stroke with `dashes = {6, 4}`, for example a selected clip's outline in `video_editor` or the preview's thirds.
- **Charts:** build the outline once per data change and `fillPath` it under a gradient, then `strokePath` the same path for a crisp edge (`video_editor`'s histogram).
- **Hierarchy (outliner, folder tree):** use `coil::widgets::TreeView`. Do not build rows by hand.
  - Feed it `TreeItem`s with stable ids, and give each item its kind's colour as the `swatch`; groups get no swatch.
  - Unfold the root at start, and log selections, folds and activations through the injected callback.
- **Overlays on a 3D view:** add them as children of the `Viewport` widget.
  - Override `hitTest` so they take only the points over their own shapes; orbit, pan and zoom then work everywhere else.
  - Draw a dark translucent disc or pill (`1A1A20` at 80–85 %) with a 1.5-DIP line icon on it. Use the kind's colour for a scene object and `D0D0D8` for a tool. A selected or toggled-on item is drawn in `4C9AFF`.
- **Grid:** after the background fill, draw 1-DIP `fillRect` lines every 24 DIPs.
- **Ghost (preview while dragging):** draw the real thing with every colour's alpha × 0.45 (the `faded(color, ghost)` helper). Leave interactive bits such as ports off the ghost.

Paint order inside a canvas: background and grid, then links, then nodes (the last in the list is on top), then the wire being dragged, then the ghost preview.

Each `fillPath` or `strokePath` is tessellated whenever it is painted. A path of a few hundred points costs about 0.1 ms in an optimised build and 2 ms in Debug. Rebuild big paths only when their data changes.

## 3. Text

- Font size 14 for the app (`kFontSize`) and 13 inside the content browser.
- Measure every static string once, at `create()`, with `render::measureText(shaper, font, size, text)`. Keep the `MeasuredText` and paint its `run`.
- To centre text vertically in a band: `y = top + (bandHeight - text.size.height) / 2 + text.baseline`.
- Inset text 12 DIPs from a node's edge. Left-align inlet labels at `port.x + 12`. Right-align outlet labels so they end at `port.x - 12`.

## 4. Icons

The icons are PNG art in `assets/`, drawn 1:1 as renderer surfaces. They are never scaled by the GPU at draw time.

- `ContentIcons` (`content_icons.cpp`) keeps one surface per kind at `side × displayScale` pixels. It remakes the surface only when that pixel size changes, which is why `update(scale)` runs every frame.
- Downscaling uses `resampled()`: an area average weighted by alpha, so transparent pixels add no colour to the edges. Use it for any new icon and do not use nearest-neighbour.
- Sizes: card icon 72 DIPs, centred under the header with an 8-DIP gap. Drag-ghost icon 28 DIPs.
- Call `release()` on the surfaces once frames have stopped.

## 5. Drag and drop

Every drag works the same way, so the content browser, palette and canvas feel like one app. For a new drag between widgets, let the router run it (§0): it does the threshold, the capture and Escape, and these rules say what to show. Follow the steps below by hand only inside one canvas.

1. **Press** on the source: reply `Reply::handled().capturePointer()` and remember the press point. Do nothing visible yet.
2. **Move** past a 4-DIP threshold (`kDragThreshold`, `kPaletteDragThreshold`): the drag begins. Below the threshold a press-release is a click, and a click must not add or move anything (there is a test for this).
3. **During the drag**, show what will happen:
   - **Content cards:** a floating `DragGhost` overlay follows the pointer at +8, +8. It is a 160×40 rounded card in `24242CCC` (80 % alpha) with a 4-DIP kind-colour bar on the left and a 28-DIP icon, then the name. Over a valid target, the target rect gets the 3-DIP `4C9AFF` border.
   - **Node palette:** the canvas paints a ghost node (alpha 0.45) centred on the pointer, only while the pointer is over the canvas (`accepts(pos)`).
   - **Wires:** an amber wire from the anchor port to the pointer. It snaps to a valid target port, which lights green.
4. **Release:**
   - Over a target: perform the drop. Round positions to whole DIPs and centre the item on the pointer.
   - Anywhere else: drop nothing.
   - In both cases, clear the preview and reply `releasePointer()`.
5. **Report** every change as one readable line through the injected callback, for example `"node added: Add #2 at (125, 109)"` or `"link made: Source #1.value -> Add #2.a (replacing ...)"`. The demo sends these to the console log.

Hit-testing respects z-order: test the topmost item first, and an item on top hides the ports and items under it. The port takes priority over the node body. Pressing empty canvas is left unhandled so parents can use it.

**Files from the OS.** Files dragged in from Finder or Explorer arrive as one `DropFiles` intent: the paths, plus the drop position. It goes to the widget under the drop, never to a pointer captor.
- Handle it like a release over a target: work out what is under `position` and report what happened with one log line per file, for example `"imported: a.png at 00:05:00 on V2"` or `"not imported: <why>"`.
- Inject file reading, such as an `ImageLoader`, so tests can use a fake. See `ClipTimeline` and `Editor::importStills` in `examples/video_editor/`.

## 6. Structure and tests

- Keep the model pure and separate from the widget, so the rules can be unit-tested without UI. For example, `NodeGraph` holds the connect/replace/cycle rules, and `NodeCanvas` shows it and reports the edits.
- Widgets are created with `static Expected<std::unique_ptr<T>> create(...)`, which measures text up front. Gesture state is a `std::variant<std::monostate, ...>`.
- Pass the report callback and other collaborators in. Never use globals.
- Tests drive real intents (`PointerDown/Move/Up`) on a sized root, and assert on the model plus the recorded draw list. For example, each wire is one `FillMesh` equal to `tessellateStroke` of its `wireCurve()`.
  - See `examples/viewport/tests/node_editor_test.cpp` and the end-to-end `NodeEditorDemo` test in `viewport_app_test.cpp`.
- Lint rules that this style of code often trips:
  - No `operator[]` on spans or vectors: use `.at()`, `std::next` or `front()`/`back()`.
  - No optional access that clang-tidy cannot prove safe.
  - Cognitive complexity ≤ 25: move gtest checks into helpers.
