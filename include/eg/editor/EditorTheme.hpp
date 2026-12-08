#pragma once

namespace eg::editor {

// Dark editor style and docking configuration. `scale` is the monitor DPI scale.
// Call once, after ImGui::CreateContext.
void ApplyEditorStyle(float scale);

} // namespace eg::editor
