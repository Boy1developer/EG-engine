#include <eg/engine/EventDropMath.hpp>

#include <algorithm>
#include <cmath>

namespace eg {

namespace {

bool IsVisible(const std::vector<bool>* hidden, const std::size_t index)
{
    return hidden == nullptr || index >= hidden->size() || !(*hidden)[index];
}

std::size_t PreviousVisible(const std::vector<bool>* hidden, const std::size_t index)
{
    std::size_t previous = index;
    while (previous > 0) {
        --previous;
        if (IsVisible(hidden, previous))
            return previous;
    }
    return EventSheet::npos;
}

std::size_t NextVisible(const EventSheet& sheet, const std::vector<bool>* hidden,
                        const std::size_t index)
{
    for (std::size_t next = index + 1; next < sheet.events.size(); ++next) {
        if (IsVisible(hidden, next))
            return next;
    }
    return EventSheet::npos;
}

} // namespace

EventDropTarget ComputeEventDropTarget(const EventSheet& sheet, const EventDropInput& input)
{
    EventDropTarget target;
    const std::size_t sourceIndex = sheet.IndexOf(input.sourceId);
    if (sourceIndex == EventSheet::npos) {
        target.reason = "The dragged event no longer exists.";
        return target;
    }
    const std::size_t sourceEnd = sheet.SubtreeEnd(sourceIndex);
    const std::size_t sourceSize = sourceEnd - sourceIndex;

    // The gap between the visible events A (above) and B (below).
    std::size_t previous = EventSheet::npos;
    std::size_t next = EventSheet::npos;
    if (input.hoveredIndex == EventSheet::npos) {
        previous = PreviousVisible(input.hidden, sheet.events.size());
    } else if (input.hoveredIndex >= sheet.events.size()) {
        target.reason = "The pointer is not over an event.";
        return target;
    } else if (input.verticalFraction < 0.5F) {
        next = input.hoveredIndex;
        previous = PreviousVisible(input.hidden, input.hoveredIndex);
    } else {
        previous = input.hoveredIndex;
        next = NextVisible(sheet, input.hidden, input.hoveredIndex);
    }
    target.insertIndex = next != EventSheet::npos ? next : sheet.events.size();

    // Allowed depth range for the dropped event's root.
    int minimum = 0;
    int maximum = 0;
    if (previous == EventSheet::npos) {
        // The very top of the table only takes a top-level event.
        minimum = 0;
        maximum = 0;
    } else {
        maximum = static_cast<int>(sheet.events[previous].depth) + 1;
        if (next != EventSheet::npos)
            minimum = (std::max)(0, static_cast<int>(sheet.events[next].depth) - 1);
    }
    maximum = (std::min)(maximum, static_cast<int>(EventSheet::MaxEventDepth));
    minimum = (std::min)(minimum, maximum);
    int depth = static_cast<int>(std::lround(input.horizontalDepth));
    depth = std::clamp(depth, minimum, maximum);

    // Only the gaps strictly inside the dragged subtree are its own insides.
    // The boundary gaps (insertIndex == sourceIndex, right before the root,
    // and == sourceEnd, right after the subtree) are in-place drops: they
    // keep the position and only change the depth (MoveSubtree agrees).
    if (input.copy) {
        if (sheet.events.size() + sourceSize > EventSheet::MaxEvents) {
            target.reason = "The sheet is full.";
            return target;
        }
    } else if (target.insertIndex > sourceIndex && target.insertIndex < sourceEnd) {
        target.reason = "An event cannot be dropped inside itself.";
        return target;
    }

    std::uint8_t relativeDeepest = 0;
    for (std::size_t index = sourceIndex; index < sourceEnd; ++index) {
        relativeDeepest = (std::max)(relativeDeepest, static_cast<std::uint8_t>(
            sheet.events[index].depth - sheet.events[sourceIndex].depth));
    }
    if (depth + relativeDeepest > EventSheet::MaxEventDepth) {
        target.reason = "The event is too deep for that position.";
        return target;
    }
    target.valid = true;
    target.depth = static_cast<std::uint8_t>(depth);
    return target;
}

} // namespace eg
