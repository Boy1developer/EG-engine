#pragma once

#include <imgui.h>

namespace eg::editor {

// Small vector icons for event rows and the picker, drawn with ImDrawList
// (no image assets), scaled from a 16 px logical grid.
enum class EventIcon {
    Keyboard,
    Mouse,
    Position,
    Cube3D,
    BoundingBox,
    Width,
    Height,
    Scale,
    Distance,
    Rotation,
    Opacity,
    Collision,
    Object,
    Function,
    Constant,
    Clock,
    Count,
};

void DrawEventIcon(ImDrawList* drawList, EventIcon icon, ImVec2 topLeft, float size, ImU32 color);

} // namespace eg::editor
