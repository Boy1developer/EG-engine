<div align="center">

<img src="assets/eg-engine-icon.png" alt="EG Engine icon" width="160">

# EG Engine

**A 3D game engine and scene editor built with C++.**

An open-source engine project with an Event Sheet workflow as its primary scripting option and C++ available for custom code.

![Status](https://img.shields.io/badge/status-early%20prototype-orange?style=for-the-badge)
![Language](https://img.shields.io/badge/language-C%2B%2B20-blue?style=for-the-badge&logo=cplusplus)
![Platform](https://img.shields.io/badge/platform-Windows-0078D6?style=for-the-badge&logo=windows)
![License: MIT](https://img.shields.io/badge/license-MIT-green?style=for-the-badge)

[**✨ Features**](#-features) ·
[**🚀 Build from Source**](#-build-from-source) ·
[**🧰 Technology**](#-technology) ·
[**🗂️ Project Structure**](#-project-structure) ·
[**🛣️ Roadmap**](#-roadmap)

</div>

> **📌 Project status:** EG Engine is at an early prototype stage. The repository currently contains the scene data model and Dear ImGui editor panels. It does not yet produce a standalone editor application; the window, 3D viewport, Diligent renderer, and Jolt physics integration are still to be built.

---

## 📖 Overview

EG Engine is being developed as a C++ 3D game engine with an editor that lets creators build scenes and logic visually. The planned workflow is:

- **Event Sheets** for creating game behavior without requiring C++.
- **C++ scripting** as an optional way to add custom behavior and deeper control.
- A 3D scene editor for creating and editing objects.

The first editor layout has three panels: an object list on the left, a scene viewport in the center, and an object properties panel on the right.

---

## ✨ Features

### 🧱 Scene and editor foundation

- Scene objects have stable IDs, editable names, and position, rotation, and scale values.
- The initial object types are **Cube** and **Capsule**.
- Right-click the object list to add an object. New objects start at `(0, 0, 0)` with unit scale and become selected automatically.
- The properties panel edits the object name and its position, rotation, and size on the X, Y, and Z axes.
- Dear ImGui panels are arranged as an object list, a central viewport area, and a properties inspector.

### 🚧 Planned engine features

- Diligent Engine rendering and a working 3D viewport.
- Jolt Physics integration.
- Event Sheet authoring and optional C++ scripting.
- Scene saving, loading, and additional object types.

---

## 🚀 Build from Source

The current build compiles the engine foundation and editor panel libraries. It does **not** create an `.exe` yet.

### Requirements

- Windows 64-bit
- CMake 3.24 or newer
- Python available as `python`
- Internet access during the first build to fetch Dear ImGui

The build script uses Zig as the C++ compiler and Ninja as the build tool, so Visual Studio is not required. Install them for your user account with:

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

The build produces the `eg_engine_core`, `eg_imgui`, and `eg_editor_panels` static libraries.

---

## 🧰 Technology

| Component | Selection | Status |
| --- | --- | --- |
| Core language | C++20 | In use |
| Editor UI | Dear ImGui | Panel code in place; app host pending |
| 3D rendering | Diligent Engine | Planned |
| Physics | Jolt Physics | Planned |
| Visual game logic | Event Sheets | Planned |
| Custom scripting | C++ | Planned, optional for engine users |

---

## 🗂️ Project Structure

| Path | Contents |
| --- | --- |
| `include/eg/engine/` | Scene objects and transform types |
| `include/eg/editor/` | Editor panel interface |
| `src/engine/` | Scene implementation |
| `src/editor/` | Dear ImGui editor panels |
| `assets/` | Engine logo and Windows icon |
| `resources/` | Windows icon resource template |
| `scripts/` | Local build helper |
| `CMakeLists.txt` | CMake project and dependencies |

---

## 🛣️ Roadmap

**In place**

- [x] C++20 scene object model with stable IDs and transforms
- [x] Cube and Capsule creation from the object list
- [x] Dear ImGui object list and properties panel
- [x] Zig and CMake build path without Visual Studio

**Planned**

- [ ] Add the editor window and application entry point
- [ ] Render the 3D viewport with Diligent Engine
- [ ] Connect Jolt Physics to scene objects
- [ ] Save and load scenes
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
