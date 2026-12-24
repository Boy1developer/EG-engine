<div align="center">

<img src="assets/eg-engine-icon.png" alt="EG Engine icon" width="160">

# EG Engine

**A 3D scene editor for Windows and Linux, written in C++20.**

Real-time PBR renderer · FBX import · lights & shadows · Play mode

[![Windows Build](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml/badge.svg?branch=main)](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml)
[![Linux Build](https://github.com/Boy1developer/EG-engine/actions/workflows/build-linux.yml/badge.svg?branch=main)](https://github.com/Boy1developer/EG-engine/actions/workflows/build-linux.yml)
[![License: Apache 2.0 with LLVM exception](https://img.shields.io/badge/license-Apache--2.0%20WITH%20LLVM--exception-blue)](LICENSE)
![Platforms: Windows x64 | Linux x64](https://img.shields.io/badge/platform-Windows%20%7C%20Linux-0078D6)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C)
![Status: early prototype](https://img.shields.io/badge/status-early%20prototype-orange)

[Features](#features) ·
[Event Sheets](#event-sheets) ·
[Controls](#controls) ·
[Build](#build-instructions) ·
[Tests](#running-the-tests) ·
[Roadmap](#roadmap) ·
[Contributing](#contributing)

</div>

<!-- Tip: add a screenshot of the editor here, e.g.
<p align="center"><img src="assets/screenshot.png" alt="EG Engine editor" width="900"></p>
-->

---

## Overview

EG Engine is a scene editor with a real-time renderer, PBR materials, FBX
import, lights with shadows, and a basic Play mode. Scenes are edited in the
viewport, saved inside `.egproj` project files, and rendered by the built-in
renderer.

> [!NOTE]
> Physics and scripting are not implemented yet. Gameplay logic can be
> authored with [Event Sheets](#event-sheets); rigid bodies and C++ scripting
> are on the [roadmap](#roadmap).

### At a glance

| | |
| --- | --- |
| **Language** | C++20 |
| **Platform** | 64-bit Windows (Direct3D 11 capable GPU) and 64-bit Linux (Vulkan capable GPU) |
| **Rendering** | [Diligent Engine](https://github.com/DiligentGraphics/DiligentEngine) (Direct3D 11 default and Direct3D 12 optional on Windows; Vulkan on Linux) |
| **Scene format** | `.egscene` documents (JSON, v11) embedded in `.egproj` projects |
| **Model import** | Static `.fbx` |
| **Logic** | Per-scene Event Sheets (conditions and actions), run in Play mode |
| **UI** | Dear ImGui + ImGuizmo |
| **License** | [Apache-2.0 WITH LLVM-exception](LICENSE) |

### Platform support

| | Windows | Linux |
| --- | --- | --- |
| **Editor** | Yes | Yes |
| **Graphics backend** | Direct3D 11 (default), Direct3D 12 (optional) | Vulkan (the only backend) |
| **Backend picker** | Yes (startup picker, --renderer, env var) | No |
| **Window and input** | Win32 | GLFW on X11 (runs under XWayland; native Wayland is not supported yet) |
| **File dialogs** | Native Win32 | GTK 3 when available at build time |
| **User files** | %APPDATA%\EGEngine, %TEMP%\EGEngine-startup.log | $XDG_CONFIG_HOME/EGEngine, $XDG_STATE_HOME/EGEngine/startup.log |

Every editor feature is the same code on both platforms; only the graphics API, the windowing layer and the file dialogs differ.


---

## Features

### Scene editing

- **Primitives:** Cube, Capsule, Sphere, Plane, and Cylinder, plus imported
  models. Right-click the object list to add objects.
- **Properties panel:** position, rotation, scale, and material editing.
  Numeric fields take typed values (click, type, Enter) and arrow keys step
  them.
- **Selection:** click, Ctrl/Shift, and box selection, with group transforms.
- **Gizmos:** Move, Rotate, Scale, and Universal, with Local/Global space,
  Pivot/Center, and snapping. The Scale gizmo changes only object size;
  position and rotation stay untouched while dragging.
- **History:** undo/redo (including light edits), duplicate, and delete.

### Models and materials

- **FBX import** of static `.fbx` files with a live PBR preview: name, size,
  rotation, and per-slot material swaps. Extended properties such as opacity,
  clear coat, sheen, anisotropy, transmission, specular/IOR, height,
  triplanar, and double-sided are mapped from the file where present.
  - Reopen an imported model later with **Edit Object**, or edit its
    material slots in Properties.
  - Imported models and textures are copied to `assets/models/` next to the
    scene.
- **Extended PBR shading:**
  - Metallic and specular workflows, GGX Cook-Torrance
  - Normal/detail maps, clear coat, anisotropy, sheen
  - Parallax, triplanar mapping, per-map UV tiling/offset
  - ACES tone mapping and mipmaps
  - Surface types (Opaque, Cutout, Fade, Transparent) with per-material face
    culling and back-to-front transparent sorting
- **Inspector layout:** the primary controls stay visible (base color,
  albedo, metalness/roughness slider and map, normal and strength, main-map
  tiling/offset under the albedo slot). The rest is grouped under Surface,
  Maps, Emission, UV, Detail Maps, Specular, and Advanced Layers sections
  with active indicators, per-group reset, and texture thumbnails.
- **Material files:** `.egmat` material files, **Replace Material** for
  swapping in a single image, and an **X** button on each texture slot to
  clear it.

### Lights and shadows

The **Add Light** button in the toolbar opens a window for creating and
editing lights. Edits there happen on a copy until **Apply**; **Cancel**
discards them.

| | Hemisphere light | Directional light |
| --- | --- | --- |
| **What it is** | Sky + ground colors with a per-light up direction | Scene object (sun icon in the viewport) |
| **Intensity** | 0 to 8 | 0 to 16 |
| **Transform** | n/a (ambient) | Moved and rotated like other objects; scale does not apply |
| **How many** | Any number; the renderer merges them on the CPU, so shading cost does not grow with count | Several; up to **eight** are shaded at once |
| **Shadows** | Never casts shadows | Per-light color, intensity, and shadow settings |
| **Default** | n/a | New light starts at (6, 6, 6), aimed at the origin |

- Each shadow-casting directional light renders its own **cached shadow
  map** (Low 512, Medium 1024, High 2048). Maps re-render only when the
  light or casters change, so orbiting a static scene costs no shadow pass.
- Shadow strength and bias are per light. The grid does not receive shadows.
- Every non-light object has **Cast Shadow** and **Receive Shadow**
  checkboxes in Properties.
- A scene with no lights keeps the previous built-in look: a default sun and
  sky/ground ambient gradient.

### Library *(experimental)*

- **Add to Library** in Properties turns an object into a *master*; the
  Library tab lists masters with their instances.
- Instances carry the master's material, model slots, rotation, and scale
  (they spawn at the origin).
- Editing an instance's material saves it to the master and applies it to
  its copies.
- Position, rotation, and scale are per-instance: changing them affects only
  that copy. **Update Library Master** in Properties publishes an instance's
  rotation and scale to the master and copies on demand.
- The Objects list shows one row per master with its copy count. The Library
  tab lists every copy on its own row (click selects it, double-click
  focuses it).

### Viewport and rendering

- [Diligent Engine](https://github.com/DiligentGraphics/DiligentEngine) is
  responsible for rendering the editor's main viewport: it creates the
  device, context, and swap chain, and draws the scene and the editor UI.
  Its native backends are Direct3D 11 / Direct3D 12 on Windows and Vulkan on
  Linux — there is no separate raw graphics API rendering path. The Stats
  overlay shows the active backend, e.g. `Diligent Engine / Direct3D 11` or
  `Diligent Engine / Vulkan`.
- Fly, orbit, pan, zoom, and focus camera; perspective and orthographic
  views; view orientation gizmo; world grid; FPS/frame-time/draw-call
  overlay; resizable Objects, Scene, Properties, and Console panels.
- Scene shaders hot-reload. If a shader fails to compile, the previous
  pipeline stays active.

### Projects, scenes and Play mode

- A project is a single `.egproj` file plus an `assets/` folder beside it:
  imported models and textures in `assets/models/`, materials in
  `assets/materials/`, event textures in `assets/textures/`, and per-project editor settings in `settings/`.
  The `.egproj` embeds every scene in full (objects, transforms, values,
  materials, lights), the scene order and the active scene, so opening it
  brings the project back exactly as it was left. Every path stored inside
  a project is relative to the project root, so the folder can be moved or
  copied anywhere and still opens.
- **Save** always saves the project. The first save of an unassociated
  scene opens a Save dialog for the `.egproj` file (default name
  `New project`), copies referenced models and textures into `assets/`
  beside it and writes the project; later saves write straight back.
- **Load / Open Project** (`Ctrl`+`O`) opens `.egproj` files only, and the
  project combo lists recent projects and switches between them without
  restarting. Switching with unsaved changes asks first (Save / Discard /
  Cancel), and the window title shows the project name with a `*` while
  the scene is dirty.
- The scene bar in the top row lists every scene of the project: pick one
  to switch, use the up/down arrows to reorder them, or right-click a name
  to rename it (new scenes get automatic names). **New Scene** adds one.
- Old `.egscene` files are no longer opened directly: version 1 projects
  that reference them still load (their scenes are read into the project
  and saved in the new format), and loose scene files can be converted to
  a project with the engine's conversion helper. Scene format v11 is
  current; v1-v10 scene documents inside old projects load and are
  upgraded on the next save.
- **Play / Pause / Stop** runs a copy of the scene at a fixed 60 Hz, so Stop
  puts the edit scene back.
- **Event Sheets** add per-scene visual logic that runs in Play mode; see
  [Event Sheets](#event-sheets).

---

## Event Sheets

Event Sheets are per-scene visual logic. A sheet is saved inside the scene
document and runs in Play mode only; it is read-only while playing. Use the
**Events** / **Scene** buttons on the Play row to switch the center panel.

### Authoring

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

### Available rows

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

### Expressions

Expressions can use `TimeDelta`, math functions such as `sin()`, `wrap180()`
and `angleDiff()`, and object values such as `"Cube 1".width` or
`"Cube 1".Yaw`. Rotations are Euler degrees (X pitch, Y yaw, Z roll), wrapped
to [-180, 180).

Mouse variables: `MouseX`, `MouseY`, `MouseNX`, `MouseNY`, `MouseDX`,
`MouseDY`, `MouseWheel`, `MouseGroundX`, `MouseGroundZ`.

Directional light variables (on a light object): `LightIntensity`,
`LightColorR`, `LightColorG`, `LightColorB`, `LightShadowStrength`,
`LightShadowBias`.

### Material control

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

### Mouse input

While Play runs and the sheet uses the mouse, the viewport mouse belongs to
the events: the camera, selection and gizmo are suspended, the viewport shows
a "Mouse -> Events" badge, and the Play row has a **Mouse to events** toggle.
Holding `Alt` gives the mouse back to the editor temporarily.

Hover, click and drag conditions on objects pick either the topmost object or
ignore occlusion.

### Cursor control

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

### Math safety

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

---

## Controls

### Camera

| Input | Action |
| --- | --- |
| Right mouse + `W` `A` `S` `D` | Fly |
| Right mouse + `Q` / `E` | Down / up |
| `Shift` / `Ctrl` or `Alt` while flying | Faster / slower |
| Scroll while flying | Change fly speed |
| `Alt` + left mouse | Orbit |
| Middle mouse | Pan |
| Scroll | Zoom |
| `F` or double-click in the object list | Focus selected object |
| `P` | Perspective / orthographic |

> [!NOTE]
> Horizontal mouse-look is inverted by default. You can change that in
> Camera Settings. While flying, the cursor is captured and the camera reads
> raw mouse movement; `Alt` releases it.

### Editing

| Input | Action |
| --- | --- |
| `Q` `W` `E` `R` `T` | Hand, Move, Rotate, Scale, Universal (when not flying) |
| `L` | Local / Global space |
| `U` | Pivot / Center |
| `Ctrl` + `Z` | Undo |
| `Ctrl` + `Y` or `Ctrl` + `Shift` + `Z` | Redo |
| `Ctrl` + `D` | Duplicate |
| `Delete` | Delete |
| `Ctrl` + `S` | Save project |
| `Ctrl` + `Shift` + `S` | Save As (project copy) |
| `Ctrl` + `O` | Open project |
| `Ctrl` + `N` | New project |

### Adding things

- **Objects:** right-click the object list.
- **Library masters:** drag them from the Library tab into the viewport or
  the object list.
- **Lights:** use the **Add Light** toolbar button.

> [!NOTE]
> Directional lights can be moved and rotated, but not scaled. While one is
> selected, Scale and Universal are unavailable and `R`/`T` fall back to
> Move.

---

## Build instructions

**Requirements:** 64-bit Windows with a Direct3D 11 capable GPU, or 64-bit
Linux with a Vulkan capable GPU. Release builds do not need AVX2. Building
from source needs [CMake](https://cmake.org/) 3.24+ and Git; the first
configure downloads the dependencies, so you need an internet connection.

### Option 1: download a CI build (easiest)

1. Open the
   [build runs](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml)
   (you have to be signed in to GitHub to download artifacts).
2. Pick the latest successful run on `main`.
3. Download `EGEngine-windows-x64-Release` (or `-Debug`) and unzip it.
4. Run `EGEngine.exe`.

On Linux the artifact is `EGEngine-linux-x64-Release.tar.gz` from the
[Linux build runs](https://github.com/Boy1developer/EG-engine/actions/workflows/build-linux.yml):
extract it and run `./EGEngine` (Vulkan driver required).

> [!WARNING]
> These are development builds, not releases, and GitHub deletes them after
> 14 days.

### Option 2: Visual Studio 2022 (what CI uses)

```powershell
git clone https://github.com/Boy1developer/EG-engine.git
cd EG-engine
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\build\Release\EGEngine.exe
```

### Option 3: Zig + Ninja (no Visual Studio)

Needs Python available as `python`.

```powershell
python -m pip install --user ziglang ninja
.\scripts\build.ps1
```

The output goes to `%TEMP%\eg_engine_build`. Set `EG_ENGINE_BUILD_DIR`
before running the script if you want a different folder.

### Linux

The editor runs on Linux through Vulkan (the only graphics backend there);
Windows keeps Direct3D 11/12. Install the build dependencies first (Ubuntu):

```bash
sudo apt-get install -y libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev \
    libxi-dev libxcb1-dev libx11-xcb-dev libvulkan-dev vulkan-tools \
    mesa-vulkan-drivers libgtk-3-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/EGEngine
```

GTK 3 is optional: without it the editor still builds, but the file dialogs
do nothing. The startup log is written to
`$XDG_STATE_HOME/EGEngine/startup.log` (default
`~/.local/state/EGEngine/startup.log`), and per-user settings live in
`$XDG_CONFIG_HOME/EGEngine` (default `~/.config/EGEngine`).

### Picking a renderer

On Wind
