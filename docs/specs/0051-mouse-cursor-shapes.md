# SPEC-0051: Mouse cursor shapes: widgets choose the cursor, windows show it

| Field | Value |
|-------|-------|
| Status | Done |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-13 |
| Module(s) | `coil::platform`, `coil::core` (plus a `Splitter` consumer in `coil::widgets`) |
| Epic | — (ADR-0020 viewport demo follow-up) |
| Related ADRs | ADR-0007, ADR-0020 |
| Depends on | SPEC-0003 (window port), SPEC-0042 (capture), SPEC-0043 (hover), SPEC-0049 (UiWindow input) |

> **Scope Gate checklist**
> - [x] One concern: the widget under the pointer (or its captor) chooses a cursor shape, and the
>   window shows it, e.g. a resize cursor over a splitter's divider
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria (6)
> - [x] Touches 2 modules plus one widget; no new dependency or layering edge
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is empty

---

## 1. Problem / Motivation
Dragging a splitter's divider gives no hint before the press: the cursor stays an arrow. Editors
show a resize cursor over dividers, an I-beam over text, and so on. Widgets know where those
regions are; the window system knows how to show cursors. This spec connects the two, in a way
that does not depend on the device: a pointer without a visible cursor (touch, pen) ignores it.

## 2. Scope
- `platform::CursorShape` and `WindowSystem::setCursor(WindowId, CursorShape)`, implemented by
  the fake and the SDL3 adapter.
- `Widget::cursor(Point)`: the shape a widget wants, or none (defer to the parent).
- `IntentRouter::cursor()`: the shape worked out after each positioned intent.
- `UiWindow` shows the router's shape in its window when it changes.
- `Splitter` wants a resize cursor over its divider and during a drag.

## 3. Out of Scope
- Custom (image) cursors, hiding the cursor, cursor position warping.
- Per-pointer cursors (a single mouse cursor per window).
- Cursors for other built-in widgets (Button, Label, Viewport); they can override `cursor` later.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/platform/include/coil/platform/window_system.hpp
enum class CursorShape : std::uint8_t { Arrow, IBeam, PointingHand, ResizeHorizontal,
                                        ResizeVertical, Move };
class WindowSystem {
    // Default: Unavailable.
    [[nodiscard]] virtual Expected<void> setCursor(WindowId id, CursorShape shape);
};

// modules/core/include/coil/core/widget.hpp
class Widget {
    // Default: std::nullopt.
    [[nodiscard]] virtual std::optional<platform::CursorShape> cursor(foundation::Point) const;
};

// modules/core/include/coil/core/routing.hpp
class IntentRouter {
    [[nodiscard]] platform::CursorShape cursor() const;
};
```

### 4.2 Behavioral rules
1. `setCursor` MUST record `shape` as the window's cursor and show it whenever the mouse is over
   that window. It MUST fail with NotFound for a window that is not live.
2. Where the platform has one cursor shared by all windows (SDL), the shape of the window the mouse
   is over MUST be shown: set at once if the mouse is over it, otherwise when the mouse enters it.
3. Showing is best effort: a platform without a shape MUST keep showing a cursor (its default or
   the current one) and `setCursor` still succeeds.
4. `Widget::cursor(position)` returns the shape the widget wants with the pointer at `position`
   (root coordinates), or nullopt to leave the choice to its parent. It is asked while the
   pointer is over the widget, or while the widget has captured the pointer (anywhere).
5. After routing an intent that has a position, the router MUST set `cursor()` to the first shape
   wanted along that intent's route, deepest widget first, asked **after** delivery (so a press
   that starts a drag can change it), skipping widgets destroyed during delivery; Arrow if no
   widget wants one or nothing was hit. Intents without a position (keyboard) MUST NOT change it.
   It is Arrow before any such intent.
6. After `UiWindow::handleInput` has routed the intents of an event of its window, it MUST call
   `setCursor` with the router's shape if that differs from the shape last accepted, and only
   then. A failed call is retried with the next input of the window. Input of other windows MUST
   NOT change the cursor.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| `setCursor` on an unknown or destroyed window | NotFound |
| Window system without a cursor (default implementation) | Unavailable; UiWindow retries on the next input |
| Platform lacks the requested shape | Success; the current cursor stays |
| Widget wanting a shape is destroyed during delivery | Skipped; its ancestors decide |

### 4.4 Threading and lifetime
UI thread only, like the rest of the window port and the router. The SDL adapter owns the system
cursors it creates and destroys them before shutting video down.

## 5. Acceptance criteria
| AC | Test |
|----|------|
| CU1 | `WindowSystemContract.CU1_SetsEveryCursorShapeOnLiveWindowsOnly` (fake and SDL3) |
| CU2 | `FakeWindowSystem.CU2_RecordsTheLastCursorPerWindow` |
| CU3–CU10 | `Cursor.*` in `modules/core/tests/cursor_test.cpp` (rules 4–5) |
| CU11–CU12 | `UiWindowInput.CU11_*`, `UiWindowInput.CU12_*` (rule 6) |
| Splitter | `Splitter.TheDividerAndADragShowAResizeCursorAcrossTheSplit` |

## 6. Changelog
| Date | Author | Change |
|------|--------|--------|
| 2026-12-13 | — | Created and implemented. |
