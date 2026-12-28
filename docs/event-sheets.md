# Event Sheets

Event Sheets are per-scene visual logic. A sheet is saved inside the scene
document and runs in Play mode only; it is read-only while playing. Use the
**Events** / **Scene** buttons on the Play row to switch the center panel.

## Authoring

- An **event** is a set of conditions (all must pass) and a list of actions
  that run in order.
- Click a row to select it; double-click, Enter or **Edit** opens the picker.
  `+ Add condition`, `+ Add action` and `+ Add event` open it directly. Long
  rows wrap, and selected rows are highlighted.
- **Sub-events:** an event can have child events (`+ Add sub-event`, the event
  menu, or by dragging an event deeper). A child runs only when its parent's
  conditions passed, after the parent's actions, in order. Events nest up to 8
  levels with hierarchical numbers (1, 1.1, 2.1.1), indentation, connector
  lines and collapse (the triangle, Left/Right arrows, the event menu).
- **Editing many rows:** Ctrl+click toggles, Shift+click selects a range,
  Ctrl+A selects the column, Esc clears. Ctrl+C / Ctrl+X / Ctrl+V / Ctrl+D and
  Delete copy, cut, paste, duplicate and delete the selection, with the same
  items in the right-click menus. The clipboard is real text, so it works
  across events, scenes, projects and editor restarts; pasted rows get fresh
  ids and object references are remapped by name.
- **Dragging:** drag an event to reorder or nest it (Ctrl copies), or drag a
  condition/action to another event or position (Ctrl copies). Esc cancels.
