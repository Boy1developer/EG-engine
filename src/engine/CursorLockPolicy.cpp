#include <eg/engine/CursorLockPolicy.hpp>

namespace eg {

CursorLockDecision ResolveCursorLock(const CursorLockInputs& inputs,
                                     const CursorMode previousEffective)
{
    CursorLockDecision decision;
    // Alt, the UI and focus loss always win.
    const bool uiFree = inputs.windowFocused && !inputs.altHeld && !inputs.blockedByUi;
    if (inputs.cameraFlying && uiFree) {
        // The editor camera keeps the cursor captured, but not for the game.
        // It also flies outside Play, so this branch does not need playing.
        decision.effective = CursorMode::Locked;
    } else if (!uiFree || !inputs.playing || inputs.paused) {
        // Stop, Pause, focus loss, Alt and the UI always release.
        decision.effective = CursorMode::Normal;
    } else {
        decision.effective = inputs.requested;
        decision.lockedByGame = decision.effective == CursorMode::Locked;
    }
    decision.discardNextDelta = decision.effective != previousEffective;
    return decision;
}

} // namespace eg
