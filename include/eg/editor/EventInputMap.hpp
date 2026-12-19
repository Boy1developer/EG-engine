#pragma once

#include <eg/engine/KeyCode.hpp>

#include <imgui.h>

namespace eg::editor {

// Engine key <-> editor key mapping. Every KeyCode except None has exactly
// one ImGuiKey; ToKeyCode returns KeyCode::None for unmapped editor keys.
ImGuiKey ToImGuiKey(KeyCode key);
KeyCode ToKeyCode(ImGuiKey key);

// Current keyboard state for the event runtime. Call once per frame while
// Play is running and the app window is focused; edges are captured here so
// a tap inside one frame is not lost by the fixed-step latch.
InputSnapshot SampleKeyboard();

// What the editor knows about the viewport when it samples the mouse: the
// last drawn rectangle, whether a click may be captured by the events
// (viewport hovered, no popup/gizmo/widget) and the world ray, computed once
// by the viewport renderer.
struct MouseSampleContext {
    float viewportX = 0.0F;
    float viewportY = 0.0F;
    float viewportWidth = 0.0F;
    float viewportHeight = 0.0F;
    bool captureAllowed = false;
    bool rayValid = false;
    // The game has the cursor locked: position is frozen at the lock point,
    // the cursor counts as inside the viewport and the ray comes from its
    // center (a crosshair).
    bool locked = false;
    bool rayFromCenter = false;
    float rayOrigin[3]{};
    float rayDirection[3]{};
};

// Current mouse state for the event runtime. Press edges are only reported
// when captureAllowed; release edges are always reported so a button never
// sticks. Position is in logical pixels with normalized copies; motion and
// wheel are the frame values (the latch delivers them once).
MouseSnapshot SampleMouse(const MouseSampleContext& context);

} // namespace eg::editor
