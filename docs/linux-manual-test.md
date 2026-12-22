# Linux manual test checklist

What CI proves: the Linux editor builds, starts under Xvfb with the Vulkan
renderer and the null renderer, renders scenes and shadows on Mesa lavapipe,
resizes, round-trips render targets, keeps Vulkan validation clean in Debug,
and passes the pixel probes.

What CI cannot prove: anything that needs a real GPU, a real display, real
input or a person looking at the screen. Run this checklist on a Linux
machine (real GPU preferred, Mesa RADV or ANV) and record the result:

| # | Check | Result |
|---|-------|--------|
| 1 | `./EGEngine` starts and shows the editor window | |
| 2 | Orbit (Alt+drag), pan and fly camera (right mouse) feel right | |
| 3 | Gizmos: move/rotate/scale an object and switch tools | |
| 4 | Import an FBX with textures (model import dialog) | |
| 5 | Transparent and cutout materials render correctly | |
| 6 | Two or more shadowed directional lights | |
| 7 | Play mode: event sheet with mouse events, cursor lock and release | |
| 8 | Save a project, close, reopen it (recent projects list) | |
| 9 | Resize and maximize/minimize/restore the window | |
| 10 | 30 minutes of idle use: no crash, no GPU memory growth |
| 11 | 30 minutes of active use: no crash, validation warnings are listed below | |
| 12 | File dialogs: open/save with Arabic characters in the path | |

Record who ran it, on which hardware, and paste any warnings:

```
Hardware:
Driver:
Date:
Run by:
Warnings:
```
