# Third-party notices

This project incorporates the following third-party software. Its license remains
separate from the EG Engine license (Apache-2.0 WITH LLVM-exception) in `LICENSE`.

## Diligent Engine

- Project: Diligent Engine, including DiligentCore and DiligentTools.
- Upstream: <https://github.com/DiligentGraphics/DiligentEngine>
- Version: v2.5.6 (`5301bfd3bb36fe231fee31ae2a28a4e5175a7551`), with Core and Tools
  submodule revisions pinned by that upstream commit.
- License: Apache License, Version 2.0.
- Full license text: <https://github.com/DiligentGraphics/DiligentEngine/blob/v2.5.6/License.txt>

The Apache License, Version 2.0, applies to Diligent Engine and is not a replacement
for or modification of the EG Engine license. Diligent Engine includes additional
third-party components with their own licenses; consult the corresponding notices in
the pinned upstream source before redistributing those components.

## Dear ImGui

- Project: Dear ImGui.
- Upstream: <https://github.com/ocornut/imgui>
- Version: v1.91.8 (pinned in CMake).
- License: MIT License.
- Full license text: included in the pinned upstream `LICENSE.txt`.

## ImGuizmo

- Project: ImGuizmo.
- Upstream: <https://github.com/CedricGuillemet/ImGuizmo>
- Version: 1.10 (pinned in CMake).
- License: MIT License.
- Full license text: included in the pinned upstream `LICENSE` file.

## DirectXMath

- Project: DirectXMath.
- Upstream: <https://github.com/microsoft/DirectXMath>
- Version: `oct2024` (pinned in CMake).
- License: MIT License.
- Full license text: included in the pinned upstream `LICENSE` file.

## GLFW

- Project: GLFW (window and input on Linux).
- Upstream: <https://github.com/glfw/glfw>
- Version: 3.4 (pinned in CMake).
- License: zlib/libpng License.
- Full license text: included in the pinned upstream `LICENSE.md` file.

## GTK 3 (optional)

- Project: GTK 3 (Linux file dialogs; used only when found at build time).
- Upstream: <https://gitlab.gnome.org/GNOME/gtk>
- Version: the system package (not fetched by this repository).
- License: GNU Lesser General Public License, version 2.1 or later.
- Full license text: shipped with the system package.

## ufbx

- Project: ufbx (single-file FBX importer library).
- Upstream: <https://github.com/ufbx/ufbx>
- Version: pinned commit `11d3539f95bd65216549f2a961fb3f087c6df800` (v0.24.0).
- License: MIT License or Public Domain, at the user's option.
- Full license text: included in the pinned upstream `LICENSE` file.

## stb_image

- Project: stb_image (part of the stb single-file libraries).
- Upstream: <https://github.com/nothings/stb>
- Version: pinned commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799`.
- License: public domain or MIT License, at the user's option.
- Full license text: included in the pinned upstream `stb_image.h` header.

These notices cover dependencies directly fetched by this repository. Diligent Engine
and its pinned submodules may include further third-party components; preserve and
consult their upstream notices when redistributing the complete dependency tree.
