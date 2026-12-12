<div align="center">

<img src="assets/eg-engine-icon.png" alt="EG Engine icon" width="160">

# EG Engine

A 3D scene editor for Windows, written in C++20. Early prototype.

[![Windows Build](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml/badge.svg?branch=main)](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

</div>

## Overview

EG Engine is a scene editor with a real-time renderer, PBR materials, FBX
import, lights with shadows, and a basic Play mode. Scenes are edited in the
viewport, saved as `.egscene` files, and rendered by the built-in renderer.

There is no physics, no scripting, and no visual logic system yet, so games
cannot be built with it today. Those are roadmap items, not current features.

## Features

**Scene editing**

- Cube, Capsule, Sphere, Plane, and Cylinder primitives, plus imported
  models. Right-click the object list to add objects.
- Position, rotation, scale, and material editing in the Properties panel.
  Numeric fields take typed values (click, type, Enter) and arrow keys step
  them.
- Click, Ctrl/Shift, and box selection, with group transforms. Move, Rotate,
  Scale, and Universal gizmos, Local/Global space, Pivot/Center, and
  snapping. The Scale gizmo changes only object size; position and rotation
  stay untouched while dragging.
- Undo/redo (including light edits), duplicate, and delete.

**Models and materials**

- Import static `.fbx` files with a live PBR preview (name, size, rotation,
  and per-slot material swaps; extended properties such as opacity, clear
  coat, sheen, anisotropy, transmission, specular/IOR, height, triplanar,
  and double-sided are mapped from the file where present). Reopen an
  imported model later with **Edit Object**, or edit its material slots in
  Properties. Imported models and textures are copied to `assets/models/`
  next to the scene.
- Extended PBR shading: metallic and specular workflows, GGX
  Cook-Torrance, normal/detail maps, clear coat, anisotropy, sheen,
  parallax, triplanar mapping, per-map UV tiling/offset, ACES tone mapping,
  and mipmaps. Surface types (Opaque, Cutout, Fade, Transparent) with
  per-material face culling and back-to-front transparent sorting.
- The inspector keeps the primary controls visible (base color, albedo,
  metalness/roughness slider and map, normal and strength, main-map
  tiling/offset under the albedo slot) and groups the rest under Surface,
  Maps, Emission, UV, Detail Maps, Specular, and Advanced Layers sections
  with active indicators, per-group reset, and texture thumbnails.
- `.egmat` material files, **Replace Material** for swapping in a single
  image, and an **X** button on each texture slot to clear it.

**Lights and shadows**

- The **Add Light** button in the toolbar opens a window for creating and
  editing lights. Edits there happen on a copy until **Apply**; **Cancel**
  discards them.
- Hemisphere lights combine sky and ground colors with a per-light up
  direction and intensity (0 to 8). Any number may exist; the renderer
  merges them on the CPU, so their shading cost does not grow with count.
- Directional lights are scene objects (sun icon in the viewport, moved and
  rotated like other objects; scale does not apply to them). Several may
  exist, each with its own color, intensity (0 to 16), and shadow settings;
  up to eight are shaded at once. A new directional light starts at
  (6, 6, 6), aimed at the origin.
- Each shadow-casting directional light renders its own cached shadow map
  (Low 512, Medium 1024, High 2048). Maps re-render only when the light or
  casters change, so orbiting a static scene costs no shadow pass. Shadow
  strength and bias are per light; the grid does not receive shadows.
- Every non-light object has **Cast Shadow** and **Receive Shadow**
  checkboxes in Properties. Hemisphere light is ambient and never casts
  shadows.
- A scene with no lights keeps the previous built-in look: a default sun
  and sky/ground ambient gradient.

**Library**

- **Add to Library** in Properties turns an object into a master; the
  Library tab lists masters with their instances. Instances carry the
  master's material, model slots, rotation, and scale (they spawn at the
  origin). Editing an instance's material saves it to the master and
  applies it to its copies. Position, rotation, and scale are per-instance:
  changing them affects only that copy. **Update Library Master** in
  Properties publishes an instance's rotation and scale to the master and
  copies on demand. The Objects
  list shows one row per master with its copy count; the Library tab lists
  every copy on its own row (click selects it, double-click focuses it).
  The Library is experimental.

**Viewport and rendering**

