#pragma once

#include <eg/engine/MouseCode.hpp>

namespace eg {

// Everything the editor knows when it decides what to do with the system
// cursor for one frame.
struct CursorLockInputs {
    CursorMode requested = CursorMode::Normal;
    bool playing = false;
    bool paused = false;
    bool windowFocused = true;
    bool altHeld = false;
    bool blockedByUi = false;   // popup open, text input wanted, modal dialog
    bool cameraFlying = false;  // the editor camera owns the mouse (right drag)
};

struct CursorLockDecision {
    CursorMode effective = CursorMode::Normal; // what Win32 must apply
    bool lockedByGame = false;  // goes into MouseSnapshot::locked
    bool discardNextDelta = false; // effective changed since the previous decision
};

// Pure policy: the game may only lock the cursor while Play runs, focused and
// unobstructed; Alt and the UI always win. A flying camera locks the cursor
// too (in any mode, it is the editor's own capture), but not on the game's
// behalf. discardNextDelta drops the jump the cursor makes when the mode
// changes.
CursorLockDecision ResolveCursorLock(const CursorLockInputs& inputs,
                                     CursorMode previousEffective);

} // namespace eg
