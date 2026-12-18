<div align="center">

<img src="assets/eg-engine-icon.png" alt="EG Engine icon" width="160">

# EG Engine

**A 3D game engine and scene editor built with C++.**

An open-source engine project with an Event Sheet workflow as its primary scripting option and C++ available for custom code.

![Status](https://img.shields.io/badge/status-early%20prototype-orange?style=for-the-badge)
[![Windows Build](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml/badge.svg?branch=main)](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml)
![Language](https://img.shields.io/badge/language-C%2B%2B20-blue?style=for-the-badge&logo=cplusplus)
![Platform](https://img.shields.io/badge/platform-Windows-0078D6?style=for-the-badge&logo=windows)
![License: AGPL v3](https://img.shields.io/badge/license-AGPL--3.0-blue?style=for-the-badge)

[**✨ Features**](#-features) ·
[**🚀 Build from Source**](#-build-from-source) ·
[**🧰 Technology**](#-technology) ·
[**🗂️ Project Structure**](#-project-structure) ·
[**🛣️ Roadmap**](#-roadmap)

</div>

> **📌 Project status:** EG Engine is an early prototype. The Windows editor’s scene viewport and Dear ImGui presentation run through Diligent Engine’s Direct3D 11 backend. Cubes, capsules, and the other supported primitives render in the viewport with editable material colors. The editor supports object picking, ImGuizmo transform tools, multi-selection, undo/redo, Play/Pause/Resume/Stop with a fixed-step scene copy, persistent recent scenes, a projected viewport grid, FPS/frame-time/draw-call/backend stats, and a Console/Log panel. Its workspace panels are resolution-aware and resizable. The editor camera supports fly, orbit, pan, zoom, focus, and perspective/orthographic views. Diligent is the sole renderer. D3D11 is the default backend; D3D12 is selectable and both backends build in CI, while interactive D3D12 validation remains outstanding. Jolt physics and Event Sheet scripting remain future work.

---

## 📖 Overview

EG Engine is being developed as a C++ 3D game engine with an editor that lets creators build scenes and logic visually. The planned workflow is:

- **Event Sheets** for creating game behavior without requiring C++.
- **C++ scripting** as an optional way to add custom behavior and deeper control.
- A 3D scene editor for creating and editing objects, with a Unity-inspired scene viewport.

The first editor layout has three panels: an object list on the left, a scene viewport in the center, and an object properties panel on the right.

---

## ✨ Features

### 🧱 Scene and editor foundation

- Scene objects have stable IDs, editable names, and position, rotation, and scale values.
- The current primitive types are **Cube**, **Capsule**, **Sphere**, **Plane**, and **Cylinder**.
- Right-click the object list to add an object. New objects start at `(0, 0, 0)` with unit scale and become selected automatically.
- The properties panel edits the object name and its position, rotation, and size on the X, Y, and Z axes; the Material section edits base color and roughness.
- Click a mesh in the viewport to select it; Ctrl/Shift selection is available for working with multiple objects, and the object list and properties inspector stay synchronized.
- Resize the Objects, Scene, and Properties panels by dragging their vertical dividers. Drag the divider above Console / Log to change its height. Panel widths adapt to the editor window, and toolbar controls wrap only when the available width requires it.
- Use the Q/Hand, W/Move, E/Rotate, R/Scale, and T/Universal toolbar tools; Local/Global space, Pivot/Center options, and configurable transform snapping are available.
- Select multiple objects with Ctrl-click or a Shift range in the hierarchy, or drag a box in the viewport; transform the selection together.
- Undo/redo transform drags, object creation, deletion, duplication, and inspector edits with Ctrl+Z / Ctrl+Y (or Ctrl+Shift+Z). Ctrl+D duplicates the selection and Delete removes it.
- Right mouse + WASD flies the camera; A/D strafe left/right on screen, Q/E move vertically, Shift increases speed, and Ctrl/Alt slows down. Scroll while flying adjusts speed; the viewport shows the updated speed briefly.
- Alt+left mouse orbits around the pivot, middle mouse pans, and scroll zooms when not flying. The Q/Hand tool uses left-drag to pan.
- Press F to smoothly focus the selected object; double-click its hierarchy row to focus it. Press P or use the toolbar to switch between perspective and orthographic projection.
- Use the View Gizmo in the viewport corner to manipulate camera orientation. Camera speed, acceleration, smoothing, FOV, clip planes, orthographic size, and input sensitivities are configurable. Horizontal mouse-look is inverted by default; horizontal and vertical directions can be inverted independently in Camera Settings.
- Save and load versioned `.egscene` JSON documents from the editor toolbar (Ctrl+S / Ctrl+O); failed loads leave the current scene intact. Scene format v3 stores hierarchy and material values and continues to load v1/v2 documents. Successfully saved or loaded scenes appear in a persistent, validated list of up to ten recent files.
- Play runs a separate runtime scene copy on a bounded fixed 60 Hz clock; Pause/Resume control updates, and Stop discards the copy to restore the untouched edit scene. Runtime callbacks receive the fixed delta time, with elapsed simulation time and tick count available.
- The editor content fills the application window without an extra titled ImGui window.
- Dear ImGui uses the editor's navy-and-electric-blue visual theme, with rounded controls, blue panel outlines, and readable contrast across the resizable workspace.

### 🚧 Planned engine features

- Interactive D3D12 runtime validation and broader renderer production hardening.
- Jolt Physics integration.
- Event Sheet authoring and optional C++ scripting.
- Additional object types.

---

## 🚀 Build from Source

GitHub Actions builds a Windows x64 editor executable whenever changes are pushed to `main`. Diligent Engine is the only renderer. On normal startup, the editor opens a backend picker for Direct3D 11 or Direct3D 12 before initializing Diligent. D3D11 is recommended and selected by default in automation; `--renderer=d3d11`/`--renderer=d3d12` and `EG_ENGINE_RENDERER_BACKEND` can select one directly. The Windows workflow builds both Diligent backend libraries and the renderer identity guard in Debug and Release, then runs scene, editor history, camera input, runtime, recent scene, and profiler CTest checks. It uploads separate Debug and Release editor artifacts, each with the runtime shader.

### Download the GitHub build

1. Open the [Actions page](https://github.com/Boy1developer/EG-engine/actions).
2. Select the latest successful **Build Windows Editor** run.
3. Download either `EGEngine-windows-x64-Debug` or `EGEngine-windows-x64-Release` and unzip it.
4. Run `EGEngine.exe`.

Both configurations are development builds retained by GitHub Actions for 14 days. The Debug artifact is intended for debugging; the Release artifact is optimized. Neither is a stable release.

If startup stops after choosing a backend, the editor shows the failing initialization stage. It also writes a diagnostic log to `%TEMP%\EGEngine-startup.log`; include that file when reporting a startup problem.

You can also run the same workflow manually from the **Actions** tab by choosing **Build Windows Editor** and selecting **Run workflow**.

### Requirements

The Windows editor and Diligent renderer are mandatory CMake targets. CMake does not provide a core-only or renderer-free configuration; Diligent Engine, Dear ImGui, ImGuizmo, and DirectXMath are fetched at pinned versions during configuration.

- Windows 64-bit
- A Direct3D 11-capable GPU and x64 processor. Release artifacts use baseline x64 instructions and do not require AVX2.
- CMake 3.24 or newer
- Python available as `python`
- Internet access during the first build to fetch Diligent Engine, Dear ImGui, ImGuizmo, and DirectXMath

To build locally without Visual Studio, the PowerShell helper uses Zig as the C++ compiler and Ninja as the build tool. Install them for your user account with:

```powershell
python -m pip install --user ziglang ninja
```

Then build from the repository root:

```powershell
.\scripts\build.ps1
```

By default, generated files go to `%TEMP%\eg_engine_build`. To choose a different build directory:

```powershell
$env:EG_ENGINE_BUILD_DIR = 'C:\eg-engine-build'
.\scripts\build.ps1
```

The local build produces `EGEngine.exe`, the runtime shader at `assets/shaders/scene.hlsl`, and the `eg_engine_core`, `eg_imgui`, `eg_editor_panels`, and `eg_diligent_renderer` libraries. Each Debug and Release GitHub artifact includes its executable and shader file. Diligent Engine is the sole renderer for both the scene viewport and ImGui presentation. The copied `assets/shaders/scene.hlsl` is polled for edits and safely reloaded; shader compile failures keep the active pipeline. Normal launches show a Direct3D 11/12 picker before renderer initialization. For automation, set `EG_ENGINE_RENDERER_BACKEND=D3D12` or pass `--renderer=d3d12`; select Direct3D 11 with `D3D11` or `--renderer=d3d11`. Vulkan remains a documented, disabled backend stub. ImGuizmo provides Move, Rotate, and Scale controls; D3D12 interactive runtime validation and production hardening remain.

---

## 🧰 Technology

| Component | Selection | Status |
| --- | --- | --- |
| Core language | C++20 | In use |
| Editor UI | Dear ImGui | In use |
| Viewport gizmos | ImGuizmo | In use; includes transform tools and View Manipulate orientation control |
| Camera math | DirectXMath | In use; fetched header-only by CMake |
| Windows editor host | Win32 | In use |
| Renderer | Diligent Engine | In use (core renderer; sole rendering system) |
| Diligent backends | Direct3D 11 and Direct3D 12 | Both build and link in CI; D3D11 default, D3D12 runtime validation pending |
| Vulkan | Diligent Engine | Documented stub; disabled in this Windows build |
| Physics | Jolt Physics | Planned |
| Visual game logic | Event Sheets | Planned |
| Custom scripting | C++ | Planned, optional for engine users |

---

## 🗂️ Project Structure

| Path | Contents |
| --- | --- |
| `include/eg/engine/` | Scene objects, transforms, serialization, and fixed-step timing |
| `include/eg/editor/` | Editor camera, command history, panels, and viewport renderer interfaces |
| `src/engine/` | Scene, scene serialization, and fixed-step implementation |
| `src/editor/` | Editor camera and history logic, Dear ImGui panels, Win32 input host, and viewport interaction/picking |
| `src/render/` | Diligent Engine renderer implementation and scene drawing |
| `assets/` | Engine logo and Windows icon |
| `resources/` | Windows icon resource template |
| `scripts/` | Local build helper |
| `CMakeLists.txt` | CMake targets, pinned dependencies, strict project warnings, and CTest configuration |
| `tests/` | Dependency-free scene, camera input, runtime, serialization, and editor-history smoke tests |

---

## 🛣️ Roadmap

**In place**

- [x] Full-window editor layout without an extra titled ImGui window
- [x] C++20 scene object model with stable IDs and transforms
- [x] Cube and Capsule creation from the object list
- [x] Select objects by clicking them in the scene view
- [x] Q/Hand, W/Move, E/Rotate, R/Scale, and T/Universal gizmo tools with Local/Global mode
- [x] Transform snapping controls and configurable screen-space gizmo sizing
- [x] Ctrl/Shift multi-selection in the hierarchy and viewport transform propagation
- [x] Bounded undo/redo history for completed gizmo transform operations
- [x] Perspective/orthographic camera modes, camera settings, focus, and View Gizmo
- [x] Fly, orbit, pan, and zoom editor-camera controls with raw mouse capture during fly
- [x] Screen-relative A/D strafe and independently configurable horizontal/vertical mouse-look direction
- [x] Resolution-aware editor panel layout, draggable panel/Console splitters, and width-aware toolbar wrapping
- [x] Duplicate and delete selected objects
- [x] Dear ImGui object list and properties panel
- [x] Zig and CMake build path without Visual Studio
- [x] GitHub Actions dependency caching and strict warnings on project-owned targets
- [x] Windows CI smoke tests for scene creation, serialization, fixed-step runtime/Pause semantics, recent scenes, and editor-history undo/redo
- [x] CMake link-graph guard and CTest assertion that Diligent is the only renderer
- [x] Add a projected world grid, viewport performance/backend overlay, and editor Console/Log panel
- [x] Add rolling frame-time average/p95 and a 1000-cube profiling scene

**Planned**

- [x] Render cubes and capsules in the 3D viewport
- [x] Add viewport object picking and Move/Rotate/Scale gizmos
- [x] Add right mouse plus WASD fly-camera controls
- [x] Add editor camera navigation, projection settings, and view orientation controls
- [x] Add scene gizmo toolbar, snapping, multi-selection, and transform undo/redo
- [x] Add viewport box selection, broader scene/property undo and redo, and live transform-delta feedback during gizmo drags
- [ ] Add custom transform-axis hover highlights beyond ImGuizmo's built-in visuals
- [x] Integrate the initial Diligent Engine Direct3D 11 backend into the editor viewport and ImGui frame loop
- [x] Add runtime Diligent D3D11/D3D12 backend selection
- [x] Show a startup backend picker for normal launches before renderer initialization
- [x] Hot reload scene shader edits with safe Diligent pipeline replacement
- [ ] Hot reload mesh and texture assets without restarting the editor
- [ ] Validate D3D12 interactively and continue renderer production hardening
- [x] Upload separate Debug and Release editor artifacts in CI
- [x] Build and link the Diligent D3D12 backend in Debug and Release CI
- [ ] Connect Jolt Physics to scene objects
- [x] Save and load versioned JSON scenes with validation and stable object IDs
- [x] Add an Edit/Play/Pause/Stop split with an isolated runtime scene copy and exposed fixed-delta callback
- [x] Add persistent, validated recent-scene history (up to ten files)
- [ ] Add Event Sheet editing
- [ ] Add optional C++ scripting support
- [x] Add Plane and Cylinder primitives and per-object material color/roughness controls
- [ ] Add more object types and editor tools

---

## 🤝 Contributing

Contributions and feedback are welcome. For larger changes, open an issue first so the design can be discussed before implementation. Please keep generated build files and binaries out of pull requests.

---

## 👤 Author

**Mostafa Fathy (EG dev)** — independent developer.

---

## 📄 License

This project is released under the [GNU Affero General Public License v3.0](LICENSE) (AGPL-3.0).

<div align="center">

Made by **Mostafa Fathy (EG dev)**

</div>
