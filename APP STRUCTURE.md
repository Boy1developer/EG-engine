# APP STRUCTURE

> Mandatory project map for EG Engine. Every file under `include/`, `src/`,
> `assets/shaders/`, `scripts/` and `tests/` is listed here, and
> `scripts/check_app_structure.py` fails the build when this document and the
> repository disagree. Keep it updated in every commit.

## Overview

EG Engine is a C++20 engine and editor for Windows, with a growing Linux target.
The editor UI is Dear ImGui + ImGuizmo; the scene renderer is behind
`eg::render::IRenderer` and today runs on Diligent Engine (Direct3D 11 by
default, Direct3D 12 selectable).
The engine core (`eg_engine_core`) is platform-free and testable on Linux; the
editor, windowing and rendering are Windows code today.
The target architecture is a single renderer (bgfx) on both platforms with a
shared platform layer (GLFW): Windows defaults to Direct3D 11, Linux to Vulkan.
The scene format is versioned JSON owned by EG Engine; the project license is
AGPL-3.0.

## Directory Tree

### include/eg/editor

- `include/eg/editor/EditorCamera.hpp` - fly/orbit/focus editor camera with perspective/ortho projection blend and `ToCameraView()`.
- `include/eg/editor/EditorHistory.hpp` - snapshot-based undo/redo stacks for scene and event-sheet edits.
- `include/eg/editor/EditorInputGuards.hpp` - guards that keep editor shortcuts from firing while text input, popups or the play session own the keyboard.
- `include/eg/editor/EditorPanels.hpp` - the main editor UI class: menus, viewport, objects list, properties, event sheet, console and dialogs.
- `include/eg/editor/EventIcons.hpp` - small vector icons for event rows and the picker, drawn with ImDrawList (no image assets).
- `include/eg/editor/EventInputMap.hpp` - engine key codes <-> ImGui key mapping for event rows.
- `include/eg/editor/EventPickerDialog.hpp` - create/edit one condition or action row; the panel applies the result so undo stays in one place.
- `include/eg/editor/EventSheetPanel.hpp` - table view of the scene's event sheet with selection, context menus and keyboard navigation.
- `include/eg/editor/FrameTimeProfiler.hpp` - rolling frame-time statistics used by the editor performance overlay.
- `include/eg/editor/ModelCache.hpp` - editor-side CPU model cache keyed by the same identity the renderer uses for GPU meshes.
- `include/eg/editor/ModelImportDialog.hpp` - FBX import/edit dialog with background loading and a live PBR preview on a private render target.
- `include/eg/editor/NativeFileDialog.hpp` - platform file/folder pick and save dialogs.
- `include/eg/editor/RecentProjects.hpp` - persisted ten-entry recent-project list (UTF-8 paths in a per-user file).
- `include/eg/editor/RecentScenes.hpp` - persisted ten-entry recent-scene list (UTF-8 paths in a per-user file).
- `include/eg/editor/SceneTransform.hpp` - the shared row-vector transform convention (scale, then Euler rotation, then translation) and the world matrix.
- `include/eg/editor/SceneViewportRenderer.hpp` - viewport camera state, world<->screen projection, picking, rectangle selection and gizmo manipulation.
- `include/eg/editor/StartupDiagnostics.hpp` - startup log writer (today Win32 temp-file based; becomes portable in B5).

### include/eg/engine

