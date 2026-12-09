#pragma once

namespace eg::editor {

constexpr bool AllowViewportShortcuts(bool viewportHovered, bool textInputActive,
                                     bool itemActive, bool cameraFlying, bool gizmoActive)
{
    return viewportHovered && !textInputActive && !itemActive && !cameraFlying && !gizmoActive;
}

} // namespace eg::editor
