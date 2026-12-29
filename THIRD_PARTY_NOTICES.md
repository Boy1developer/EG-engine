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
for or modification of the EG Engine license (Apache-2.0 WITH LLVM-exception). Diligent Engine includes additional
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

These notices cover dependencies directly fetched by this repository. Diligent Engine
and its pinned submodules may include further third-party components; preserve and
consult their upstream notices when redistributing the complete dependency tree.