- `include/eg/engine/AngleMath.hpp` - shared rotation/angle math for the event system (header-only, degrees, Mat3).
- `include/eg/engine/CollisionMath.hpp` - portable collision math shared by the runtime and the editor (row-vector convention).
- `include/eg/engine/CollisionMesh.hpp` - collision triangle soup plus a flat BVH built once per model content hash.
- `include/eg/engine/CursorLockPolicy.hpp` - the per-frame decision of the system cursor mode (normal, locked, hidden).
- `include/eg/engine/EditorSettings.hpp` - per-project editor settings stored in `settings/editor.json`.
- `include/eg/engine/EventAnalysis.hpp` - row-level diagnostics over expression value ranges (impossible comparisons and writes).
- `include/eg/engine/EventCatalog.hpp` - one condition or action as the UI, serializer and compiler see it (stable id, fields, value kinds).
- `include/eg/engine/EventNumeric.hpp` - the numeric policy for every event value that reaches a condition or a transform.
- `include/eg/engine/EventRuntime.hpp` - compiles an event sheet into flat arrays and executes it per fixed tick.
- `include/eg/engine/EventSheet.hpp` - the event sheet data model (events, conditions, actions, value kinds).
- `include/eg/engine/Expression.hpp` - the hand-written expression language (compile to bytecode, evaluate, range analysis).
- `include/eg/engine/FixedTimestep.hpp` - bounded fixed-timestep accumulator so a long frame cannot spiral.
- `include/eg/engine/KeyCode.hpp` - engine-owned keyboard identity, independent of the windowing library.
- `include/eg/engine/Light.hpp` - light data plus the pure light math (direction from Euler degrees, hemisphere combine, shadow camera fit).
- `include/eg/engine/MaterialBindingCache.hpp` - bounded least-recently-used policy for the renderer's material bindings.
- `include/eg/engine/MaterialKey.hpp` - allocation-free identity of one material binding (textures, variant, scalars).
- `include/eg/engine/MaterialProperties.hpp` - the PBR material property registry: ids, ranges, editor contents and accessors.
- `include/eg/engine/MaterialQuery.hpp` - O(1) transparency/blend queries over an object's material.
- `include/eg/engine/MathKernel.hpp` - the single numeric kernel (strict arithmetic, exact cardinal trig, domain-checked functions).
- `include/eg/engine/MouseCode.hpp` - engine-owned mouse-button identity, independent of the windowing library.
- `include/eg/engine/ObjectMetrics.hpp` - local bounds of an object (analytic primitives, model bounds via a callback).
- `include/eg/engine/Project.hpp` - the project manifest model and version policy.
- `include/eg/engine/ProjectCopy.hpp` - copies a project folder to a new location (Save As, staged then renamed).
- `include/eg/engine/ProjectPaths.hpp` - the project-relative, forward-slash, UTF-8 path layer.
- `include/eg/engine/ProjectSerializer.hpp` - project manifest (`*.egproj`) JSON read/write.
- `include/eg/engine/RayMath.hpp` - ray vs shape math shared by editor picking and the event runtime.
- `include/eg/engine/RuntimeSession.hpp` - Play/Pause/Resume/Stop session running an isolated copy of the scene.
- `include/eg/engine/Scene.hpp` - the scene model: objects, library templates, lights, event sheet, ids and revisions.
- `include/eg/engine/SceneSerializer.hpp` - the versioned scene JSON format.
- `include/eg/engine/ValueRange.hpp` - interval ranges of sub-expressions used by the compile/edit-time analysis.
- `include/eg/engine/Vec3.hpp` - minimal three-component vector used across the engine.

### include/eg/engine/assets

- `include/eg/engine/assets/ImageData.hpp` - PNG/JPEG/TGA decode to bounded RGBA8 plus a box-filtered mip chain.
- `include/eg/engine/assets/MaterialSerializer.hpp` - material file read/write and ORM channel packing.
- `include/eg/engine/assets/ModelData.hpp` - CPU model data (meshes, materials, embedded textures) from the FBX importer.

### include/eg/render

- `include/eg/render/DiligentRenderer.hpp` - the Diligent Engine Direct3D 11/12 implementation of the renderer interface.
- `include/eg/render/IRenderer.hpp` - the backend-agnostic renderer interface consumed by the editor.

### src/editor

- `src/editor/EditorCamera.cpp` - editor camera movement, orbit, focus animation and `ToCameraView`.
- `src/editor/EditorHistory.cpp` - undo/redo snapshot stacks.
- `src/editor/EditorPanels.cpp` - the main editor UI implementation (menus, viewport, properties, objects, console, dialogs).
- `src/editor/EventIcons.cpp` - event icon drawing.
- `src/editor/EventInputMap.cpp` - key mapping tables.
- `src/editor/EventPickerDialog.cpp` - the condition/action row dialog.
- `src/editor/EventSheetPanel.cpp` - the event sheet table view.
- `src/editor/ModelCache.cpp` - CPU model cache.
- `src/editor/ModelImportDialog.cpp` - FBX import dialog and its preview rendering.
- `src/editor/NativeFileDialog_win32.cpp` - Win32 common-dialog implementation of the file dialogs.
- `src/editor/SceneViewportRenderer.cpp` - viewport matrices, projection, picking, selection rectangle and gizmo math.
- `src/editor/WinMain.cpp` - the Windows entry point: backend picker, window setup, message loop and the editor frame.

