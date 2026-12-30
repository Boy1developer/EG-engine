# Design note: DirectXMath scalar path (`_XM_NO_INTRINSICS_`)

Status: proposal, not scheduled. Written during the robustness pass (Step 21)
to record the trade-offs before anyone starts.

## Problem

CMake defines `_XM_NO_INTRINSICS_` on the `DirectXMath` target
(INTERFACE, so every consumer gets the scalar fallback), and a smoke test
enforces the define (`#error "The portable build must define
_XM_NO_INTRINSICS_ for DirectXMath"` in `tests/SceneSmokeTests.cpp`).

Project history says SSE-intrinsic builds once produced wrong matrices
under GCC; the finding was never reproduced in-tree, and the scalar path
has been carried ever since. The cost is real but modest: frame-math in
`DiligentRenderer.cpp` and `SceneViewportRenderer.cpp` (view/projection,
inverses, shadow normal matrix) runs scalar on all platforms. The bigger
risk of flipping blindly is silent numeric divergence: event math and
replays must not change results between builds, so "probably fixed
upstream" is not good enough.

## Options

A. **Stay scalar (status quo).** Portable and correct; small perf cost at
   current scene scales. The define also protects against any future
   compiler quirk automatically.

B. **SSE on MSVC only, scalar on GCC.** Two numeric behaviors in the
   wild; event outcomes could differ by platform in edge cases. Only
   acceptable if the corpus test below proves bitwise-identical results.

C. **SSE everywhere, after reproduction.** Fastest everywhere, but gated
   on the repro passing under both GCC and MSVC with the currently pinned
   DirectXMath.

D. **Replace DirectXMath with the engine's own math.** The engine already
   has `Vec3`/`Mat3` and most editor math avoids DirectXMath; the
   remaining uses are camera matrices, inverses and transform helpers in
   the renderer and viewport. Dropping the dependency is a larger
   migration than flipping a define and removes the question permanently,
   at the cost of re-implementing matrix inverse etc. correctly.

## Migration

Reproduce first; flip second. Concretely:

1. Minimal repro (half-day spike, separate commit if it becomes a test):
   compute a fixed corpus through DirectXMath - `XMMatrixRotationRollPitchYaw`
   (including 90-degree multiples and gimbal cases),
   `XMMatrixLookAtLH`/`PerspectiveFovLH`, `XMMatrixInverse`,
   `XMVector3TransformCoord` - under GCC scalar, GCC SSE, MSVC SSE.
   Compare bitwise, then within a tight tolerance, and record which
   (compiler, flags, DirectXMath version) combinations agree.
2. If GCC SSE matches: remove the INTERFACE define, update the smoke-test
   expectation, and commit the corpus as a real test in
   `eg_engine_math_safety_tests` so the flip is guarded forever.
3. If GCC SSE disagrees: stay scalar (option A) and keep the corpus test
   documenting the divergence; revisit on the next DirectXMath bump.
   Option B only if MSVC-vs-scalar agrees bitwise and the team accepts
   the split.

Any flip ships through the full CI matrix (both compilers, Debug and
Release, on Linux and Windows) before it counts as done - that is the
regression net for exactly this class of bug.

## Tests

- The corpus repro above, committed as a math-safety test that runs under
  whichever path is active and asserts the recorded reference values.
- Determinism spot-check: a scripted event scene (fixed-step Play) whose
  object transforms are hashed per tick; scalar and SSE builds must
  produce identical hashes.

## Recommendation

Reproduce before changing anything. The define is one line, but the
evidence for flipping it does not exist yet, and numeric divergence
between platforms is exactly the kind of bug that surfaces as "events
behave differently on my machine". If the repro clears GCC SSE, flip
everywhere (option C) behind the corpus test. Until then, option A
stands: correctness and determinism beat a modest amount of scalar
matrix math.
