# SPEC-0053: Docking slice 1: tab stacks, tear-off into windows, re-dock

| Field | Value |
|-------|-------|
| Status | Approved |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-13 |
| Module(s) | `coil::docking` (new) |
| Epic | Docking, slice 1 |
| Related ADRs | ADR-0012, ADR-0004, ADR-0005 |
| Depends on | SPEC-0052 |

> **Scope Gate checklist.**
> - [x] One concern, explainable in two sentences
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria
> - [x] Touches ≤ 2 modules; the new `docking` module and its `tools/layering.json` entry (§2) were approved by the user on 2026-12-13.
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is empty

---

## 1. Problem / Motivation
Editor panels (Console, File explorer, Node editor, 3D viewport) are fixed in place. Users must be able to:
- group panels as tabs;
- drag a tab out of the window so it opens in its own OS window;
- drag that tab back onto any tab bar to dock it again.

## 2. Scope
- **New module `modules/docking`.** Its `tools/layering.json` entry changes from `["core", "widgets", "automation", "json"]` to `["core", "widgets", "layout", "render", "platform"]`.
  - `render` is needed to paint tabs and measure their titles.
  - `platform` is needed for `WindowId` and `ScreenPoint`.
  - `layout` covers anything else `widgets` uses for layout.
  - All three are already dependencies of `widgets`, so no dependency starts pointing in a new direction.
  - `automation` and `json` are dropped until those modules exist. They come back with workspaces.
- **`DockModel`**: pure data, with no widgets or windows.
  - It holds tab stacks (`TabStack{id, panels, active, floating}`) and the panels they contain (`Panel{id, title}`).
  - Its operations validate their arguments and change nothing on an error: `addStack`, `addPanel`, `activate`, `move` (reorder within a stack, or into another stack), `detach` (into a new floating stack with a screen rect) and `close`.
  - A floating stack that loses its last panel is removed. A docked stack may be empty.
- **`TabStackView`**: a widget with a tab bar (one tab per panel, the active tab highlighted) above a content area. The content area shows only the active panel's widget.
  - Pressing a tab activates it.
  - Dragging a tab past a 4-DIP threshold starts a dock drag.
- **`DockSpace`** owns the model, the panel widgets and the stack views, and keeps the widget trees in step with the model.
  - It moves panel widgets between trees with `takeChild` and `addChild`. All windows share one `UiContext`, so handles stay valid.
  - It turns a drag into screen coordinates using the source window's `position()` (SPEC-0052).
  - On release over any tab bar, in any window, it calls `move`, inserting the panel at the tab under the pointer.
  - On release outside every window, it calls `detach` and asks a `FloatingWindows` interface to open a window. The app implements that interface: it creates the OS window, its renderer and the `UiWindow`. The new window is placed so its tab bar sits under the pointer.
  - When a floating stack empties, it asks `FloatingWindows` to close that window.
- **Drag feedback:** a translucent tab follows the pointer in the source window, and the target tab bar gets a 3-DIP `4C9AFF` border with an insertion mark. This matches the existing drag ghost.

## 3. Out of Scope
- Splits in the model, and docking to an edge to make a new split. The demo keeps its existing Splitters around the stacks. This is slice 2.
- Workspace save and load (JSON), the panel type registry, and plugin panels.
- `DragBegin/Update/End` intents for gamepad and touch. This slice drives drags with `Pointer*` intents, as every widget does today.
- Closing panels from the UI (the model supports `close`; no close button yet).
- Moving a floating window by its tab: the OS title bar moves it.

## 4. Behavior Specification

### 4.1 Public API (outline)
```cpp
// modules/docking/include/coil/docking/dock_model.hpp
namespace coil::docking {
struct PanelId { std::uint32_t value = 0; friend auto operator<=>(PanelId, PanelId) = default; };
struct StackId { std::uint32_t value = 0; friend auto operator<=>(StackId, StackId) = default; };
struct ScreenRect { platform::ScreenPoint origin; foundation::Size size; };
struct Panel { PanelId id; std::string title; };
struct TabStack {
    StackId id;
    std::vector<PanelId> panels;
    std::size_t active = 0;              // index into panels; 0 when empty
    std::optional<ScreenRect> floating;  // set for a torn-off stack
};
class DockModel {
public:
    [[nodiscard]] StackId addStack();
    [[nodiscard]] foundation::Expected<PanelId> addPanel(StackId stack, std::string title);
    [[nodiscard]] foundation::Expected<void> activate(PanelId panel);
    [[nodiscard]] foundation::Expected<void> move(PanelId panel, StackId to, std::size_t index);
    [[nodiscard]] foundation::Expected<StackId> detach(PanelId panel, ScreenRect rect);
    [[nodiscard]] foundation::Expected<void> close(PanelId panel);
    [[nodiscard]] const TabStack* stack(StackId id) const noexcept;
    [[nodiscard]] std::optional<StackId> stackOf(PanelId panel) const noexcept;
    [[nodiscard]] const Panel* panel(PanelId id) const noexcept;
    [[nodiscard]] std::span<const TabStack> stacks() const noexcept;
};
}

// modules/docking/include/coil/docking/dock_space.hpp
namespace coil::docking {
/// Opens and closes the OS windows that floating stacks live in. Implemented by the app.
class FloatingWindows {
public:
    virtual ~FloatingWindows() = default;
    /// Opens a window at `rect` whose root shows `view`. Returns the new window's id.
    [[nodiscard]] virtual foundation::Expected<platform::WindowId>
    open(ScreenRect rect, std::unique_ptr<core::Widget> view) = 0;
    [[nodiscard]] virtual foundation::Expected<void> close(platform::WindowId window) = 0;
};
class DockSpace { /* create(context, shaper, font, size, WindowSystem&, FloatingWindows&),
                     addPanel(stack, title, unique_ptr<Widget>), stackView(stack) to place in a
                     window's tree, model(), onChange(callback reporting a line per change) */ };
}
```
The exact signatures are settled in code review. The model API above is the contract the tests use.

### 4.2 Acceptance criteria
1. **Model, reorder:** `move` within a stack reorders its panels, and the moved panel becomes active. A bad index or unknown id gives an error and leaves the model unchanged.
2. **Model, between stacks:** moving a panel to another stack removes it from the first, and the first stack's active index stays valid. A floating stack left empty is removed. A docked stack left empty stays.
3. **Model, detach:** `detach` creates a floating stack holding only that panel, with the given rect. Detaching the only panel of a floating stack gives an error, because there is nothing to tear off.
4. **TabStackView:** paints one tab per panel with the active tab highlighted. Only the active panel's widget is in the content area and receives input. Pressing a tab activates it.
5. **Reorder by drag:** dragging a tab along its own bar and releasing moves it to the slot under the pointer.
6. **Tear-off:** dragging a tab past the window's edge and releasing outside every window asks `FloatingWindows::open` to open a window at the pointer's screen position. The panel's widget moves into that window's view, and the source stack no longer shows it.
7. **Re-dock:** dragging a floating window's tab onto another window's tab bar, using screen coordinates from each window's `position()`, moves the panel into that stack at the slot under the pointer. Once the floating stack is empty, `FloatingWindows::close` is called for its window.
8. **No-op drop:** releasing anywhere inside a window but not on a tab bar leaves the model and the widget trees unchanged.

### 4.3 Demo (Track A, after this spec)
In the viewport demo, the Console, File explorer, Node editor and 3D viewport become dockable tabs in two stacks, replacing the two panel dropdowns. When the 3D viewport is torn off, it remakes its surface in the new window's renderer, because each window has its own GL context.

## 5. Open Questions
None.