### src/engine

- `src/engine/CollisionMath.cpp` - ray/shape and sweep collision helpers.
- `src/engine/CollisionMesh.cpp` - triangle-soup BVH build and queries.
- `src/engine/CursorLockPolicy.cpp` - cursor mode policy.
- `src/engine/EventAnalysis.cpp` - row analysis over expression ranges.
- `src/engine/EventCatalog.cpp` - the condition/action catalog.
- `src/engine/EventRuntime.cpp` - event sheet compilation and per-tick execution.
- `src/engine/EventSheet.cpp` - event sheet model and validation.
- `src/engine/Expression.cpp` - expression parser, compiler, evaluator and range analysis.
- `src/engine/ImageData.cpp` - image decode and mip generation (stb_image).
- `src/engine/KeyCode.cpp` - key identity helpers.
- `src/engine/Light.cpp` - light math helpers.
- `src/engine/MaterialBindingCache.cpp` - LRU binding cache.
- `src/engine/MaterialKey.cpp` - material binding identity and hashing.
- `src/engine/MaterialProperties.cpp` - material property registry.
- `src/engine/ModelImporter.cpp` - FBX import through ufbx into CPU model data.
- `src/engine/ObjectMetrics.cpp` - local bounds for every object type.
- `src/engine/Project.cpp` - project manifest model.
- `src/engine/ProjectCopy.cpp` - project folder copy.
- `src/engine/ProjectPaths.cpp` - project path resolution.
- `src/engine/ProjectSerializer.cpp` - project manifest and editor settings JSON.
- `src/engine/RayMath.cpp` - ray/shape intersection math.
- `src/engine/Scene.cpp` - scene model, templates, ids and revisions.
- `src/engine/SceneSerializer.cpp` - scene JSON read/write.

### src/render

- `src/render/DiligentRenderer.cpp` - the Diligent Direct3D 11/12 renderer: device, pipelines, meshes, textures, materials, shadows, scene submission and ImGui integration.

### assets/shaders

- `assets/shaders/scene.hlsl` - the scene vertex/pixel shader: PBR, normal mapping, parallax, triplanar, clear coat, sheen, anisotropy, ACES tone mapping, shadow comparison sampling.

### scripts

- `scripts/build.ps1` - the local Windows build helper (configure + build + test).
- `scripts/bench_compare.py` - compares a `--bench` measurement JSON against the baseline and the hard frame-time targets (PASS/FAIL); `--self-test` runs on synthetic data for CI.

### tests

- `tests/AngleMathTests.cpp` - unit tests for the angle/rotation math.
- `tests/CollisionTests.cpp` - unit tests for collision math and meshes.
- `tests/EventSheetTests.cpp` - event model, expression, runtime and cursor policy tests.
- `tests/MaterialPropertyTests.cpp` - material property registry tests.
- `tests/MathSafetyTests.cpp` - the math-safety suite for the event system (NaN/domain/range/fuzz/soak).
- `tests/RendererGuardTests.cpp` - checks the renderer backend names; Windows only.
- `tests/SceneSmokeTests.cpp` - scene, serializer, project, viewport, picking and editor settings smoke tests.
- `tests/data/cube.fbx` - binary fixture used by the model import and collision tests.

## Module Map

