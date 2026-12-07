# EPIC-008: Widget tree

| Field | Value |
|-------|-------|
| Status | Approved |
| Date | 2026-11-01 |
| Origin | Roadmap to a button (2026-11-01) |

## Goal
Coil has a retained widget tree (ADR-0005). Widgets are referenced by generational `WidgetHandle`s,
carry modifier chains (ADR-0019), lay out, paint into a `DrawList`, and publish semantic automation
data (ADR-0015). Routing intents to widgets is [EPIC-016](EPIC-016-widget-input-routing.md).

## Done when
- `UiContext`, a `Widget` base and `WidgetHandle` exist; stale handles resolve to empty.
- Parents own children. Adding and removing children works, and handles of removed widgets go stale.
- Widgets lay out through the layout engine using their modifier chains.
- A paint traversal produces a `DrawList` with correct clipping.
- Every widget publishes an `AutomationNode` (role, name, value, state, actions, stable
  `AutomationId`), and a tree snapshot can be taken. A widget can also publish **virtual
  sub-elements** for parts that are not widgets (for example, the links of a node editor).

## Out of scope
- Standard widgets beyond a minimal panel (`widgets` module: Label in EPIC-010, Button in EPIC-011).
- Commands and property binding (EPIC-009), the `AutomationService`, MCP, styling and theming,
  animation, dirty-region rendering.

## Specs (in dependency order)
| # | Spec | Status | Depends on |
|---|------|--------|------------|
| 1 | [SPEC-0035](../specs/0035-ui-context-widget-and-handle.md): `UiContext`, `Widget` base, `WidgetHandle` (generational registry) | Done | EPIC-007 spec 3 (`core` exists) |
| 2 | [SPEC-0036](../specs/0036-widget-tree-ownership.md): Tree ownership and mutation; stale handles | Done | 1 |
| 3 | [SPEC-0037](../specs/0037-widget-layout.md): Widget layout through modifier chains | Done | 2; EPIC-004 |
| 4 | [SPEC-0038](../specs/0038-widget-paint-traversal.md): Paint traversal into a `DrawList`, with clipping | Done | 3; EPIC-006 spec 1 |
| 5 | Hit testing, pointer-intent routing and pointer capture | Moved to EPIC-016 (specs 1–4) | — |
| 6 | Focus and keyboard-intent routing (`Navigate`) | Moved to EPIC-016 (spec 5) | — |
| 7 | [SPEC-0039](../specs/0039-automation-nodes-and-snapshot.md): `AutomationNode` per widget and tree snapshot | In Progress | 2 |
| 8 | Example: hover- and focus-aware panels | Moved to EPIC-016 (spec 6) | — |
| 9 | Virtual automation sub-elements (parts that aren't widgets, such as a node editor's links); after Milestone 2 | Planned | 7 |

## Notes
- ADR-0005 (incl. Amendment 1: built-ins are ordinary clients), ADR-0006/0019, ADR-0007, ADR-0010 (UI thread), ADR-0015.
- Specs 5 and 7 grew on 2026-11-02 (reference use cases). If either is too large for one spec when
  drafted, it splits, and so does the epic.
- The widget **type** registry (`WidgetTypeId` and factories, ADR-0005) is not part of this epic; it
  comes with its first user (the remote or plugin epic). "Registered" in the done-when list means
  registration in the `UiContext` (SPEC-0035 rule 8).
- Eight specs is at the epic's practical limit. If one grows during drafting, split the epic rather
  than the rules.

## Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-11-01 | Epic proposed (roadmap) | |
| 2026-11-02 | Spec 8's panel is a custom widget defined in the example, proving ADR-0005 Amendment 1 (folded into spec 8 to keep the epic at eight specs) | Emilio Pomares |
| 2026-11-02 | Custom hit shapes and pointer capture (spec 5) and virtual automation sub-elements (spec 7), for the node-editor use case | Emilio Pomares |
| 2026-11-07 | Epic approved (roadmap to Milestone 2) | Emilio Pomares |
| 2026-12-05 | Type registry left to its first user's epic (SPEC-0035 Q1) | Emilio Pomares |
| 2026-12-07 | Spec 9 added: virtual sub-elements split from spec 7 (SPEC-0039 Q1), after Milestone 2 | Emilio Pomares |
| 2026-12-07 | Specs 5, 6 and 8, and the routing, focus and example done-when items, moved to EPIC-016 (spec 5 split into hit testing, routing, capture and hover) | Emilio Pomares |
