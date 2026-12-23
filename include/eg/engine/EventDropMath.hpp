#pragma once

#include <eg/engine/EventSheet.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace eg {

// One frame of an event drag. The panel finds the hovered event with its
// cached offsets and passes the pointer position; everything here is pure
// math, tested without ImGui.
struct EventDropInput {
    std::uint64_t sourceId = 0; // the dragged event (its subtree moves)
    bool copy = false;         // Ctrl+drag
    // Event under the pointer, or EventSheet::npos for the empty area below
    // the last event.
    std::size_t hoveredIndex = EventSheet::npos;
    // 0 = top edge of the hovered event, 1 = bottom edge. The gap is before
    // the hovered event in the top half and after it in the bottom half.
    float verticalFraction = 0.5F;
    // Pointer x in indentation levels, measured from the left edge of the
    // table (0 = top level).
    float horizontalDepth = 0.0F;
    // Per-event visibility (collapsed subtrees are hidden), sized like the
    // sheet. Empty means every event is visible.
    const std::vector<bool>* hidden = nullptr;
};

struct EventDropTarget {
    bool valid = false;
    std::size_t insertIndex = 0; // raw index in EventSheet::events
    std::uint8_t depth = 0;
    std::string reason; // why it is invalid (English, shown as a tooltip)
};

// The gap between two visible events (or the top/bottom of the table) accepts
// a drop whose depth is between the one after the previous event and one
// level above the next event; the horizontal pointer position picks the
// depth inside that range. A drop never lands inside the dragged subtree.
EventDropTarget ComputeEventDropTarget(const EventSheet& sheet, const EventDropInput& input);

} // namespace eg