| Module | Kind | Files | Depends on |
| --- | --- | --- | --- |
| `eg_engine_core` | static library | all `src/engine/*.cpp` | ufbx (private), stb_image (headers), C++ standard library |
| `eg_renderer_interface` | interface library | `include/eg/render/IRenderer.hpp` | `eg_engine_core` |
| `eg_diligent_renderer` | static library (Windows) | `src/render/DiligentRenderer.cpp`, `include/eg/render/DiligentRenderer.hpp` | `eg_renderer_interface`, Diligent Engine D3D11/D3D12, Diligent-Imgui, DirectXMath |
| `eg_editor_panels` | static library | `src/editor/*.cpp` (except `WinMain.cpp`, `NativeFileDialog_win32.cpp`) | `eg_engine_core`, `eg_imgui`, `imguizmo`, DirectXMath |
| `eg_engine_editor` | executable (Windows) | `src/editor/WinMain.cpp`, `src/editor/NativeFileDialog_win32.cpp` | `eg_editor_panels`, `eg_diligent_renderer` |
| `eg_platform` | **planned** (B2) | `include/eg/platform/`, `src/platform/` | GLFW |
| `eg_render_common` | **planned** (C2) | `src/render/common/` | `eg_engine_core` |
| `eg_renderer_bgfx` | **planned** (D1) | `src/render/bgfx/` | `eg_render_common`, bgfx/bx/bimg |

## Dependency Graph

```text
eg_engine_editor (WinMain)
  -> eg_editor_panels
       -> eg_engine_core
       -> eg_imgui -> imguizmo
       -> DirectXMath
  -> eg_diligent_renderer
       -> eg_renderer_interface
            -> eg_engine_core
       -> Diligent-GraphicsEngineD3D11/12-static
       -> Diligent-Imgui

target (after the bgfx plan):
eg_engine_editor -> eg_editor_panels -> eg_render_common -> eg_engine_core
                                  \-> eg_renderer_bgfx  -> bgfx/bx/bimg
                                  \-> eg_renderer_diligent (temporary, until F5)
eg_platform <- GLFW (used by the editor app, not by the renderers)
```

No cycles: the renderer interface never includes editor code, and the editor
camera only enters the renderer through `EditorCamera::ToCameraView()`.

## Frame Flow

Current Windows editor, single thread (`src/editor/WinMain.cpp`):

1. Win32 message pump (`PeekMessageW`/`DispatchMessageW`); the window procedure
   feeds raw mouse deltas while the cursor is locked.
2. Minimized window: `WaitMessage()` and skip the frame.
3. Clamp the raw mouse delta and hand it to `EditorPanels`.
4. Run queued editor actions (file dialogs are modal and run between frames).
5. `IRenderer::BeginFrame`.
6. `IRenderer::BeginUiFrame` (ImGui new frame for Win32 + Diligent).
7. `EditorPanels::Draw(scene, viewport, renderer)`:
   - `SceneViewportRenderer::UpdateCameraState(EditorCamera, w, h)`,
   - ImGui panels, gizmo, event sheet, console,
   - `RenderScene` for the main viewport and for every open preview target
     (model import, and later the camera preview window).
8. Apply the wanted cursor mode.
9. `IRenderer::EndFrame` (ImGui render pass + present).

After the bgfx plan the same flow runs through `EditorApp` with `IPlatform`
events at the top and `bgfx::frame()` at the end.

## View ID Table

No bgfx ViewIds exist yet. Today the renderer addresses targets by handle
(`MainViewportTarget = 0`, offscreen targets from `CreateRenderTarget`).

Planned bgfx views (filled in as the steps land):

| ViewId | Use | Status |
| --- | --- | --- |
| 0-7 | directional shadow maps (one per light) | planned (D8) |
| 8 | main scene viewport | planned (D9) |
| 9 | secondary targets (model import preview) | planned (D9) |
| 10 | camera preview window | planned (deferred window plan) |
| 255 | ImGui overlay | planned (D11) |

## Uniform & Constant Layouts

Diligent today (`src/render/DiligentRenderer.cpp`, HLSL in
`assets/shaders/scene.hlsl`). Row-major matrices, row-vector multiplication.

