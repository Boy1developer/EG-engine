# bgfx feasibility spike (step A3): results

Pinned: bgfx.cmake `bde764cb5c705241fb9cb1bab22cc9e7327e61cb` (v1.178.9699-627).
Probe shaders: `shaders/vs_probe.sc`, `shaders/fs_probe.sc`, `shaders/varying.def.sc`.
The fragment shader has 11 material textures, 8 shadow maps with comparison samplers
(19 textures, like the scene shader) and uses `gl_FrontFacing`.

Environment of the run below: Ubuntu 24.04 container, no GPU, no display.
The `Verified` column says what was actually executed, not what is expected.

| # | Point | Result | Verified |
| --- | --- | --- | --- |
| 1 | Sampler limit | Default `BGFX_CONFIG_MAX_TEXTURE_SAMPLERS` is **16** (`src/config.h`). It is a compile-time option (`-DBGFX_CONFIG_MAX_TEXTURE_SAMPLERS=` through bgfx.cmake). On Vulkan the reported limit is `min(device maxPerStageResources, config value)` (`renderer_vk.cpp`). `shaderc` compiled the 19-texture shader to SPIR-V and GLSL 430 without errors, so the limit is enforced by the runtime, not the compiler. | Constant and code read from the pinned source; compile executed. Whether a raised limit works at run time on D3D11, Vulkan and GL was **not** run. |
| 2 | `gl_FrontFacing` | SPIR-V output contains the `FrontFacing` built-in (1 decoration). GLSL 430 compiled. The shaderc source maps it to `SV_IsFrontFace` for HLSL. | SPIR-V and GLSL executed. **dxbc not verified:** shaderc on Linux reports "HLSL compiler support through D3D4Linux is not compiled in". |
| 3 | Comparison sampler for shadows | `SAMPLER2DSHADOW` and `shadow2D` compiled to SPIR-V and GLSL 430. | Compile only. Behavior on Vulkan and D3D11 **not run** (needs a GPU or lavapipe). |
| 4 | Linux X11/XWayland window with bgfx Vulkan | Not run. | **Not verified** |
| 5 | ImGui and bgfx on one window | Not run. | **Not verified** |

## Gate

The plan stops only if point 1 or 2 is impossible even with the listed workarounds.
Neither is shown to be impossible: point 1 has two workarounds (raise the limit, or
the shadow atlas in D8) and point 2 compiles for SPIR-V and GLSL. The gate is therefore
**conditionally open**, with these items still owed:

* dxbc compile of the probe shaders: run the `bgfx feasibility spike` workflow
  (manual) on `windows-2022`; the `verify_shaders` target builds `vs_dxbc`/`fs_dxbc`.
* Run-time checks for points 1, 3, 4 and 5 need a window and a Vulkan driver.
  They belong on your RX 580 machines (Windows and Linux) and, for Linux CI,
  on Mesa lavapipe under Xvfb. They were not run here.

Until those pass, treat the 16-sampler limit as real and design D8 around the shadow atlas.

## Reproduce

```
cmake -S spikes/bgfx_feasibility -B build-spike -DCMAKE_BUILD_TYPE=Release
cmake --build build-spike --target verify_shaders
```

Needs `libgl-dev` and `libx11-dev` on Linux. Building shaderc is slow
(about 1,000 translation units).
