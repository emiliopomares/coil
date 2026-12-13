# SPEC-0052: Read and set a window's screen position

| Field | Value |
|-------|-------|
| Status | Approved |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-13 |
| Module(s) | `coil::platform`, `platform_sdl3` backend |
| Epic | Docking, slice 1 (tear-off panels) |
| Related ADRs | ADR-0012, ADR-0004 |
| Depends on | SPEC-0003, SPEC-0005 |

> **Scope Gate checklist.**
> - [x] One concern, explainable in two sentences
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria
> - [x] Touches ≤ 2 modules; no new dependency or layering edge
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is empty

---

## 1. Problem / Motivation
Tearing a docked panel off into its own window needs two things. The new window must open where the pointer is. A drag that starts in one window and ends in another must be compared in one coordinate space. The `WindowSystem` port knows each window's size but not where it is on screen.

## 2. Scope
- Add `ScreenPoint`, a point in the desktop's coordinate space, in the same units as `WindowSize`.
- Add an optional `position` to `WindowDesc`. When it is not set, the OS chooses the position, as it does today.
- Add `WindowSystem::position(id)` and `WindowSystem::setPosition(id, point)`. Their default implementations return `ErrorCode::Unavailable`, as `setCursor` does, so existing implementations still compile.
- Implement both in `FakeWindowSystem`, plus a `userMove(id, point)` control that simulates the user dragging the window.
- Implement both in the SDL3 adapter with `SDL_GetWindowPosition` and `SDL_SetWindowPosition`. At creation, use `SDL_WINDOWPOS_UNDEFINED` when no position is given.

## 3. Out of Scope
- A `Moved` window event (the position is read when needed).
- Global pointer queries, borderless windows, parent or owned windows, "always on top".
- Multi-monitor details beyond what the OS reports in its shared desktop coordinates.

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/platform/include/coil/platform/window_system.hpp
namespace coil::platform {
/// A point on the desktop, in the same units as WindowSize; (0, 0) is the OS's desktop origin.
struct ScreenPoint {
    std::int32_t x = 0;
    std::int32_t y = 0;
    friend constexpr bool operator==(ScreenPoint, ScreenPoint) = default;
};

struct WindowDesc {
    // ... existing fields ...
    /// Where the window's content top-left goes; nullopt lets the OS choose.
    std::optional<ScreenPoint> position;
};

class WindowSystem {
public:
    /// The screen position of `id`'s content top-left. NotFound for an unknown window.
    [[nodiscard]] virtual foundation::Expected<ScreenPoint> position(WindowId id) const;
    /// Moves `id` so its content top-left is at `point`. NotFound for an unknown window.
    [[nodiscard]] virtual foundation::Expected<void> setPosition(WindowId id, ScreenPoint point);
};
} // namespace coil::platform
```

### 4.2 Acceptance criteria
1. The base `WindowSystem` returns `Unavailable` from `position` and `setPosition`.
2. `FakeWindowSystem`: a window created with a `position` reports that position. A window created without one reports a fixed default, and each new window is offset from the previous one.
3. `FakeWindowSystem`: `setPosition` and `userMove` change what `position` reports. An unknown id gives `NotFound` from all three.
4. SDL3 adapter: a window created at a position reports it, within the OS's rounding. After `setPosition`, `position` returns the new point. This test runs only where SDL can create windows, like the existing adapter tests.

## 5. Open Questions
None.