| Buffer | HLSL register | Struct | Size | Fields |
| --- | --- | --- | --- | --- |
| Per object | `b0` | `SceneConstants` | 208 bytes (asserted) | `worldViewProjection` (0), `world` (64), `normal` (128), `objectFlags` (192) |
| Per material | `b1` | `MaterialConstants` | 14 x float4 = 224 bytes | baseColor+metallic, emissive+roughness, surface options, uv main/emissive/detail, surface modes, specular options, ORM channels, feature flags, clear coat, sheen, specular params, misc params |
| Per frame | `b2` | `FrameConstants` | 1008 bytes | camera position, ambient A + columns X/Y/Z, 8 directional directions/colors/shadow params, light counts, exposure, 8 light view-projections |
| Shadow object | `b0` (shadow pass) | `ShadowObjectConstants` | 64 bytes | shadow world-view-projection |

Planned bgfx layout (D4) converts these cbuffers to `vec4` uniform arrays with
`static_assert(sizeof % 16 == 0)` and `offsetof` per field.

## Shader Table

| Shader | Source | Entry points | Profile | Compilation |
| --- | --- | --- | --- | --- |
| Scene | `assets/shaders/scene.hlsl` | scene VS/PS | `vs_5_0` / `ps_5_0` (D3D11), D3D12 via Diligent | runtime compile through Diligent |
| Shadow | inline HLSL string in `src/render/DiligentRenderer.cpp` | depth-only VS, no PS | `vs_5_0` | runtime compile |
| ImGui | Diligent-Imgui shaders | UI VS/PS | engine-provided | Diligent-Imgui |
| bgfx scene | **planned** (D3): `scene.vs.sc`, `scene.fs.sc`, `varying.def.sc` + `pbr.sh`, `shadow.sh`, `triplanar.sh`, `common.sh` | - | spirv always, dxbc `s_5_0` on Windows, glsl for GL | build-time with shaderc, embedded as headers |

## Texture Slot Table

`assets/shaders/scene.hlsl` today:

| Slot | Texture | Slot | Texture |
| --- | --- | --- | --- |
| `t0` | albedo | `t10` | clear-coat roughness |
| `t1` | normal | `t11`-`t18` | shadow maps 0-7 (comparison) |
| `t2` | ORM (channels per material) | `s0` | material sampler |
| `t3` | emissive | `s1` | shadow comparison sampler |
| `t4` | height/parallax | | |
| `t5` | specular | | |
| `t6` | detail mask | | |
| `t7` | detail albedo | | |
| `t8` | detail normal | | |
| `t9` | clear-coat mask | | |

19 texture slots + 2 samplers: the limit checked by the A3 feasibility spike. A
shadow atlas (D8) reduces the shadow slots to one.

## Resource Lifetime

| Resource | Owner | Freed |
| --- | --- | --- |
| viewport color/depth textures | `DiligentRenderer::Impl` | on resize, on shutdown |
| offscreen render targets | `DiligentRenderer::Impl` (`renderTargets` map) | `DestroyRenderTarget`, shutdown |
| GPU meshes | `DiligentRenderer::Impl` (`meshes` cache) | `ReleaseMesh`, shutdown |
| GPU textures | `DiligentRenderer::Impl` (texture cache) | `ReleaseTexture`, LRU eviction, shutdown |
| material bindings | `DiligentRenderer::Impl` (LRU) | eviction, `ClearMaterialCache`, shutdown |
| CPU models | `EditorPanels::ModelCache` | editor lifetime |
| debug-layer messages | process-wide ring buffer in `DiligentRenderer.cpp` | drained by the editor each frame |

## Build Targets

| Target | Type | Platforms | Notes |
| --- | --- | --- | --- |
| `eg_engine_core` | static lib | Windows, Linux | the platform-free engine |
| `eg_renderer_interface` | interface | Windows, Linux | renderer interface headers |
| `eg_diligent_renderer` | static lib | Windows | Diligent backend |
| `eg_editor_panels` | static lib | Windows today (all platforms in B1) | editor UI |
| `eg_engine_editor` | executable | Windows today | the editor |
| `eg_engine_smoke_tests` | test exe | Windows, Linux | scene/project/viewport |
| `eg_engine_event_tests` | test exe | Windows, Linux | event system |
| `eg_engine_angle_tests` | test exe | Windows, Linux | angle math |
| `eg_engine_math_safety_tests` | test exe | Windows, Linux (+UBSan) | math safety |
| `eg_engine_collision_tests` | test exe | Windows, Linux | collision |
| `eg_engine_material_property_tests` | test exe | Windows, Linux (+UBSan) | material registry |
| `eg_engine_renderer_guard_tests` | test exe | Windows | backend name guard |
| `eg_platform` | static lib | **planned** (B2) | GLFW platform layer |
| `eg_render_common` | static lib | **planned** (C2) | backend-independent render logic |
| `eg_renderer_bgfx` | static lib | **planned** (D1) | bgfx backend |

