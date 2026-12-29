# Design note: dropping the `ImTextureID=void*` override

Status: proposal, not scheduled. Written during the robustness pass (Step 21)
to record the trade-offs before anyone starts.

## Problem

CMake defines `ImTextureID=void*` (`eg_imgui` PUBLIC,
`eg_diligent_renderer` PRIVATE, `CMakeLists.txt`) because the pinned
DiligentTools v2.5.6 expects `ImTextureID` to be a pointer type. Every
texture blit therefore goes through a cast:

- `EditorPanelsViewport.cpp`: viewport render target
- `EditorPanels.cpp`: object-list thumbnails
- `ModelImportDialog.cpp`: import preview

Costs:

- Type safety is gone at those sites: any pointer converts to
  `ImTextureID`, so a wrong handle type compiles.
- It blocks upgrading both Dear ImGui and DiligentTools: newer Dear ImGui
  releases move `ImTextureID` toward an opaque typed handle, and the
  `void*` macro then breaks the backend that consumes it. The override is
  a pin that freezes two libraries at once.

## Options

A. **Stay on `void*` + DiligentTools v2.5.6.** Zero work; the casts work
   and are contained to three sites. Upgrade debt grows each release.

B. **Upgrade Diligent Engine + Tools to a release whose ImGui layer
   accepts a typed `ImTextureID` with the pinned Dear ImGui.** Remove
   both compile definitions; the three cast sites assign the renderer's
   texture-view handle directly. (First step of the work is reading the
   upstream release notes to identify which release supports this; do not
   guess a version number.)
   The renderer interface does not change: `IRenderer::
   ViewportTexture()` already returns a dedicated handle type; only the
   ImGui-facing conversion changes.

C. **Keep the macro, hide the casts behind one helper.** Cosmetic only;
   solves neither the typing nor the upgrade block. Rejected as a
   standalone step (fine as a pre-step if B is scheduled later).

## Migration (option B)

- Bump the `FetchContent` pins for DiligentEngine (and its DiligentTools
  submodule, which follows the same pin).
- Delete both `ImTextureID=void*` definitions.
- Fix the three cast sites and the `eg_imgui_diligent` backend if it
  casts internally against the old assumption.
- Re-verify the three blit paths visually: 3D viewport, import-dialog
  preview, object-list thumbnails. CI smoke renders the viewport headless
  but cannot judge the image; this needs the manual check with a Windows
  artifact.

## Tests

- Build + CI smoke (null and Vulkan, Debug and Release) green with the
  macro gone - proof the backend accepts the typed handle.
- Manual: open a project; viewport shows the scene, object thumbnails
  render, model import preview renders. (Existing manual-check style for
  editor-visible changes.)

## Recommendation

Option B, scheduled together with the next Diligent pin bump rather than
as a standalone upgrade. The change itself is small (two defines, three
casts, one upstream dependency), but a Diligent bump deserves its own
focused step with visual verification, not a ride-along in unrelated
work. Until then, option A is fine - the `void*` path is contained and
working.
