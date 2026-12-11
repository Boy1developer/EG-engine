<div align="center">

<img src="assets/eg-engine-icon.png" alt="EG Engine icon" width="160">

# EG Engine

A 3D game engine and scene editor for Windows, written in C++20. Early prototype.

[![Windows Build](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml/badge.svg?branch=main)](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml)
![Status](https://img.shields.io/badge/status-early%20prototype-orange)
![Language](https://img.shields.io/badge/C%2B%2B-20-blue?logo=cplusplus)
![Platform](https://img.shields.io/badge/platform-Windows%20x64-0078D6?logo=windows)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

</div>

<!-- TODO: add a screenshot of the editor here
<p align="center"><img src="assets/screenshots/editor.png" alt="EG Engine editor" width="900"></p>
-->

EG Engine is a hobby project I'm building to make 3D games without having to write everything in code. The long-term plan is:

- a 3D scene editor with a viewport similar to Unity's (this part works today)
- Event Sheets for game logic, so you don't need to write C++ (not started)
- optional C++ scripting for when you do want full control (not started)

Right now it's a scene editor with a renderer, PBR materials, FBX import and a basic Play mode. There is no physics, no Event Sheets and no scripting yet, so you can't make a full game with it.

## What works

**Scene editing**
- Cube, Capsule, Sphere, Plane and Cylinder primitives
- Edit position, rotation, scale, base color and roughness in the Properties panel. Numeric fields take typed values (click, type, Enter) and arrow keys step them
- Click, Ctrl/Shift and box selection, with group transforms
- Move, Rotate, Scale and Universal gizmos, Local/Global space, Pivot/Center, snapping; the Scale gizmo (including its Z axis) changes only the object's size — position and rotation stay untouched while dragging
- Undo/redo, duplicate, delete

**Models and materials**
- Import static `.fbx` files with a live PBR preview (extended properties such as opacity, clear coat, sheen, anisotropy, transmission, specular/IOR, height, and double-sided are mapped automatically from the file). Right-click the object list, then Add Object > 3D Model. You can set the name, size and rotation, swap individual material slots, and Apply to place it at the origin
- Reopen an imported model later with **Edit Object**, or edit its material slots straight from Properties — the compact inspector keeps the primary controls (base color, albedo, metalness/roughness slider+map, normal+strength, and the shared main-map tiling/offset directly under the albedo slot, applied to the albedo image and the other basic maps) always visible and groups the rest under collapsed Surface, Maps, Emission, UV (emissive UV + triplanar), Detail Maps, Specular, and Advanced Layers sections (active-section indicators, per-group reset, conditional controls, texture thumbnails), for primitives and models alike
- Extended PBR shading (metallic/specular workflows, GGX Cook-Torrance, normal/detail maps, clear coat, anisotropy, sheen, parallax, triplanar, per-map UV tiling) with ACES tone mapping and mipmaps; surface types (Opaque/Cutout/Fade/Transparent premultiplied) with per-material face culling and back-to-front transparent sorting
- `.egmat` material files, **Replace Material** for swapping in a single image, and an **X** button on each texture slot to clear it
- Imported FBX files and textures are copied to `assets/models/` next to the scene

**Viewport**
- The viewport is rendered through [Diligent Engine](https://github.com/DiligentGraphics/DiligentEngine), not raw Direct3D: Diligent creates the device, context and swap chain and draws the scene and the editor UI, with Direct3D 11 / Direct3D 12 as the native backends underneath. The Stats overlay shows the active backend, e.g. `Diligent Engine / Direct3D 11`
- Fly, orbit, pan, zoom and focus camera
- Perspective and orthographic views, view orientation gizmo, world grid
- Overlay with FPS, frame time, draw calls and backend
- Resizable Objects, Scene, Properties and Console panels

**Scenes and Play mode**
- `.egscene` JSON files (current format is v7 with extended PBR material fields, v1 to v6 still load with defaults)
- Recent scenes list (up to ten), remembered between sessions
- Play / Pause / Stop runs a copy of the scene at a fixed 60 Hz, so Stop puts your edit scene back

**Rendering**
- Built on [Diligent Engine](https://github.com/DiligentGraphics/DiligentEngine): the viewport scene and the editor UI are drawn through Diligent, with Direct3D 11 or Direct3D 12 running as the native backend underneath — there is no separate raw Direct3D rendering path
- Direct3D 11 is the default. Direct3D 12 builds in CI but I haven't tested it interactively yet
- Scene shaders hot reload. If a shader fails to compile, the old pipeline stays active

## Known problems

- The object Library (master objects with linked instances) is experimental. Instances created from a master now preserve its settings (material, model slots, rotation, and scale; they spawn at the origin), and an imported model's size/rotation are recorded on its master. Editing a linked instance automatically saves its settings to its master and applies them to its copies (copies keep their own positions and names), so Library instances always carry the original's current material, slots, rotation, and scale; **Update Library Master** in Properties does the same on demand, and **Add to Library** creates a master from an unlinked object. The Objects list shows one row per master — its first instance with the copy count (e.g. `(2)`) at the right of the row — while the Library tab lists each copy on its own row under its master (click selects the copy in the scene, double-click focuses it).
- D3D12 hasn't had a proper manual test pass.
- Vulkan is a disabled stub.

## Getting it

You need 64-bit Windows and a Direct3D 11 capable GPU. Release builds don't need AVX2.

The easiest way is to grab a CI build:

1. Open the [build runs](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml). You have to be signed in to GitHub to download artifacts.
2. Pick the latest successful run on `main`.
3. Download `EGEngine-windows-x64-Release` (or `-Debug`) and unzip it.
4. Run `EGEngine.exe` and choose a renderer. Direct3D 11 is the safe choice.

These are development builds, not releases, and GitHub deletes them after 14 days.

## Building from source

You need 64-bit Windows, [CMake](https://cmake.org/) 3.24+ and Git. The first configure downloads the dependencies, so you need an internet connection.

With Visual Studio 2022 (this is what CI uses):

```powershell
git clone https://github.com/Boy1developer/EG-engine.git
cd EG-engine
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\build\Release\EGEngine.exe
```

Without Visual Studio, using Zig and Ninja (needs Python available as `python`):

```powershell
python -m pip install --user ziglang ninja
.\scripts\build.ps1
```

The output goes to `%TEMP%\eg_engine_build`. Set `EG_ENGINE_BUILD_DIR` before running the script if you want a different folder.

### Picking a renderer

The startup picker, the `--renderer` flag and the `EG_ENGINE_RENDERER_BACKEND` environment variable all select which Diligent backend to use (Direct3D 11 or Direct3D 12 underneath); every rendering path goes through Diligent.

To skip the startup picker, use a flag or an environment variable:

```powershell
.\EGEngine.exe --renderer=d3d12
# or
$env:EG_ENGINE_RENDERER_BACKEND = 'D3D12'
```

Use `d3d11` / `D3D11` for Direct3D 11.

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

Horizontal mouse-look is inverted by default. You can change that in Camera Settings.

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

To add an object, right-click the object list. You can also drag masters from the Library tab into the viewport or the object list.

## If it won't start

The editor shows which initialization step failed and writes a log to `%TEMP%\EGEngine-startup.log`. Attach that file if you [open an issue](https://github.com/Boy1developer/EG-engine/issues).

## Tech

| | |
| --- | --- |
| Language | C++20 |
| Windowing | Win32 |
| Renderer | Diligent Engine (D3D11, D3D12) |
| Editor UI | Dear ImGui |
| Gizmos | ImGuizmo |
| Math | DirectXMath |
| FBX import | ufbx |
| Image decoding | stb_image |
| Physics (planned) | Jolt Physics |

Dependency licenses are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Layout

```text
EG-engine/
├── include/eg/     public headers (engine, editor, render)
├── src/
│   ├── engine/     scene and serialization
│   ├── editor/     camera, history, panels, viewport, Win32 host
│   └── render/     Diligent renderer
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
- [x] Diligent renderer with D3D11 and D3D12 backends
- [x] Windows CI with tests and Debug/Release artifacts
- [x] PBR materials (`.egmat`, texture slots, ORM packing)
- [x] Extended Unity-style PBR: specular workflow, clear coat, anisotropy, sheen, transmission, parallax, triplanar, detail maps, UV tiling/offset, surface types with face culling
- [x] FBX import with live preview and Edit Object

Next:

- [ ] Fix the master/instance library
- [ ] Test D3D12 properly and harden the renderer (model import/Apply/Edit has only had a partial manual pass on D3D11)
- [ ] PBR follow-ups: PMREM image-based lighting (skybox/environment textures) and shadow mapping behind the Cast/Receive Shadows toggles
- [ ] Behavior system (reusable per-object behaviors, editable in the inspector)
- [ ] Jolt Physics

Later:

- [ ] Event Sheets
- [ ] Optional C++ scripting
- [ ] Mesh and texture hot reload
- [ ] Library thumbnails
- [ ] Custom gizmo axis highlights
- [ ] More object types and editor tools

## Contributing

Feedback and contributions are welcome. For bigger changes, please open an issue first. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Author

Mostafa Fathy (EG dev), independent developer.

## License

[MIT](LICENSE)