- The viewport is rendered through
  [Diligent Engine](https://github.com/DiligentGraphics/DiligentEngine),
  not raw Direct3D: Diligent creates the device, context, and swap chain
  and draws the scene and the editor UI, with Direct3D 11 / Direct3D 12 as
  the native backends underneath. The Stats overlay shows the active
  backend, e.g. `Diligent Engine / Direct3D 11`. There is no separate raw
  Direct3D rendering path.
- Fly, orbit, pan, zoom, and focus camera; perspective and orthographic
  views; view orientation gizmo; world grid; FPS/frame-time/draw-call
  overlay; resizable Objects, Scene, Properties, and Console panels.
- Scene shaders hot-reload. If a shader fails to compile, the previous
  pipeline stays active.

**Scenes and Play mode**

- `.egscene` JSON files (current format is v8 with lights and shadow
  flags; v1 to v7 still load with defaults for newer fields).
- Recent scenes list (up to ten), remembered between sessions.
- Play / Pause / Stop runs a copy of the scene at a fixed 60 Hz, so Stop
  puts the edit scene back.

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

Horizontal mouse-look is inverted by default. You can change that in Camera
Settings.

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
| `Ctrl` + `S` / `Ctrl` + `O` | Save / load scene |

To add an object, right-click the object list. You can also drag masters
from the Library tab into the viewport or the object list, and add lights
from the **Add Light** toolbar button. Directional lights can be moved and
rotated, but not scaled: while one is selected, Scale and Universal are
unavailable and `R`/`T` fall back to Move.

## Build instructions

You need 64-bit Windows and a Direct3D 11 capable GPU. Release builds do
not need AVX2. Building from source needs
[CMake](https://cmake.org/) 3.24+ and Git; the first configure downloads
the dependencies, so you need an internet connection.

The easiest way to get a build is a CI artifact: open the
[build runs](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml)
(you have to be signed in to GitHub to download artifacts), pick the latest
successful run on `main`, download `EGEngine-windows-x64-Release` (or
`-Debug`), unzip it, and run `EGEngine.exe`. These are development builds,
not releases, and GitHub deletes them after 14 days.

With Visual Studio 2022 (this is what CI uses):

```powershell
git clone https://github.com/Boy1developer/EG-engine.git
cd EG-engine
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\build\Release\EGEngine.exe
```

Without Visual Studio, using Zig and Ninja (needs Python available as
`python`):

```powershell
python -m pip install --user ziglang ninja
.\scripts\build.ps1
```

The output goes to `%TEMP%\eg_engine_build`. Set `EG_ENGINE_BUILD_DIR`
before running the script if you want a different folder.

### Picking a renderer

The startup picker, the `--renderer` flag, and the
`EG_ENGINE_RENDERER_BACKEND` environment variable all select which
Diligent backend to use (Direct3D 11 or Direct3D 12 underneath); every
rendering path goes through Diligent. Direct3D 11 is the default, and the
safe choice; Direct3D 12 builds in CI but has not had a full manual test
pass yet.

```powershell
.\EGEngine.exe --renderer=d3d12
# or
$env:EG_ENGINE_RENDERER_BACKEND = 'D3D12'
# or
.\EGEngine.exe --renderer=d3d11
```

If the editor will not start, it shows which initialization step failed and
writes a log to `%TEMP%\EGEngine-startup.log`. Attach that file if you
[open an issue](https://github.com/Boy1developer/EG-engine/issues).

## Running the tests

```powershell
ctest --test-dir build -C Release --output-on-failure
```

The smoke tests cover scene serialization (including light round trips),
hierarchy, templates, undo/redo, camera input guards, image loading, and
the light/shadow math. A second test binary guards renderer backend
naming. CI runs both on every push to `main`.

### Verifying visual or runtime fixes

A green CI build is not the same as a working editor, so visual and
runtime fixes are verified interactively before they are called done:

1. Download the Release CI artifact for the exact commit under test
   (see [Build instructions](#build-instructions)) and extract the full
   folder — executable plus `assets` — not just `EGEngine.exe`.
2. Reproduce the problem in a small controlled scene with known object
   transforms and settings, and capture the editor viewport.
3. Compute what should happen independently (for example, project the
   scene through the light/shadow math) and compare it with what the GPU
   shows. If the math predicts one thing and the screen shows another,
   the bug is in GPU data or binding, not in the math.
4. Measure the result numerically — sample pixel colors at named points
   (lit surface, caster, shadow) against baselines with the feature
   turned off — instead of judging a screenshot by eye alone.
5. Check the wiring before tuning parameters: committed shader-resource
   bindings, bound samplers, input-layout strides matching the vertex
   format, and the pipeline state for the pass being drawn.
6. After the fix, repeat the same reproduction scenes on a fresh CI
   artifact for the fix commit. Only then is the fix considered verified.

## Project layout

Dependencies are Dear ImGui (editor UI), ImGuizmo (gizmos), DirectXMath,
ufbx (FBX import), and stb_image (image decoding). Dependency licenses are
in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

```text
EG-engine/
├── include/eg/     public headers (engine, editor, render)
├── src/
│   ├── engine/     scene, lights, serialization, FBX/image loading
│   ├── editor/     camera, history, panels, viewport, Win32 host
│   └── render/     renderer (viewport drawn through Diligent Engine)
├── assets/         icons and shaders
├── resources/      Windows icon resource template
├── scripts/        local build helper
├── tests/          smoke tests and renderer guard
└── CMakeLists.txt
```

## Roadmap

Done:

- [x] Scene editor with primitives, materials, selection, gizmos, undo/redo
- [x] Editor camera and resizable panels
- [x] Scene save/load and an isolated Play mode
- [x] Renderer with D3D11 and D3D12 backends (viewport drawn through Diligent)
- [x] Windows CI with tests and Debug/Release artifacts
- [x] PBR materials (`.egmat`, texture slots, ORM packing)
- [x] Extended PBR: specular workflow, clear coat, anisotropy, sheen, transmission, parallax, triplanar, detail maps, UV tiling/offset, surface types with face culling
- [x] FBX import with live preview and Edit Object
- [x] Hemisphere and directional lights with cached shadow maps and the Add Light window

Next:

- [ ] Test D3D12 properly and harden the renderer (model import/Apply/Edit has only had a partial manual pass on D3D11)
- [ ] Image-based lighting (skybox/environment textures) to replace the gradient ambient approximation
- [ ] Behavior system (reusable per-object behaviors, editable in the inspector)
- [ ] Physics

Current limitations:

- The object Library (master objects with linked instances) is experimental.
- At most eight directional lights are shaded at once; additional lights
  stay in the scene data but contribute nothing.
- The Vulkan backend is a disabled stub.
- There is no physics, scripting, or Event Sheets yet.

Later:

- [ ] Event Sheets
- [ ] Optional C++ scripting
- [ ] Mesh and texture hot reload
- [ ] Library thumbnails
- [ ] Custom gizmo axis highlights
- [ ] More object types and editor tools

Contributions are welcome. For bigger changes, please open an issue first.
See [CONTRIBUTING.md](CONTRIBUTING.md). Developed by Mostafa Fathy.

## License

[MIT](LICENSE)
