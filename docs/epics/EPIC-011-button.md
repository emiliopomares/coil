# EPIC-011: Button

| Field | Value |
|-------|-------|
| Status | Done |
| Date | 2026-11-01 |
| Origin | "Can we plan forward into placing some interesting content? (say a button …)" (2026-11-01) |

## Goal
Coil has its first interactive widget: a labelled `Button` (together with `Label` from EPIC-010). It reacts visually to hover, press, focus and disabled state, triggers activation from any device (pointer click or `Activate` intent), and ships a runnable `"Click me"` counter demo immediately — without blocking on async `CommandRouter`, `PropertyStore`, or `AutomationService`.

## Done when
- `Label` and `Button` (`widgets` module) are built through the public widget tree API (ADR-0005 Amendment 1).
- `Button` paints its own background for each state (normal, hover, pressed, focused, disabled) and holds a `Label` child for its text.
- Activation invokes its `onClick` callback on a pointer click (down and up inside) or an `Activate` intent while focused, and never while disabled. (Wiring to `CommandRouter` / `PropertyStore` is a later optional upgrade under EPIC-009.)
- Basic `AutomationNode` metadata is published (role button, name from label, enabled state).
- **Milestone 2:** a runnable example (`examples/click_me`) shows a `"Click me"` button and a `Label` reading `"Clicked N times"` on `UiWindow`, backed by deterministic unit tests.

## Out of scope
- Styling and theming systems, icons, toggle and radio buttons, keyboard shortcuts and accelerators, tooltips, async `CommandRouter` / `PropertyStore` bindings (deferred to EPIC-009), `AutomationService` / MCP integration (deferred to EPIC-014), golden-image pixel tests.

## Delivery Plan (Vertical Slice — Track A in CLAUDE.md)
Deliver as **one cohesive vertical slice** (no 4-spec split needed):
1. `widgets` module: `Label` (single-line text, clipping, start/centre/end alignment) + `Button` (visual states, pointer click + `Activate` intent, `onClick` callback, basic `AutomationNode`) + unit tests.
2. `examples/click_me`: runnable `"Click me"` counter demo on `UiWindow`.

## Notes
- Depends only on already-completed work (`EPIC-008`, `EPIC-010` specs 1–4, `EPIC-016`, `EPIC-013` / `SPEC-0050`).
- `CommandRouter` (EPIC-009) and `AutomationService` (EPIC-014) can layer cleanly on top later without rewriting `Button`.

## Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-11-01 | Epic proposed (roadmap) | |
| 2026-11-02 | `Button` is a composite holding a `Label` child (ADR-0005 Amendment 1) | Emilio Pomares |
| 2026-11-02 | Epic approved | Emilio Pomares |
| 2026-12-10 | Delivered as one vertical slice (Track A): `widgets` module (`Label`, `Button`) and `examples/click_me`, with unit tests; Milestone 2 reached; Status → Done | — |
