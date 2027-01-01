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

[Quick start](#quick-start) ·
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
| **Scene format** | `.egscene` documents (JSON, v21) embedded in `.egproj` projects |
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

## Quick start

1. Get a [CI build](#option-1-download-a-ci-build-easiest), or
   [build from source](#build-instructions).
2. Run `EGEngine.exe` (Windows) or `./EGEngine` (Linux).
3. Right-click the object list to add an object, then move it with `W`.
4. Press `Ctrl` + `S` to save the project, and **Play** to run the scene.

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
  a project with the engine's conversion helper. Scene format v21 is
  current; v1-v20 scene documents inside old projects load and are
  upgraded on the next save.
- **Play / Pause / Stop** runs a copy of the scene at a fixed 60 Hz, so Stop
  puts the edit scene back.
- **Event Sheets** add per-scene visual logic that runs in Play mode; see
  [Event Sheets](#event-sheets).

---

## Event Sheets

Per-scene visual logic, saved inside the scene document and run in Play mode.
An **event** is a set of conditions and a list of actions that run in order.

- Nested sub-events (up to 8 levels) and And / Or / Not condition groups.
- Keyboard, mouse, transform, collision, material, light, cursor and scene
  switching rows.
- Numeric and text expressions, validated as you type.
- Multi-select, copy/paste and drag and drop between events and scenes.

**[Read the full Event Sheets guide](docs/event-sheets.md)**: every row,
expression variables, mouse and cursor control, and math safety rules.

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
3. Download `EGEngine-windows-x64-Release` and unzip it.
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

On Windows the startup picker, the `--renderer` flag, and the
`EG_ENGINE_RENDERER_BACKEND` environment variable all select which Diligent
backend to use (Direct3D 11 or Direct3D 12 underneath); every rendering path
goes through Diligent. On Linux there is no picker: Vulkan is the only
graphics backend, and `--renderer=null` exists for GPU-less CI.

| Backend | Platform | Status |
| --- | --- | --- |
| **Direct3D 11** | Windows | Default, and the safe choice |
| **Direct3D 12** | Windows | Builds in CI, but has not had a full manual test pass yet |
| **Vulkan** | Linux | Default (and only) backend on Linux |
| **Null** | Any | Headless runs and CI; draws nothing |

```powershell
.\EGEngine.exe --renderer=d3d12
# or
$env:EG_ENGINE_RENDERER_BACKEND = 'D3D12'
# or
.\EGEngine.exe --renderer=d3d11
```

```bash
./EGEngine --renderer=vulkan   # Linux default
./EGEngine --renderer=null --smoke-test=60
```

### Troubleshooting

If the editor will not start, it shows which initialization step failed and
writes a log: `%TEMP%\EGEngine-startup.log` on Windows and
`~/.local/state/EGEngine/startup.log` on Linux. Attach that file if you
[open an issue](https://github.com/Boy1developer/EG-engine/issues). The
window title shows the build commit (for example `EG Engine [a2a0852]`), so
you can tell exactly which artifact is running.

---

## Running the tests

```powershell
ctest --test-dir build -C Release --output-on-failure
```

CI runs the tests on every push to `main` and every pull request, on Windows
and Linux. A separate Linux job runs some of them under
UndefinedBehaviorSanitizer.

| Binary | Covers |
| --- | --- |
| Smoke tests | Scene serialization (including light round trips), hierarchy, templates, undo/redo, camera input guards, image loading, light and shadow math, DirectXMath matrices |
| Renderer guard | Renderer backend naming |
| Platform tests | GLFW window/input layer: window creation, native handles, clipboard, cursor modes, backend availability |
| Vulkan tests *(Linux)* | Real Diligent Vulkan device and swap chain, scene rendering with shadows, offscreen render targets and resize, shadow pixel probe |
| Event tests | Event sheet data model (sub-event hierarchy and subtree operations, Others conditions including nested And/Or/Not, trigger once, number/string comparisons, basic scene conditions, the scene stack and asset preloading), expressions, object metrics, keyboard and mouse input latching, compiled runtime (zero allocations per tick, parent gating), material control (conditions, clamped writes, reset, tweens, texture swaps, 600-tick soak), mouse picking, cursor lock policy, sheet history and dirty detection, event clipboard (copy/paste/duplicate, hostile input), drop math |
| Material property tests | PBR registry, allocation-free binding keys, binding LRU |
| Angle tests | Shared rotation math: wrapping, Euler extraction, look-at, azimuth, elevation |
| Math safety tests | Strict numeric kernel, value-range analysis, invalid-condition and invalid-write semantics, fuzz and soak pass |

<details>
<summary><strong>Verifying visual or runtime fixes</strong></summary>

<br>

A green CI build is not the same as a working editor, so visual and runtime
fixes are verified interactively before they are called done:

1. Download the Release CI artifact for the exact commit under test (see
   [Build instructions](#build-instructions)) and extract the full folder
   (executable plus `assets`), not just `EGEngine.exe`.
2. Reproduce the problem in a small controlled scene with known object
   transforms and settings, and capture the editor viewport.
3. Compute what should happen independently (for example, project the scene
   through the light/shadow math) and compare it with what the GPU shows. If
   the math predicts one thing and the screen shows another, the bug is in
   GPU data or binding, not in the math.
4. Measure the result numerically (sample pixel colors at named points: lit
   surface, caster, shadow) against baselines with the feature turned off,
   instead of judging a screenshot by eye alone.
5. Check the wiring before tuning parameters: committed shader-resource
   bindings, bound samplers, input-layout strides matching the vertex
   format, and the pipeline state for the pass being drawn.
6. After the fix, repeat the same reproduction scenes on a fresh CI artifact
   for the fix commit. Only then is the fix considered verified.

</details>

---

## Project layout

```text
EG-engine/
├── include/eg/     public headers (engine, editor, platform, render)
├── src/
│   ├── engine/     scene, lights, projects, serialization, FBX/image loading
│   ├── editor/     camera, history, panels, viewport, platform hosts
│   ├── platform/   window/input layer (GLFW) and UI platform backends
│   └── render/     renderer (viewport drawn through Diligent Engine)
├── assets/         icons and shaders
├── compat/         portable shims (sal.h for DirectXMath outside Windows)
├── docs/           manual test checklists
├── resources/      We project
  and saved in the new format), and loose scene files can be converted to
  a project with the engine's conversion helper. Scene format v21 is
  current; v1-v20 scene documents inside old projects load and are
  upgraded on the next save.
- **Play / Pause / Stop** runs a copy of the scene at a fixed 60 Hz, so Stop
  puts the edit scene back.
- **Event Sheets** add per-scene visual logic that runs in Play mode; see
  [Event Sheets](#event-sheets).

---

## Event Sheets

Per-scene visual logic, saved inside the scene document and run in Play mode.
An **event** is a set of conditions and a list of actions that run in order.

- Nested sub-events (up to 8 levels) and And / Or / Not condition groups.
- Keyboard, mouse, transform, collision, material, light, cursor and scene
  switching rows.
- Numeric and text expressions, validated as you type.
- Multi-select, copy/paste and drag and drop between events and scenes.

**[Read the full Event Sheets guide](docs/event-sheets.md)**: every row,
expression variables, mouse and cursor control, and math safety rules.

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
3. Download `EGEngine-windows-x64-Release` and unzip it.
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

On Windows the startup picker, the `--renderer` flag, and the
`EG_ENGINE_RENDERER_BACKEND` environment variable all select which Diligent
backend to use (Direct3D 11 or Direct3D 12 underneath); every rendering path
goes through Diligent. On Linux there is no picker: Vulkan is the only
graphics backend, and `--renderer=null` exists for GPU-less CI.

| Backend | Platform | Status |
| --- | --- | --- |
| **Direct3D 11** | Windows | Default, and the safe choice |
| **Direct3D 12** | Windows | Builds in CI, but has not had a full manual test pass yet |
| **Vulkan** | Linux | Default (and only) backend on Linux |
| **Null** | Any | Headless runs and CI; draws nothing |

```powershell
.\EGEngine.exe --renderer=d3d12
# or
$env:EG_ENGINE_RENDERER_BACKEND = 'D3D12'
# or
.\EGEngine.exe --renderer=d3d11
```

```bash
./EGEngine --renderer=vulkan   # Linux default
./EGEngine --renderer=null --smoke-test=60
```

### Troubleshooting

If the editor will not start, it shows which initialization step failed and
writes a log: `%TEMP%\EGEngine-startup.log` on Windows and
`~/.local/state/EGEngine/startup.log` on Linux. Attach that file if you
[open an issue](https://github.com/Boy1developer/EG-engine/issues). The
window title shows the build commit (for example `EG Engine [a2a0852]`), so
you can tell exactly which artifact is running.

---

## Running the tests

```powershell
ctest --test-dir build -C Release --output-on-failure
```

CI runs the tests on every push to `main` and every pull request, on Windows
and Linux. A separate Linux job runs some of them under
UndefinedBehaviorSanitizer.

| Binary | Covers |
| --- | --- |
| Smoke tests | Scene serialization (including light round trips), hierarchy, templates, undo/redo, camera input guards, image loading, light and shadow math, DirectXMath matrices |
| Renderer guard | Renderer backend naming |
| Platform tests | GLFW window/input layer: window creation, native handles, clipboard, cursor modes, backend availability |
| Vulkan tests *(Linux)* | Real Diligent Vulkan device and swap chain, scene rendering with shadows, offscreen render targets and resize, shadow pixel probe |
| Event tests | Event sheet data model (sub-event hierarchy and subtree operations, Others conditions including nested And/Or/Not, trigger once, number/string comparisons, basic scene conditions, the scene stack and asset preloading), expressions, object metrics, keyboard and mouse input latching, compiled runtime (zero allocations per tick, parent gating), material control (conditions, clamped writes, reset, tweens, texture swaps, 600-tick soak), mouse picking, cursor lock policy, sheet history and dirty detection, event clipboard (copy/paste/duplicate, hostile input), drop math |
| Material property tests | PBR registry, allocation-free binding keys, binding LRU |
| Angle tests | Shared rotation math: wrapping, Euler extraction, look-at, azimuth, elevation |
| Math safety tests | Strict numeric kernel, value-range analysis, invalid-condition and invalid-write semantics, fuzz and soak pass |

<details>
<summary><strong>Verifying visual or runtime fixes</strong></summary>

<br>

A green CI build is not the same as a working editor, so visual and runtime
fixes are verified interactively before they are called done:

1. Download the Release CI artifact for the exact commit under test (see
   [Build instructions](#build-instructions)) and extract the full folder
   (executable plus `assets`), not just `EGEngine.exe`.
2. Reproduce the problem in a small controlled scene with known object
   transforms and settings, and capture the editor viewport.
3. Compute what should happen independently (for example, project the scene
   through the light/shadow math) and compare it with what the GPU shows. If
   the math predicts one thing and the screen shows another, the bug is in
   GPU data or binding, not in the math.
4. Measure the result numerically (sample pixel colors at named points: lit
   surface, caster, shadow) against baselines with the feature turned off,
   instead of judging a screenshot by eye alone.
5. Check the wiring before tuning parameters: committed shader-resource
   bindings, bound samplers, input-layout strides matching the vertex
   format, and the pipeline state for the pass being drawn.
6. After the fix, repeat the same reproduction scenes on a fresh CI artifact
   for the fix commit. Only then is the fix considered verified.

</details>

---

## Project layout

```text
EG-engine/
├── include/eg/     public headers (engine, editor, platform, render)
├── src/
│   ├── engine/     scene, lights, projects, serialization, FBX/image loading
│   ├── editor/     camera, history, panels, viewport, platform hosts
│   ├── platform/   window/input layer (GLFW) and UI platform backends
│   └── render/     renderer (viewport drawn through Diligent Engine)
├── assets/         icons and shaders
├── compat/         portable shims (sal.h for DirectXMath outside Windows)
├── docs/           manual test checklists
├── resources/      We project
  and saved in the new format), and loose scene files can be converted to
  a project with the engine's conversion helper. Scene format v21 is
  current; v1-v20 scene documents inside old projects load and are
  upgraded on the next save.
- **Play / Pause / Stop** runs a copy of the scene at a fixed 60 Hz, so Stop
  puts the edit scene back.
- **Event Sheets** add per-scene visual logic that runs in Play mode; see
  [Event Sheets](#event-sheets).

---

## Event Sheets

Per-scene visual logic, saved inside the scene document and run in Play mode.
An **event** is a set of conditions and a list of actions that run in order.

- Nested sub-events (up to 8 levels) and And / Or / Not condition groups.
- Keyboard, mouse, transform, collision, material, light, cursor and scene
  switching rows.
- Numeric and text expressions, validated as you type.
- Multi-select, copy/paste and drag and drop between events and scenes.

**[Read the full Event Sheets guide](docs/event-sheets.md)**: every row,
expression variables, mouse and cursor control, and math safety rules.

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
3. Download `EGEngine-windows-x64-Release` and unzip it.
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

On Windows the startup picker, the `--renderer` flag, and the
`EG_ENGINE_RENDERER_BACKEND` environment variable all select which Diligent
backend to use (Direct3D 11 or Direct3D 12 underneath); every rendering path
goes through Diligent. On Linux there is no picker: Vulkan is the only
graphics backend, and `--renderer=null` exists for GPU-less CI.

| Backend | Platform | Status |
| --- | --- | --- |
| **Direct3D 11** | Windows | Default, and the safe choice |
| **Direct3D 12** | Windows | Builds in CI, but has not had a full manual test pass yet |
| **Vulkan** | Linux | Default (and only) backend on Linux |
| **Null** | Any | Headless runs and CI; draws nothing |

```powershell
.\EGEngine.exe --renderer=d3d12
# or
$env:EG_ENGINE_RENDERER_BACKEND = 'D3D12'
# or
.\EGEngine.exe --renderer=d3d11
```

```bash
./EGEngine --renderer=vulkan   # Linux default
./EGEngine --renderer=null --smoke-test=60
```

### Troubleshooting

If the editor will not start, it shows which initialization step failed and
writes a log: `%TEMP%\EGEngine-startup.log` on Windows and
`~/.local/state/EGEngine/startup.log` on Linux. Attach that file if you
[open an issue](https://github.com/Boy1developer/EG-engine/issues). The
window title shows the build commit (for example `EG Engine [a2a0852]`), so
you can tell exactly which artifact is running.

---

## Running the tests

```powershell
ctest --test-dir build -C Release --output-on-failure
```

CI runs the tests on every push to `main` and every pull request, on Windows
and Linux. A separate Linux job runs some of them under
UndefinedBehaviorSanitizer.

| Binary | Covers |
| --- | --- |
| Smoke tests | Scene serialization (including light round trips), hierarchy, templates, undo/redo, camera input guards, image loading, light and shadow math, DirectXMath matrices |
| Renderer guard | Renderer backend naming |
| Platform tests | GLFW window/input layer: window creation, native handles, clipboard, cursor modes, backend availability |
| Vulkan tests *(Linux)* | Real Diligent Vulkan device and swap chain, scene rendering with shadows, offscreen render targets and resize, shadow pixel probe |
| Event tests | Event sheet data model (sub-event hierarchy and subtree operations, Others conditions including nested And/Or/Not, trigger once, number/string comparisons, basic scene conditions, the scene stack and asset preloading), expressions, object metrics, keyboard and mouse input latching, compiled runtime (zero allocations per tick, parent gating), material control (conditions, clamped writes, reset, tweens, texture swaps, 600-tick soak), mouse picking, cursor lock policy, sheet history and dirty detection, event clipboard (copy/paste/duplicate, hostile input), drop math |
| Material property tests | PBR registry, allocation-free binding keys, binding LRU |
| Angle tests | Shared rotation math: wrapping, Euler extraction, look-at, azimuth, elevation |
| Math safety tests | Strict numeric kernel, value-range analysis, invalid-condition and invalid-write semantics, fuzz and soak pass |

<details>
<summary><strong>Verifying visual or runtime fixes</strong></summary>

<br>

A green CI build is not the same as a working editor, so visual and runtime
fixes are verified interactively before they are called done:

1. Download the Release CI artifact for the exact commit under test (see
   [Build instructions](#build-instructions)) and extract the full folder
   (executable plus `assets`), not just `EGEngine.exe`.
2. Reproduce the problem in a small controlled scene with known object
   transforms and settings, and capture the editor viewport.
3. Compute what should happen independently (for example, project the scene
   through the light/shadow math) and compare it with what the GPU shows. If
   the math predicts one thing and the screen shows another, the bug is in
   GPU data or binding, not in the math.
4. Measure the result numerically (sample pixel colors at named points: lit
   surface, caster, shadow) against baselines with the feature turned off,
   instead of judging a screenshot by eye alone.
5. Check the wiring before tuning parameters: committed shader-resource
   bindings, bound samplers, input-layout strides matching the vertex
   format, and the pipeline state for the pass being drawn.
6. After the fix, repeat the same reproduction scenes on a fresh CI artifact
   for the fix commit. Only then is the fix considered verified.

</details>

---

## Project layout

```text
EG-engine/
├── include/eg/     public headers (engine, editor, platform, render)
├── src/
│   ├── engine/     scene, lights, projects, serialization, FBX/image loading
│   ├── editor/     camera, history, panels, viewport, platform hosts
│   ├── platform/   window/input layer (GLFW) and UI platform backends
│   └── render/     renderer (viewport drawn through Diligent Engine)
├── assets/         icons and shaders
├── compat/         portable shims (sal.h for DirectXMath outside Windows)
├── docs/           manual test checklists
├── resources/      Windows icon resource template
├── scripts/        local build helper
├── tests/          smoke, platform, Vulkan and engine tests
└── CMakeLists.txt
```

### Dependencies

| Library | Used for |
| --- | --- |
| [Diligent Engine](https://github.com/DiligentGraphics/DiligentEngine) | Rendering backends (Direct3D 11 / 12 on Windows, Vulkan on Linux) |
| [GLFW](https://www.glfw.org/) | Window and input on Linux |
| Dear ImGui | Editor UI |
| ImGuizmo | Gizmos |
| DirectXMath | Math |
| ufbx | FBX import |
| stb_image | Image decoding |
| GTK 3 *(optional)* | Linux file dialogs |

Dependency licenses are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

---

## Roadmap

**Done**

- [x] Scene editor with primitives, materials, selection, gizmos, undo/redo
- [x] Editor camera and resizable panels
- [x] Scene save/load and an isolated Play mode
- [x] Renderer with D3D11 and D3D12 backends (viewport drawn through Diligent)
- [x] Windows CI with tests and Release artifacts
- [x] PBR materials (`.egmat`, texture slots, ORM packing)
- [x] Extended PBR: specular workflow, clear coat, anisotropy, sheen, transmission, parallax, triplanar, detail maps, UV tiling/offset, surface types with face culling
- [x] FBX import with live preview and Edit Object
- [x] Hemisphere and directional lights with cached shadow maps and the Add Light window
- [x] Project system: a single `.egproj` file with every scene embedded plus an assets folder, Save/Load project flows, the scene bar with rename and reorder, project switching without restarting, and migration of old scene-based projects
- [x] Event Sheets: per-scene conditions and actions edited in the Events view and run in Play mode, including sub-events, copy/paste and drag & drop, full PBR material control from events and mouse input (conditions, picking, expressions), create/delete runtime instances, nested And/Or/Not and trigger-once conditions, scene switching with a stack (including stopping other paused scenes), scene-stack expressions (previous scene name, scene at a stack position, paused/exists/index/count queries), background asset preloading, and scene-rename propagation into saved event rows
- [x] Linux editor: GLFW platform layer, Diligent Vulkan backend, CI on Ubuntu (lavapipe) with pixel probes

**Next**

1. **Preview window**
   - [ ] Run the scene in a separate, dockable window instead of the editor viewport
   - [ ] Uses the scene's own camera, with resolution and aspect-ratio presets
   - [ ] Keeps the editor viewport free for editing while the scene runs
2. **Components and physics**
   - [ ] Component system: attach reusable components to objects, edit them in the inspector, and save them in `.egscene` files
   - [ ] Rigid body and collider components, built on the component system
   - [ ] Integrate [Jolt Physics](https://github.com/jrouwe/JoltPhysics) for rigid bodies and collision
   - [ ] Physics runs only in Play mode; Stop restores the edit scene
3. **Build system**
[ ] Export a project as a standalone game that runs without the editor
[ ] Windows x64 export (.exe with the required assets)
[ ] Linux x64 export (executable with the required assets, using Vulkan)
[ ] Package only the scenes and assets the game needs
**Renderer**

- [ ] Test D3D12 properly and harden the renderer (model import/Apply/Edit has only had a partial manual pass on D3D11)
- [ ] Image-based lighting (skybox/environment textures) to replace the gradient ambient approximation

**Later**

- [ ] Optional C++ scripting
- [ ] Mesh and texture hot reload
- [ ] Library thumbnails
- [ ] Custom gizmo axis highlights
- [ ] More object types and editor tools

### Current limitations

- The object Library (master objects with linked instances) is experimental.
- At most eight directional lights are shaded at once; additional lights
  stay in the scene data but contribute nothing.
- On Linux the Vulkan backend is verified in CI on lavapipe; a real-GPU and
  input pass still follows docs/linux-manual-test.md.
- There is no physics or scripting yet.

---

## Contributing

Contributions are welcome, but every change starts with an issue: open one first and discuss what you want to add or change. Only after we agree that the work can start should a pull request appear - pull requests opened without that preparation are closed automatically. See [CONTRIBUTING.md](CONTRIBUTING.md). By submitting a pull request, you agree that your contribution is licensed under Apache-2.0 WITH LLVM-exception.

## License

EG Engine is licensed under the
[Apache License 2.0 with LLVM Exceptions](LICENSE)
(`Apache-2.0 WITH LLVM-exception`).

In short:

- You may use, modify, and share the engine, including in closed-source and
  commercial products.
- If you distribute the engine or code taken from it, keep the copyright and
  attribution notices, include the license, and
  mark the files you changed.
- Games made with the engine belong to their creators, who may release them as
  open or closed source. Engine portions embedded in compiled output, as
  described in the LLVM exception, do not require attribution.

This summary does not replace the [license text](LICENSE).

Third-party libraries keep their own licenses; see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Developed by Mostafa Fathy.