## Platform Matrix

| OS | Window backend | Graphics API | Editor | Engine tests |
| --- | --- | --- | --- | --- |
| Windows 10/11 | Win32 | Diligent D3D11 | ✅ | ✅ |
| Windows 10/11 | Win32 | Diligent D3D12 | 🟡 builds in CI, full manual pass pending | ✅ |
| Windows 10/11 | Win32 | bgfx D3D11 | ❌ planned (D) | - |
| Windows 10/11 | Win32 | bgfx Vulkan | ❌ planned (F1) | - |
| Ubuntu 24.04 | none | none | ❌ | ✅ (core tests in CI) |
| Ubuntu 24.04 X11 | GLFW | bgfx Vulkan | 🟡 planned (B, D) | - |
| Ubuntu 24.04 | GLFW | bgfx OpenGL | 🟡 planned (F2) | - |

## Frame-Time Budgets

Targets (owner's reference machine, 1080p). Reference scenes: S1 empty + grid,
S2 100 cubes + one shadowed directional light, S3 500 objects + 8 shadowed
lights, S4 heavy FBX with transparency/clear coat/parallax/triplanar, S5 S4
with the model import preview open.

| Metric | Target | Last measured |
| --- | --- | --- |
| p50 frame time | ≤ Diligent baseline | not measured |
| p95 frame time | ≤ baseline x 1.10 | not measured |
| p99 frame time | ≤ 16.6 ms | not measured |
| max frame after the first 60 | ≤ 33 ms | not measured |
| frames > 2x median after warm-up | 0 | not measured |
| first-use material/texture hitch | ≤ 50 ms, off-screen | not measured |
| hot-path allocations per frame | 0 after warm-up | not measured |

The baseline is produced by the owner with `--bench` on the reference machine
(A2); the agent never invents numbers.

## Decisions Log

| # | Decision | Reason | Step |
| --- | --- | --- | --- |
| 1 | CI triggers use `feat/**` and `chore/**` instead of per-branch names | every step branch runs CI without editing the workflow | A1 |
| 2 | `structure-check` runs as its own job in both workflows | this document must match on every platform | A1 |
| 3 | `concurrency` with `cancel-in-progress` per ref | stale runs never pile up | A1 |
| 4 | ccache/sccache deferred | measure the bgfx build time in A3/D1 first | A1 |
| 5 | X11 forced on Linux first (XWayland) | native Wayland needs `wl_egl_window`; separate later stage | planned B2 |
| 6 | bgfx runs single-threaded (`renderFrame()` before `init`) | the editor owns one render thread; simpler lifetime | planned D2 |
| 7 | No new third-party GitHub action in A1 | keep the action pinning surface small | A1 |
| 8 | Nothing merges into `main` until the renderer swap is complete (owner, 2026-12-20) | the owner wants one final merge when Diligent is gone; branches stack instead | A2 |
| 9 | Bench measurement JSON: `scene`, `backend`, `vsync`, `frames`, `warmupFrames`, `frameTimeMs{p50,p95,p99,max}`, `framesOverDoubleMedian`, `drawCalls` | one schema shared by `--bench` and `bench_compare.py` | A2 |

## Step Log

| Step | Branch | Commit | Date | CI |
| --- | --- | --- | --- | --- |
| A1 | `chore/app-structure` | 2b10950 | 2026-12-20 | green: Linux Release/Debug/UBSan + structure check (run 50664172737), Windows Release/Debug + structure check (run 50664172727) |
| A2 | `feat/bgfx` | in progress | 2026-12-20 | - |

A step's row is completed with its final hash and gate result by the next
step's commit (or an amend while the step is still unmerged).
