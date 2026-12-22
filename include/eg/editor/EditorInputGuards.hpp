#pragma once

namespace eg::editor {

constexpr bool AllowViewportShortcuts(bool viewportHovered, bool textInputActive,
                                     bool itemActive, bool cameraFlying, bool gizmoActive)
{
    return viewportHovered && !textInputActive && !itemActive && !cameraFlying && !gizmoActive;
}

// Shortcuts of the event sheet panel (copy/cut/paste/duplicate/delete and the
// selection keys) run only while the panel owns the keyboard and no popup or
// text field is consuming input. readOnly (Play) still allows Copy and
// selection; the panel gates the editing shortcuts on it itself.
constexpr bool AllowEventSheetShortcuts(bool panelFocused, bool textInputActive,
                                        bool popupOpen, bool readOnly)
{
    (void)readOnly;
    return panelFocused && !textInputActive && !popupOpen;
}

} // namespace eg::editor
