<div align="center">

<img src="assets/eg-engine-icon.png" alt="EG Engine icon" width="160">

# EG Engine

**A 3D game engine and scene editor built with C++.**

An open-source engine project with an Event Sheet workflow as its primary scripting option and C++ available for custom code.

![Status](https://img.shields.io/badge/status-early%20prototype-orange?style=for-the-badge)
[![Windows Build](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml/badge.svg?branch=main)](https://github.com/Boy1developer/EG-engine/actions/workflows/build-windows.yml)
![Language](https://img.shields.io/badge/language-C%2B%2B20-blue?style=for-the-badge&logo=cplusplus)
![Platform](https://img.shields.io/badge/platform-Windows-0078D6?style=for-the-badge&logo=windows)
![License: MIT](https://img.shields.io/badge/license-MIT-green?style=for-the-badge)

[**✨ Features**](#-features) ·
[**🚀 Build from Source**](#-build-from-source) ·
[**🧰 Technology**](#-technology) ·
[**🗂️ Project Structure**](#-project-structure) ·
[**🛣️ Roadmap**](#-roadmap)

</div>

> **📌 Project status:** EG Engine is an early prototype. The Windows editor includes a live 3D viewport for cubes and capsules, rendered by the initial Direct3D 11 renderer. The editor supports object picking, ImGuizmo transform tools, multi-selection with box selection, undo/redo for all scene edits, scene saving and loading, and a standalone editor camera with fly, orbit, pan, zoom, focus, and perspective/orthographic views. Diligent Engine integration, and Event Sheet scripting remain planned work.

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
- The initial object types are **Cube** and **Capsule**.
- Right-click the object list to add an object. New objects start at `(0, 0, 0)` with unit scale and become selected automatically.
- The properties panel edits the object name and its position, rotation, and size on the X, Y, and Z axes.
- Click a mesh in the viewport to select it; Ctrl/Shift selection is available for working with multiple objects, and the object list and properties inspector stay synchronized.
- Use the Q/Hand, W/Move, E/Rotate, R/Scale, and T/Universal toolbar tools; Local/Global space, Pivot/Center options, and configurable transform snapping are available.
- Select multiple objects with Ctrl-click or a Shift range in the hierarchy; transform the selection together in the viewport.
- Undo/redo every scene edit (create, delete, duplicate, rename, property and gizmo changes) with Ctrl+Z / Ctrl+Y (or Ctrl+Shift+Z). Ctrl+D duplicates the selection and Delete removes it.
- Drag across the viewport to box-select; hold Ctrl or Shift to add to the selection.
- Save and open scenes as `.egscene` files (JSON) from the File menu or with Ctrl+N / Ctrl+O / Ctrl+S / Ctrl+Shift+S. Unsaved changes are confirmed before they are discarded.
- Right mouse + WASD flies the camera; Q/E move vertically, Shift increases speed, and Ctrl/Alt slows down. Scroll while flying adjusts speed; the viewport shows the updated speed briefly.
- Alt+left mouse orbits around the pivot, middle mouse pans, and scroll zooms when not flying. The Q/Hand tool uses left-drag to pan.
- Press F to smoothly focus the selected object; double-click its hierarchy row to focus it. Press P or use the toolbar to switch between perspective and orthographic projection.
- Click an axis of the View Gizmo in the viewport corner to look from that side. New scenes start with a ground, a cube and a capsule. Camera speed, acceleration, smoothing, FOV, clip planes, orthographic size, and input sensitivities are configurable.
- Play, Pause and Stop run Jolt Physics (Ctrl+P). Each object has a body type (None, Static or Dynamic), mass, friction and bounce. Stop restores the edited scene.
- Dockable Hierarchy, Scene, Inspector, Console and Event Sheet (placeholder) panels; Window > Reset Layout restores the default.
- The viewport shows a ground grid and outlines selected objects.

### 🚧 Planned engine features

- Integrate Diligent Engine as the production 3D renderer.
- Event Sheet authoring and optional C++ scripting.
- Additional object types.

---

## 🚀 Build from Source

GitHub Actions builds a Windows x64 editor executable whenever changes are pushed to `main`. The current executable opens the editor with a working Direct3D 11 scene viewport.

### Download the GitHub build

1. Open the [Actions page](https://github.com/Boy1developer/EG-engine/actions).
2. Select the latest successful **Build Windows Editor** run.
3. Download the `EGEngine-windows-x64` artifact and unzip it.
4. Run `EGEngine.exe`.

The artifact is a development build retained by GitHub Actions for 14 days. It is not a stable release.

You can also run the same workflow manually from the **Actions** tab by choosing **Build Windows Editor** and selecting **Run workflow**.

### Requirements

- Windows 64-bit
- CMake 3.24 or newer
- Python available as `python`
- Internet access during the first build to fetch Dear ImGui, ImGuizmo, DirectXMath, nlohmann/json, and Jolt Physics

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

The local build produces `EGEngine.exe` along with the `eg_engine_core`, `eg_imgui`, and `eg_editor_panels` libraries. Direct3D 11 presents Dear ImGui and renders the initial scene viewport. ImGuizmo provides Move, Rotate, and Scale controls. Diligent Engine remains the intended production renderer.

---

## 🧰 Technology

| Component | Selection | Status |
| --- | --- | --- |
| Core language | C++20 | In use |
| Editor UI | Dear ImGui | In use |
| Viewport gizmos | ImGuizmo | In use; includes transform tools and View Manipulate orientation control |
| Camera math | DirectXMath | In use; fetched header-only by CMake |
| Windows editor host and initial viewport | Win32 + Direct3D 11 | In use |
| Production 3D rendering | Diligent Engine | Planned; initial viewport uses Direct3D 11 |
| Physics | Jolt Physics | Planned |
| Visual game logic | Event Sheets | Planned |
| Custom scripting | C++ | Planned, optional for engine users |

---

## 🗂️ Project Structure

| Path | Contents |
| --- | --- |
| `include/eg/engine/` | Scene objects and transform types |
| `include/eg/editor/` | Editor camera, command history, panels, and viewport renderer interfaces |
| `src/engine/` | Scene implementation |
| `src/editor/` | Editor camera and history logic, Dear ImGui panels, Win32 input host, and Direct3D 11 scene rendering |
| `assets/` | Engine logo and Windows icon |
| `resources/` | Windows icon resource template |
| `scripts/` | Local build helper |
| `tests/` | Scene file and undo/redo tests (run with `ctest`) |
| `CMakeLists.txt` | CMake project and dependencies |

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
- [x] Duplicate and delete selected objects
- [x] Dear ImGui object list and properties panel
- [x] Zig and CMake build path without Visual Studio

**Planned**

- [x] Render cubes and capsules in the 3D viewport
- [x] Add viewport object picking and Move/Rotate/Scale gizmos
- [x] Add right mouse plus WASD fly-camera controls
- [x] Add editor camera navigation, projection settings, and view orientation controls
- [x] Add scene gizmo toolbar, snapping, multi-selection, and transform undo/redo
- [x] Add box selection and undo/redo coverage for object creation, deletion, duplication, and property edits
- [ ] Add custom axis-hover and drag-delta feedback beyond ImGuizmo's built-in visuals
- [ ] Integrate Diligent Engine as the production renderer
- [x] Connect Jolt Physics to scene objects
- [x] Save and load scenes
- [ ] Add Event Sheet editing
- [ ] Add optional C++ scripting support
- [ ] Add more object types and editor tools

---

## 🤝 Contributing

Contributions and feedback are welcome. For larger changes, open an issue first so the design can be discussed before implementation. Please keep generated build files and binaries out of pull requests.

---

## 👤 Author

**Mostafa Fathy (EG dev)** — independent developer.

---

## 📄 License

This project is released under the [MIT License](LICENSE).

<div align="center">

Made by **Mostafa Fathy (EG dev)**

</div>

## Branch `core`: Wicked Engine core (work in progress)

This branch moves rendering, scene and physics onto [Wicked Engine](https://github.com/turanszkij/WickedEngine)
(MIT, pinned as the `extern/WickedEngine` submodule). The old D3D11 editor stays on `main`.

    git submodule update --init extern/WickedEngine
    cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DEG_ENGINE_USE_WICKED=ON
    cmake --build build --config Release --target eg_wicked_editor

The first run compiles Wicked's shaders, which takes a few minutes on a slow machine.

### Editor shell

`src/wicked/EGApp.cpp` draws the whole editor with Dear ImGui docking: a Godot-style dark
theme, a default dock layout (Scene and FileSystem on the left, Inspector on the right, Output
at the bottom, the 3D view in the central node) and menu / transport bars. Icons come from
Font Awesome 6 Free Solid (`assets/fonts/fa-solid-900.ttf`), which is copied next to
`EGEngine.exe` by the build and merged into the ImGui font at startup.

### Third-party assets

- **Font Awesome Free 6** icons, font licensed under the SIL Open Font License 1.1.
  See `assets/fonts/LICENSE.txt`. Copyright Fonticons, Inc.

