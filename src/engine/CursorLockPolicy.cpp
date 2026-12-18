#include <eg/engine/CursorLockPolicy.hpp>

namespace eg {

CursorLockDecision ResolveCursorLock(const CursorLockInputs& inputs,
                                     const CursorMode previousEffective)
{
    CursorLockDecision decision;
    const bool gameMayControl = inputs.playing && !inputs.paused &&
        inputs.windowFocused && !inputs.altHeld && !inputs.blockedByUi;
    if (!gameMayControl) {
        // Stop, Pause, focus loss, Alt and the UI always release.
        decision.effective = CursorMode::Normal;
    } else if (inputs.cameraFlying) {
        // The editor camera keeps the cursor captured, but not for the game.
        decision.effective = CursorMode::Locked;
    } else {
        decision.effective = inputs.requested;
        decision.lockedByGame = decision.effective == CursorMode::Locked;
    }
    decision.discardNextDelta = decision.effective != previousEffective;
    return decision;
}

} // namespace eg