- Every value is a number or an [expression](#expressions), validated as you
  type, with autocomplete and an fx palette.

## Available rows

| Group | Conditions | Actions |
| --- | --- | --- |
| **Keyboard** | Key state | n/a |
| **Mouse** | Button press/release, wheel, motion, viewport, ground plane, hover started/ended, click, drag | n/a |
| **Transform** | Position, size, rotation; angle on an axis, facing another object, angle between two rotations | Set or rotate (local or world), match rotation, look at, rotate toward an angle, put around, separate, move |
| **Collision** | Colliding, started, stopped, inside (bounds, oriented box or mesh) | n/a |
| **Transparency** | Opacity, alpha cutoff, transmission, surface type, transparency state | n/a |
| **Material** | Any PBR property | Set (instant), tween, reset |
| **Light** | Is on, casts shadows, shadow quality | Set color, on/off/toggle, shadows on/off/toggle, shadow quality |
| **Cursor** | Cursor is locked | Set cursor mode |
| **Others** | And, Or, Not (nested groups), Trigger once while true, Compare two numbers, Compare two strings, beginning of scene, scene exists, scene is paused, game/scene just resumed, scene/object preloaded, scene loading progress | Create an object, delete an object or its instances, change scene (optionally stopping the other paused scenes), pause scene and start another, return to previous scene, preload scene/object |

## Conditions and control flow

Conditions nest inside **And** / **Or** / **Not** groups (the group's own
**+ Add condition** button adds rows inside it; nesting is up to 8 levels).
Evaluation is three-state: a missing object or an undefined value is *invalid*,
which is false even under Not, and an empty group never passes. **Trigger once
while true** fires only on the tick the row is reached while it was not reached
on the previous tick (put it last). Text comparisons use small text
expressions: `"literal"`, `SceneName()`, `CurrentSceneName()`,
`PreviousSceneName()`, `SceneNameAt(n)` (the scene at stack position `n`),
and `ToString(number)`, joined with `+` (`=` and `!=` only). Number
expressions can also ask about the scene stack: `SceneExists(name)`,
`IsScenePaused(name)`, `SceneIndex(name)`, `SceneCount()`,
`SceneStackDepth()`, `ScenePreloaded(name)` and `SceneLoadingProgress(name)`
(0 to 1). The scene-name field in the picker is a dropdown of the project's
scenes when the name is picked from the list, or a free expression field.

**Create an object** makes a runtime copy at a position; following rows in the
same event then target the new instance. **Delete an object** removes that
instance (or, in the all-instances mode, every runtime copy of the source).
Rows about an object deleted during play are invalid for value reads, but
presence rows (colliding, inside, hovered, clicked, dragged, tweening) read
false: the object is simply not there, so `NOT` passes and hover/collision
ended edges fire. Lights are never created or deleted by events.

**Scene switching:** `Change scene` replaces the current scene; with
**Stop other paused scenes** set to Yes it also discards every paused scene
under it in the stack. `Pause scene and start scene` pushes another scene
over the paused one (its state is kept), and `Return to previous scene` pops
back (doing nothing at the bottom of the stack). Switches apply after the
current tick finishes, and switching to a scene that does not exist does
nothing. Renaming a scene in the scene bar rewrites the event rows that
referenced the old name (scene switches, preloads, and the scene expressions
above), so sheets keep pointing at the renamed scene. `Preload scene` /
`Preload an object`
read asset files on a background thread; `Scene is preloaded`, `Object is
preloaded` and `Scene loading progress` (0 to 1) report readiness — a missing
file keeps progress below 1.

## Expressions

Expressions can use `TimeDelta`, math functions such as `sin()`, `wrap180()`
and `angleDiff()`, and object values such as `"Cube 1".width` or
`"Cube 1".Yaw`. Rotations are Euler degrees (X pitch, Y yaw, Z roll), wrapped
to [-180, 180).

Mouse variables: `MouseX`, `MouseY`, `MouseNX`, `MouseNY`, `MouseDX`,
`MouseDY`, `MouseWheel`, `MouseGroundX`, `MouseGroundZ`.

Directional light variables (on a light object): `LightIntensity`,
`LightColorR`, `LightColorG`, `LightColorB`, `LightShadowStrength`,
`LightShadowBias`.

## Material control

Material rows cover every property in the PBR registry: numbers, colors,
enum, bool and channel values, and the 14 texture slots. They target a single
material or every slot of a model.

- **Set** writes instantly and clamps to the property's range.
- **Tween** animates a value over time with one of four easings.
- **Reset** restores the value the material had when Play started.

Texture fields have an **Add** button that opens a file dialog. Paths are
stored relative to the project root. An image from outside the project is
copied to `assets/textures/`, and a red hint appears under the field if the
path is not a valid project image. A texture condition in "Is exactly" mode
offers the texture paths already used by the sheet's actions. Rows saved with
an absolute path stay invalid until the image is picked again.

## Mouse input

While Play runs and the sheet uses the mouse, the viewport mouse belongs to
the events: the camera, selection and gizmo are suspended, the viewport shows
a "Mouse -> Events" badge, and the Play row has a **Mouse to events** toggle.
Holding `Alt` gives the mouse back to the editor temporarily.

Hover, click and drag conditions on objects pick either the topmost object or
ignore occlusion.

## Cursor control

The **Set cursor mode** action switches between Normal, Hidden and Locked.
While locked:

- The cursor is clipped in place and returns to its original position on
  release.
- The game reads raw, unaccelerated device movement. `MouseDX` and `MouseDY`
  are device counts, not pixels, so scale them in the sheet.
- `Alt`, Pause, Stop, a file dialog or losing window focus always release it.
- The viewport shows "Cursor locked - hold Alt to release".

The editor's fly camera captures the cursor the same way, in edit mode as
well as in Play.

## Math safety

Invalid math is rejected while you type. `sqrt(-1)`, `tan(90)`, `1/0` and
`1e30*1e30` are errors and cannot be added. Expressions that are only
sometimes invalid (`1/(X-5)`, `sqrt(X)`, `tan(Yaw)`) show an amber warning.

An undefined value never makes a condition true, not even under NOT. An
impossible write (a zero size or scale, a position beyond +/-10,000,000) is
refused and reported once in the Console.

| Rule | Result |
| --- | --- |
| `sin`, `cos` at 0/90/180/270 | Exactly 0, 1 or -1 |
| `tan(90 + 180k)` | Undefined; the action is skipped |
| `asin` / `acos` outside -1..1 | Undefined (not clamped) |
| `sqrt` of a negative, `ln(0)`, `0/0`, `x/0`, `x % 0` | Undefined; the action is skipped |
| `min`, `max`, `sign`, `clamp` with an undefined argument | Undefined |
| Reading a property that does not exist (width of a light) | Undefined, not 0 |
| A condition whose value is undefined | False, even when negated |

Rows saved by older versions that are no longer valid stay in the file, are
shown in red, do not run, and are listed in the Console when Play starts.
