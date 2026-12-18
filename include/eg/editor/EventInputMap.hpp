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

} // namespace eg::editor
