# EPIC-013: UI host: windows that drive widget trees

| Field | Value |
|-------|-------|
| Status | Done |
| Date | 2026-11-07 |
| Origin | Roadmap to Milestone 2 (2026-11-07): "I want to go for D", the "Click me" button. No epic yet connects a window, its widget tree, input and rendering |

## Goal
An application gives Coil a window and a root widget, and Coil does the rest: it lays the tree out
when the window changes size or scale, turns the window's input into routed intents, and repaints and
presents only when something changed. Examples and applications stop wiring this by hand.

## Done when
- A `UiWindow` (in `core`) binds one `WindowSystem` window, one `RenderBackend` target and one root
  widget. A resize or scale change re-lays out the tree and redraws.
- Raw input from that window goes through the input mapping (EPIC-007) and intent routing (EPIC-016)
  to the widgets, in DIPs.
- A widget that changes its appearance (for example, hover) or state invalidates itself. The
  invalidation requests a frame from the frame scheduler (EPIC-003 spec 2); nothing repaints while
  nothing changed.
- Frames reach the screen through `RenderBackend::capture` (EPIC-006 spec 5) and
  `WindowSystem::presentImage` (SPEC-0022), until a GPU backend presents directly.
- Everything is tested on the fake window system, `SoftwareRenderBackend` and `FakeClock`.

## Out of scope
- Multiple windows sharing one tree, docking and floating panels (EPIC docking).
- GPU presentation, vsync and continuous animation (EPIC-003 specs 3–4, GPU epics).
- Dirty-region (partial) repaint.

## Specs (in dependency order)
*Planned specs are listed by name. A spec gets its number only when its file is created.*

| # | Spec | Status | Depends on |
|---|------|--------|------------|
| 1 | [SPEC-0048](../specs/0048-ui-window.md): `UiWindow`: bind window, render target and root widget; layout and repaint on resize and scale | Done | EPIC-008 spec 4; EPIC-006 spec 5 |
| 2 | [SPEC-0049](../specs/0049-ui-window-input.md): Input pipeline: the window's raw input → intent mapping → routing into the tree | Done | 1; EPIC-007 spec 3; EPIC-016 specs 2–5 |
| 3 | [SPEC-0050](../specs/0050-widget-invalidation.md): Invalidation: widgets request repaints; frames are scheduled, coalesced and skipped when idle | Done | 1; EPIC-003 spec 2 |

## Notes
- No new layering edge: `core` already depends on `platform`, `render` and `tasks`.
- ADR-0005 (retained tree), ADR-0007 (intents), ADR-0009 (rendering), ADR-0010 (UI thread).
- EPIC-016 spec 6's example (formerly EPIC-008 spec 8) becomes the first user of `UiWindow` instead of wiring things by hand.

## Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-11-07 | Epic proposed (roadmap to Milestone 2) | |
| 2026-11-07 | Epic approved (roadmap to Milestone 2) | Emilio Pomares |
| 2026-12-10 | Spec 3 done; epic Done | — |
