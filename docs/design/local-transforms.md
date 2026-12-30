# Design note: parent-local transforms

Status: proposal, not scheduled. Written during the robustness pass (Step 21)
to record the trade-offs before anyone starts.

## Problem

`SceneObject.transform` is world-space (`include/eg/engine/Scene.hpp`:
"Hierarchy grouping; transform values remain world-space"). `parentId`
groups objects but does not compose transforms:

- Moving a parent does not move its children; there is no inheritance.
- Reparenting silently changes the child's relative offset (world values
  are kept, so the spatial relationship to the new parent jumps).
- The gizmo edits the world matrix, so there is no way to edit an object's
  offset within its parent - the most common hierarchy workflow in other
  editors.

Every consumer is world-based today: bounds/picking (`WorldBounds` in
`SceneViewportRenderer.cpp`), the gizmo (`ImGuizmo::Manipulate` on the
world matrix), rendering (world matrix per object), and events
(`ObjectProperty` values are documented as world units in
`EventSheet.hpp`).

## Options

A. **Stay world-space (status quo).** Zero migration; every consumer
   already works in world space. Hierarchy remains organizational only.

B. **Parent-local storage.** `transform` becomes the offset from the
   parent; world matrices are composed per use. Children follow parents,
   reparenting keeps the relative offset (or can optionally keep world
   position with an explicit compensation), and the gizmo edits local
   offsets.

C. **World in file, local in memory (or vice versa).** Rejected: two
   representations to keep in sync is strictly worse than either.

## Migration (option B)

- File format: bump the scene format (v21 -> v22). On loading v21,
  compute each object's local transform as
  `inverse(parentWorld) * world`, resolving parents first (parent ids are
  already validated acyclic by `ReplaceObjects`). Objects without a
  parent keep their transform unchanged. v22 files store locals.
  Mixed-version projects across machines are handled by the existing
  manifest `engineVersion` field; older builds refuse v22 rather than
  misread it.
- World composition: a per-scene cache keyed by `StructureRevision`
  (which already bumps on list shape/order changes) recomposes world
  matrices lazily. Bounds, picking and rendering read composed worlds.
- Events are the hard part. Event properties (`PositionX`, rotations,
  `PutAroundObject`, `SeparateObjects`, ...) are authored against world
  values. Changing their meaning would silently alter existing sheets.
  Recommendation inside option B: keep event-facing values world-space;
  accessors compose on read and convert on write (inverse parent world).
  Cost: per-access composition, acceptable because accessors already go
  through `ObjectMetrics`-style helpers, but it must be measured.
  The alternative (events become local) is a breaking content change and
  needs an explicit per-sheet migration decision, not a silent flip.
- Gizmo: manipulate the local matrix; apply the delta to the local
  transform. This is the user-visible win.
- Runtime instances: dead slots and slot reuse (`runtimeDead`,
  `runtimeGeneration`, `runtimeSource`) must compose through live
  ancestors only; a dead ancestor's children need a defined rule (treat
  as roots while dead, matching how other consumers already skip dead
  objects).
- Undo: snapshots store objects verbatim, so they carry whichever
  representation the scene uses; no special handling beyond the format
  bump.

## Tests

- Migration round-trip: build a 3-level hierarchy in v21 world values,
  load as v22, assert composed world matrices equal the originals.
- Parent move: moving a parent moves child world bounds; gizmo-editing a
  child does not move the parent.
- Event fixture: a sheet reading `PositionX` and writing
  `SetPosition` produces identical world positions before and after
  migration.
- Picking: clicking a child whose parent moved still hits the child.
- Reparent: assign a new parent and assert the chosen semantics (keep
  local offset vs keep world position) explicitly.

## Recommendation

Option B only as a deliberate, standalone feature step - and only after
the event-semantics decision (world-valued properties, local storage) is
accepted explicitly, because that decision is the long pole. First
measure whether real projects use `parentId` at all; if hierarchies are
rare in practice, option A is defensible and B can wait indefinitely.
Do not bundle this with any file-format work other than its own v22 bump.
