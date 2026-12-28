#include <eg/engine/EventSheet.hpp>

#include <eg/engine/MaterialProperties.hpp>

#include <algorithm>
#include <array>
#include <iterator>
#include <unordered_set>
#include <utility>

namespace eg {

namespace {

template <typename Row>
Row* FindRow(std::vector<Row>& rows, const std::uint64_t id)
{
    const auto found = std::find_if(rows.begin(), rows.end(),
                                    [id](const Row& row) { return row.id == id; });
    return found == rows.end() ? nullptr : &*found;
}

template <typename Row>
bool RemoveRow(std::vector<Row>& rows, const std::uint64_t id)
{
    const auto found = std::find_if(rows.begin(), rows.end(),
                                    [id](const Row& row) { return row.id == id; });
    if (found == rows.end())
        return false;
    rows.erase(found);
    return true;
}

template <typename Row>
bool MoveRow(std::vector<Row>& rows, const std::uint64_t id, const int delta)
{
    const auto found = std::find_if(rows.begin(), rows.end(),
                                    [id](const Row& row) { return row.id == id; });
    if (found == rows.end() || delta == 0)
        return false;
    const auto index = std::distance(rows.begin(), found);
    const auto target = index + delta;
    if (target < 0 || target >= static_cast<std::ptrdiff_t>(rows.size()))
        return false;
    if (delta > 0) {
        std::rotate(rows.begin() + index, rows.begin() + index + 1, rows.begin() + target + 1);
    } else {
        std::rotate(rows.begin() + target, rows.begin() + index, rows.begin() + index + 1);
    }
    return true;
}

template <typename Row>
Row* DuplicateRow(std::vector<Row>& rows, const std::uint64_t id, EventSheet& sheet)
{
    const auto found = std::find_if(rows.begin(), rows.end(),
                                    [id](const Row& row) { return row.id == id; });
    if (found == rows.end())
        return nullptr;
    Row copy = *found;
    copy.id = sheet.AllocateId();
    const auto inserted = rows.insert(found + 1, std::move(copy));
    return &*inserted;
}

} // namespace

Event* EventSheet::FindEvent(const std::uint64_t id)
{
    const std::size_t index = IndexOf(id);
    return index == npos ? nullptr : &events[index];
}

const Event* EventSheet::FindEvent(const std::uint64_t id) const
{
    const std::size_t index = IndexOf(id);
    return index == npos ? nullptr : &events[index];
}

std::size_t EventSheet::IndexOf(const std::uint64_t eventId) const
{
    for (std::size_t index = 0; index < events.size(); ++index) {
        if (events[index].id == eventId)
            return index;
    }
    return npos;
}

std::size_t EventSheet::SubtreeEnd(const std::size_t index) const
{
    if (index >= events.size())
        return events.size();
    const std::uint8_t depth = events[index].depth;
    std::size_t end = index + 1;
    while (end < events.size() && events[end].depth > depth)
        ++end;
    return end;
}

std::size_t EventSheet::ParentIndex(const std::size_t index) const
{
    if (index >= events.size() || events[index].depth == 0)
        return npos;
    const std::uint8_t depth = events[index].depth;
    std::size_t parent = index;
    while (parent > 0) {
        --parent;
        // A valid sheet never skips a level, so the first shallower event
        // found walking back is exactly one level shallower: the parent.
        if (events[parent].depth < depth)
            return parent;
    }
    return npos;
}

std::size_t EventSheet::ChildCount(const std::size_t index) const
{
    if (index >= events.size())
        return 0;
    const std::size_t end = SubtreeEnd(index);
    std::size_t count = 0;
    for (std::size_t child = index + 1; child < end; child = SubtreeEnd(child))
        ++count;
    return count;
}

std::size_t EventSheet::SubtreeSize(const std::uint64_t eventId) const
{
    const std::size_t index = IndexOf(eventId);
    return index == npos ? 0 : SubtreeEnd(index) - index;
}

Event* EventSheet::AddEvent()
{
    if (events.size() >= MaxEvents)
        return nullptr;
    Event event;
    event.id = AllocateId();
    events.push_back(std::move(event));
    return &events.back();
}

Event* EventSheet::InsertEventAfter(const std::uint64_t eventId)
{
    if (events.size() >= MaxEvents)
        return nullptr;
    const std::size_t index = IndexOf(eventId);
    if (index == npos)
        return nullptr;
    Event event;
    event.id = AllocateId();
    event.depth = events[index].depth;
    const std::size_t insert = SubtreeEnd(index);
    events.insert(events.begin() + static_cast<std::ptrdiff_t>(insert), std::move(event));
    return &events[insert];
}

Event* EventSheet::AddChildEvent(const std::uint64_t parentId)
{
    if (events.size() >= MaxEvents)
        return nullptr;
    const std::size_t parent = IndexOf(parentId);
    if (parent == npos || events[parent].depth >= MaxEventDepth)
        return nullptr;
    Event event;
    event.id = AllocateId();
    event.depth = static_cast<std::uint8_t>(events[parent].depth + 1);
    const std::size_t insert = SubtreeEnd(parent);
    events.insert(events.begin() + static_cast<std::ptrdiff_t>(insert), std::move(event));
    return &events[insert];
}

bool EventSheet::RemoveEvent(const std::uint64_t id)
{
    const std::size_t index = IndexOf(id);
    if (index == npos)
        return false;
    const std::size_t end = SubtreeEnd(index);
    events.erase(events.begin() + static_cast<std::ptrdiff_t>(index),
                 events.begin() + static_cast<std::ptrdiff_t>(end));
    return true;
}

bool EventSheet::MoveEvent(const std::uint64_t id, const int delta)
{
    const std::size_t index = IndexOf(id);
    if (index == npos || delta == 0)
        return false;
    const std::uint8_t depth = events[index].depth;
    if (delta < 0) {
        // Previous sibling: the nearest preceding event at the same depth.
        std::size_t previous = index;
        bool found = false;
        while (previous > 0) {
            --previous;
            if (events[previous].depth == depth) {
                found = true;
                break;
            }
            if (events[previous].depth < depth)
                break;
        }
        if (!found)
            return false;
        const std::size_t end = SubtreeEnd(index);
        std::rotate(events.begin() + static_cast<std::ptrdiff_t>(previous),
                    events.begin() + static_cast<std::ptrdiff_t>(index),
                    events.begin() + static_cast<std::ptrdiff_t>(end));
        return true;
    }
    const std::size_t next = SubtreeEnd(index);
    if (next >= events.size() || events[next].depth != depth)
        return false;
    const std::size_t end = SubtreeEnd(next);
    std::rotate(events.begin() + static_cast<std::ptrdiff_t>(index),
                events.begin() + static_cast<std::ptrdiff_t>(next),
                events.begin() + static_cast<std::ptrdiff_t>(end));
    return true;
}

Event* EventSheet::DuplicateEvent(const std::uint64_t id)
{
    const std::size_t index = IndexOf(id);
    if (index == npos)
        return nullptr;
    const std::size_t end = SubtreeEnd(index);
    const std::size_t count = end - index;
    if (events.size() + count > MaxEvents)
        return nullptr;
    std::vector<Event> copies(events.begin() + static_cast<std::ptrdiff_t>(index),
                             events.begin() + static_cast<std::ptrdiff_t>(end));
    for (Event& copy : copies) {
        copy.id = AllocateId();
        for (Condition& condition : copy.conditions)
            condition.id = AllocateId();
        for (Action& action : copy.actions)
            action.id = AllocateId();
    }
    events.insert(events.begin() + static_cast<std::ptrdiff_t>(end),
                  std::make_move_iterator(copies.begin()),
                  std::make_move_iterator(copies.end()));
    return &events[end];
}

bool EventSheet::Indent(const std::uint64_t id)
{
    const std::size_t index = IndexOf(id);
    if (index == npos)
        return false;
    const std::uint8_t depth = events[index].depth;
    if (depth >= MaxEventDepth)
        return false;
    // Previous sibling (the nearest preceding event at the same depth).
    std::size_t previous = index;
    bool found = false;
    while (previous > 0) {
        --previous;
        if (events[previous].depth == depth) {
            found = true;
            break;
        }
        if (events[previous].depth < depth)
            break;
    }
    if (!found)
        return false;
    // The event already sits right after the previous sibling's subtree, so
    // becoming its last child is just one more level of depth.
    const std::size_t end = SubtreeEnd(index);
    std::uint8_t deepest = 0;
    for (std::size_t row = index; row < end; ++row)
        deepest = (std::max)(deepest, events[row].depth);
    if (deepest + 1 > MaxEventDepth)
        return false;
    for (std::size_t row = index; row < end; ++row)
        ++events[row].depth;
    return true;
}

bool EventSheet::Outdent(const std::uint64_t id)
{
    const std::size_t index = IndexOf(id);
    if (index == npos)
        return false;
    const std::uint8_t depth = events[index].depth;
    if (depth == 0 || ParentIndex(index) == npos)
        return false;
    const std::size_t end = SubtreeEnd(index);
    // Only the last child: it already ends its parent's subtree, so it can
    // simply become a sibling without adopting later siblings.
    if (end < events.size() && events[end].depth >= depth)
        return false;
    for (std::size_t row = index; row < end; ++row)
        --events[row].depth;
    return true;
}

std::size_t EventSheet::MoveSubtree(const std::uint64_t id, const std::size_t insertIndex,
                                    const std::uint8_t newDepth)
{
    const std::size_t index = IndexOf(id);
    if (index == npos)
        return npos;
    const std::size_t end = SubtreeEnd(index);
    const std::size_t count = end - index;
    // The boundary gaps are in-place moves: insertIndex == index reinserts
    // at the root's own slot (only the depth changes), == end right after.
    if (insertIndex > events.size() ||
        (insertIndex > index && insertIndex < end))
        return npos; // out of bounds or inside the moved range
    if (newDepth > MaxEventDepth)
        return npos;
    const std::uint8_t rootDepth = events[index].depth;
    std::uint8_t relativeDeepest = 0;
    for (std::size_t row = index; row < end; ++row)
        relativeDeepest = (std::max)(relativeDeepest,
            static_cast<std::uint8_t>(events[row].depth - rootDepth));
    if (newDepth + relativeDeepest > MaxEventDepth)
        return npos;
    const std::size_t target = insertIndex > index ? insertIndex - count : insertIndex;
    const auto originalIndex = [index, count](const std::size_t position) {
        return position < index ? position : position + count;
    };
    int previousDepth = -1;
    if (target > 0)
        previousDepth = events[originalIndex(target - 1)].depth;
    int nextDepth = 0;
    if (target < events.size() - count)
        nextDepth = events[originalIndex(target)].depth;
    if (static_cast<int>(newDepth) > previousDepth + 1)
        return npos;
    if (static_cast<int>(newDepth) < nextDepth - 1)
        return npos;
    if (static_cast<int>(newDepth + relativeDeepest) + 1 < nextDepth)
        return npos;
    std::vector<Event> moved(events.begin() + static_cast<std::ptrdiff_t>(index),
                             events.begin() + static_cast<std::ptrdiff_t>(end));
    events.erase(events.begin() + static_cast<std::ptrdiff_t>(index),
                 events.begin() + static_cast<std::ptrdiff_t>(end));
    for (Event& event : moved) {
        event.depth = static_cast<std::uint8_t>(
            newDepth + (event.depth - rootDepth));
    }
    events.insert(events.begin() + static_cast<std::ptrdiff_t>(target),
                  std::make_move_iterator(moved.begin()),
                  std::make_move_iterator(moved.end()));
    return target;
}

std::vector<Event> EventSheet::CopySubtree(const std::uint64_t id) const
{
    const std::size_t index = IndexOf(id);
    if (index == npos)
        return {};
    const std::size_t end = SubtreeEnd(index);
    std::vector<Event> subtree(events.begin() + static_cast<std::ptrdiff_t>(index),
                               events.begin() + static_cast<std::ptrdiff_t>(end));
    const std::uint8_t rootDepth = subtree.front().depth;
    for (Event& event : subtree)
        event.depth = static_cast<std::uint8_t>(event.depth - rootDepth);
    return subtree;
}

Event* EventSheet::InsertSubtree(const std::size_t insertIndex, const std::uint8_t depth,
                                 std::vector<Event> subtree)
{
    if (subtree.empty() || insertIndex > events.size() || depth > MaxEventDepth)
        return nullptr;
    if (subtree.front().depth != 0)
        return nullptr; // depths must be relative to the root
    std::uint8_t relativeDeepest = 0;
    for (const Event& event : subtree)
        relativeDeepest = (std::max)(relativeDeepest, event.depth);
    if (depth + relativeDeepest > MaxEventDepth)
        return nullptr;
    if (events.size() + subtree.size() > MaxEvents)
        return nullptr;
    if ((insertIndex == 0 && depth != 0) ||
        (insertIndex > 0 &&
         static_cast<int>(depth) > events[insertIndex - 1].depth + 1))
        return nullptr;
    if (insertIndex < events.size() &&
        static_cast<int>(depth + relativeDeepest) + 1 < events[insertIndex].depth)
        return nullptr;
    for (Event& event : subtree) {
        event.depth = static_cast<std::uint8_t>(depth + event.depth);
        event.id = AllocateId();
        for (Condition& condition : event.conditions)
            condition.id = AllocateId();
        for (Action& action : event.actions)
            action.id = AllocateId();
    }
    events.insert(events.begin() + static_cast<std::ptrdiff_t>(insertIndex),
                  std::make_move_iterator(subtree.begin()),
                  std::make_move_iterator(subtree.end()));
    return &events[insertIndex];
}

bool IsConditionContainer(const ConditionKind kind)
{
    return kind == ConditionKind::And || kind == ConditionKind::Or ||
        kind == ConditionKind::Not;
}

std::size_t EventSheet::ConditionSubtreeEnd(const std::vector<Condition>& conditions,
                                            const std::size_t index)
{
    if (index >= conditions.size())
        return conditions.size();
    const std::uint8_t depth = conditions[index].depth;
    std::size_t end = index + 1;
    while (end < conditions.size() && conditions[end].depth > depth)
        ++end;
    return end;
}

Condition* EventSheet::AddCondition(const std::uint64_t eventId)
{
    Event* event = FindEvent(eventId);
    if (event == nullptr || event->conditions.size() >= MaxConditionsPerEvent)
        return nullptr;
    Condition condition;
    condition.id = AllocateId();
    event->conditions.push_back(std::move(condition));
    return &event->conditions.back();
}

Condition* EventSheet::AddChildCondition(const std::uint64_t eventId,
                                         const std::uint64_t parentConditionId)
{
    Event* event = FindEvent(eventId);
    if (event == nullptr || event->conditions.size() >= MaxConditionsPerEvent)
        return nullptr;
    const std::vector<Condition>& conditions = event->conditions;
    std::size_t parent = npos;
    for (std::size_t index = 0; index < conditions.size(); ++index) {
        if (conditions[index].id == parentConditionId) {
            parent = index;
            break;
        }
    }
    if (parent == npos || !IsConditionContainer(conditions[parent].kind) ||
        conditions[parent].depth >= MaxConditionDepth)
        return nullptr;
    Condition condition;
    condition.id = AllocateId();
    condition.depth = static_cast<std::uint8_t>(conditions[parent].depth + 1);
    const std::size_t insert = ConditionSubtreeEnd(conditions, parent);
    const auto placed = event->conditions.insert(
        event->conditions.begin() + static_cast<std::ptrdiff_t>(insert),
        std::move(condition));
    return &*placed;
}

bool EventSheet::RemoveCondition(const std::uint64_t eventId, const std::uint64_t conditionId)
{
    Event* event = FindEvent(eventId);
    if (event == nullptr)
        return false;
    std::vector<Condition>& conditions = event->conditions;
    for (std::size_t index = 0; index < conditions.size(); ++index) {
        if (conditions[index].id != conditionId)
            continue;
        const std::size_t end = ConditionSubtreeEnd(conditions, index);
        conditions.erase(conditions.begin() + static_cast<std::ptrdiff_t>(index),
                         conditions.begin() + static_cast<std::ptrdiff_t>(end));
        return true;
    }
    return false;
}

bool EventSheet::MoveCondition(const std::uint64_t eventId, const std::uint64_t conditionId,
                               const int delta)
{
    Event* event = FindEvent(eventId);
    if (event == nullptr || delta == 0)
        return false;
    std::vector<Condition>& conditions = event->conditions;
    const auto indexOf = [&conditions, conditionId]() {
        for (std::size_t index = 0; index < conditions.size(); ++index) {
            if (conditions[index].id == conditionId)
                return index;
        }
        return npos;
    };
    // One sibling step at a time; the block (the row and its subtree) moves
    // as one and the depths inside it never change.
    const int steps = delta > 0 ? delta : -delta;
    for (int step = 0; step < steps; ++step) {
        const std::size_t index = indexOf();
        if (index == npos)
            return false;
        const std::uint8_t depth = conditions[index].depth;
        const std::size_t end = ConditionSubtreeEnd(conditions, index);
        if (delta < 0) {
            // Previous sibling: the nearest preceding row at the same depth.
            // A shallower row first means this row is the first child.
            std::size_t previous = index;
            bool found = false;
            while (previous > 0) {
                --previous;
                if (conditions[previous].depth == depth) {
                    found = true;
                    break;
                }
                if (conditions[previous].depth < depth)
                    break;
            }
            if (!found)
                return false;
            std::rotate(conditions.begin() + static_cast<std::ptrdiff_t>(previous),
                        conditions.begin() + static_cast<std::ptrdiff_t>(index),
                        conditions.begin() + static_cast<std::ptrdiff_t>(end));
        } else {
            if (end >= conditions.size() || conditions[end].depth != depth)
                return false;
            const std::size_t nextEnd = ConditionSubtreeEnd(conditions, end);
            std::rotate(conditions.begin() + static_cast<std::ptrdiff_t>(index),
                        conditions.begin() + static_cast<std::ptrdiff_t>(end),
                        conditions.begin() + static_cast<std::ptrdiff_t>(nextEnd));
        }
    }
    return true;
}

Condition* EventSheet::DuplicateCondition(const std::uint64_t eventId,
                                          const std::uint64_t conditionId)
{
    Event* event = FindEvent(eventId);
    if (event == nullptr)
        return nullptr;
    std::vector<Condition>& conditions = event->conditions;
    std::size_t index = npos;
    for (std::size_t row = 0; row < conditions.size(); ++row) {
        if (conditions[row].id == conditionId) {
            index = row;
            break;
        }
    }
    if (index == npos)
        return nullptr;
    const std::size_t end = ConditionSubtreeEnd(conditions, index);
    if (conditions.size() + (end - index) > MaxConditionsPerEvent)
        return nullptr;
    std::vector<Condition> copies(conditions.begin() + static_cast<std::ptrdiff_t>(index),
                                  conditions.begin() + static_cast<std::ptrdiff_t>(end));
    for (Condition& copy : copies)
        copy.id = AllocateId();
    conditions.insert(conditions.begin() + static_cast<std::ptrdiff_t>(end),
                      std::make_move_iterator(copies.begin()),
                      std::make_move_iterator(copies.end()));
    return &conditions[end];
}

Action* EventSheet::AddAction(const std::uint64_t eventId)
{
    Event* event = FindEvent(eventId);
    if (event == nullptr || event->actions.size() >= MaxActionsPerEvent)
        return nullptr;
    Action action;
    action.id = AllocateId();
    event->actions.push_back(std::move(action));
    return &event->actions.back();
}

bool EventSheet::RemoveAction(const std::uint64_t eventId, const std::uint64_t actionId)
{
    Event* event = FindEvent(eventId);
    return event != nullptr && RemoveRow(event->actions, actionId);
}

bool EventSheet::MoveAction(const std::uint64_t eventId, const std::uint64_t actionId,
                            const int delta)
{
    Event* event = FindEvent(eventId);
    return event != nullptr && MoveRow(event->actions, actionId, delta);
}

Action* EventSheet::DuplicateAction(const std::uint64_t eventId, const std::uint64_t actionId)
{
    Event* event = FindEvent(eventId);
    if (event == nullptr || event->actions.size() >= MaxActionsPerEvent)
        return nullptr;
    return DuplicateRow(event->actions, actionId, *this);
}

namespace {

int ConditionModeLimit(const ConditionKind kind)
{
    switch (kind) {
    case ConditionKind::ObjectCollision:
    case ConditionKind::ObjectCollisionStarted:
    case ConditionKind::ObjectCollisionEnded: return 2;
    case ConditionKind::ObjectInside: return 1;
    case ConditionKind::ObjectSurfaceType:
    case ConditionKind::ObjectTransparencyState: return 3;
    case ConditionKind::MaterialChoice: return 3;
    case ConditionKind::MaterialTexture: return 1;
    case ConditionKind::MouseWheel: return 1;
    case ConditionKind::MouseOverObject: return 1;
    case ConditionKind::LightShadowQuality: return 2;
    default: return 0;
    }
}

} // namespace

bool ValidateEventSheet(const EventSheet& sheet, std::string* error)
{
    const auto fail = [error](std::string message) {
        if (error != nullptr)
            *error = std::move(message);
        return false;
    };

    if (sheet.events.size() > EventSheet::MaxEvents)
        return fail("Event sheet has too many events.");

    std::unordered_set<std::uint64_t> ids;
    std::uint64_t largestId = 0;
    std::string idError;
    const auto acceptId = [&ids, &largestId, &idError](const std::uint64_t id,
                                                       const std::string& location) {
        if (id == 0) {
            idError = location + " has a missing row id (0).";
            return false;
        }
        if (!ids.insert(id).second) {
            idError = location + " reuses row id " + std::to_string(id) + ".";
            return false;
        }
        largestId = (std::max)(largestId, id);
        return true;
    };
    const auto validEnum = [](const auto value, const auto count) {
        return static_cast<std::size_t>(value) < static_cast<std::size_t>(count);
    };

    for (std::size_t eventIndex = 0; eventIndex < sheet.events.size(); ++eventIndex) {
        const Event& event = sheet.events[eventIndex];
        const std::string eventName = "Event " + std::to_string(eventIndex + 1) +
            " (id " + std::to_string(event.id) + ")";
        if (event.depth > EventSheet::MaxEventDepth)
            return fail(eventName + " is nested too deeply.");
        if (eventIndex == 0) {
            if (event.depth != 0)
                return fail("The first event must be at the top level (depth 0).");
        } else if (event.depth > sheet.events[eventIndex - 1].depth + 1) {
            return fail(eventName + " skips a nesting level.");
        }
        if (!acceptId(event.id, eventName))
            return fail(idError);
        if (event.conditions.size() > EventSheet::MaxConditionsPerEvent)
            return fail("Event has too many conditions.");
        if (event.actions.size() > EventSheet::MaxActionsPerEvent)
            return fail("Event has too many actions.");
        std::array<ConditionKind, EventSheet::MaxConditionDepth + 1> ancestorKinds{};
        for (std::size_t row = 0; row < event.conditions.size(); ++row) {
            const Condition& condition = event.conditions[row];
            if (!acceptId(condition.id,
                          eventName + " condition " + std::to_string(row + 1)))
                return fail(idError);
            if (!validEnum(condition.kind, ConditionKind::Count) ||
                !validEnum(condition.property, ObjectProperty::Count) ||
                !validEnum(condition.compare, CompareOp::Count) ||
                !validEnum(condition.key, KeyCode::Count) ||
                !validEnum(condition.button, MouseButton::Count))
                return fail("Event sheet condition has an invalid type or value.");
            if ((condition.kind == ConditionKind::MouseButtonJustPressed ||
                 condition.kind == ConditionKind::MouseButtonPressed ||
                 condition.kind == ConditionKind::MouseButtonReleased ||
                 condition.kind == ConditionKind::ObjectClicked ||
                 condition.kind == ConditionKind::ObjectDragging) &&
                condition.button == MouseButton::None)
                return fail("Event sheet mouse button condition needs a button.");
            if (condition.axis > 2)
                return fail("Event sheet condition has an invalid axis.");
            if (condition.depth > EventSheet::MaxConditionDepth)
                return fail(eventName + " condition " + std::to_string(row + 1) +
                            " is nested too deeply.");
            if (row == 0) {
                if (condition.depth != 0)
                    return fail("The first condition of an event must be at the top level "
                                "(depth 0).");
            } else {
                const Condition& previous = event.conditions[row - 1];
                if (condition.depth > previous.depth + 1)
                    return fail(eventName + " condition " + std::to_string(row + 1) +
                                " skips a nesting level.");
                if (condition.depth > previous.depth &&
                    !IsConditionContainer(previous.kind))
                    return fail("Only And, Or and Not conditions may have child conditions.");
            }
            if (IsConditionContainer(condition.kind) && condition.negate)
                return fail("And, Or and Not conditions cannot be negated.");
            if (condition.kind == ConditionKind::CompareStrings &&
                condition.compare != CompareOp::Equal &&
                condition.compare != CompareOp::NotEqual)
                return fail("Event sheet string comparison needs = or !=.");
            if (condition.kind == ConditionKind::TriggerOnceWhileTrue) {
                if (condition.negate)
                    return fail("Trigger once while true cannot be negated.");
                for (std::uint8_t level = 0; level < condition.depth; ++level) {
                    if (ancestorKinds[level] == ConditionKind::Or ||
                        ancestorKinds[level] == ConditionKind::Not)
                        return fail("Trigger once while true cannot be inside Or or Not.");
                }
            }
            ancestorKinds[condition.depth] = condition.kind;
            if (condition.mode > ConditionModeLimit(condition.kind))
                return fail("Event sheet condition has an invalid mode.");
            if (condition.value.size() > EventSheet::MaxExpressionLength)
                return fail("Event sheet expression exceeds the length limit.");
            if (condition.secondValue.size() > EventSheet::MaxExpressionLength)
                return fail("Event sheet second expression exceeds the length limit.");
            const MaterialPropertyInfo* material =
                MaterialPropertyAt(condition.materialProperty);
            switch (condition.kind) {
            case ConditionKind::MaterialNumber:
                if (material == nullptr || material->type != MaterialPropertyType::Number)
                    return fail("Event sheet material condition needs a number property.");
                break;
            case ConditionKind::MaterialColor:
                if (material == nullptr || material->type != MaterialPropertyType::Color)
                    return fail("Event sheet material condition needs a color property.");
                break;
            case ConditionKind::MaterialChoice:
                if (material == nullptr || !MaterialChoiceProperty(*material))
                    return fail("Event sheet material condition needs a choice property.");
                if (!MaterialChoiceModeValid(*material, condition.mode))
                    return fail("Event sheet material condition has an invalid choice value.");
                break;
            case ConditionKind::MaterialTexture:
                if (material == nullptr || material->type != MaterialPropertyType::Texture)
                    return fail("Event sheet material condition needs a texture property.");
                if (!condition.text.empty() &&
                    !IsValidMaterialTexturePath(condition.text))
                    return fail(
                        "Event sheet material texture path must be a project image path.");
                break;
            case ConditionKind::MaterialTweening:
                if (condition.materialProperty != 0 && material == nullptr)
                    return fail(
                        "Event sheet material condition references an unknown property.");
                break;
            default: break;
            }
            if (condition.text.size() > EventSheet::MaxMaterialTextLength)
                return fail("Event sheet material text exceeds the length limit.");
        }
        for (std::size_t row = 0; row < event.actions.size(); ++row) {
            const Action& action = event.actions[row];
            if (!acceptId(action.id, eventName + " action " + std::to_string(row + 1)))
                return fail(idError);
            if (!validEnum(action.kind, ActionKind::Count) ||
                !validEnum(action.property, ObjectProperty::Count) ||
                !validEnum(action.modify, ModifyOp::Count))
                return fail("Event sheet action has an invalid type or value.");
            if (action.localAxis > 2)
                return fail("Event sheet action has an invalid axis.");
            if (action.args.size() > EventSheet::MaxArgsPerAction)
                return fail("Event sheet action has too many arguments.");
            for (const std::string& argument : action.args) {
                if (argument.size() > EventSheet::MaxExpressionLength)
                    return fail("Event sheet expression exceeds the length limit.");
            }
            const MaterialPropertyInfo* material =
                MaterialPropertyAt(action.materialProperty);
            switch (action.kind) {
            case ActionKind::SetMaterialNumber:
                if (material == nullptr || material->type != MaterialPropertyType::Number)
                    return fail("Event sheet material action needs a number property.");
                break;
            case ActionKind::SetMaterialColor:
                if (material == nullptr || material->type != MaterialPropertyType::Color)
                    return fail("Event sheet material action needs a color property.");
                break;
            case ActionKind::SetMaterialChoice:
                if (material == nullptr || !MaterialChoiceProperty(*material))
                    return fail("Event sheet material action needs a choice property.");
                if (!MaterialChoiceModeValid(*material, action.mode))
                    return fail("Event sheet material action has an invalid choice value.");
                break;
            case ActionKind::SetMaterialTexture:
                if (material == nullptr || material->type != MaterialPropertyType::Texture)
                    return fail("Event sheet material action needs a texture property.");
                if (!action.text.empty() && !IsValidMaterialTexturePath(action.text))
                    return fail(
                        "Event sheet material texture path must be a project image path.");
                break;
            case ActionKind::TweenMaterialNumber:
            case ActionKind::TweenMaterialColor:
                if (material == nullptr ||
                    material->type != (action.kind == ActionKind::TweenMaterialNumber
                                           ? MaterialPropertyType::Number
                                           : MaterialPropertyType::Color))
                    return fail("Event sheet tween needs a matching property.");
                if (action.mode > 3)
                    return fail("Event sheet tween has an invalid easing.");
                break;
            case ActionKind::ResetMaterialProperty:
                if (action.materialProperty != 0 && material == nullptr)
                    return fail("Event sheet material action references an unknown property.");
                break;
            case ActionKind::FadeOpacity:
                if (action.mode > 3)
                    return fail("Event sheet fade has an invalid easing.");
                break;
            case ActionKind::SetCursorMode:
                if (action.mode >= static_cast<std::uint8_t>(CursorMode::Count))
                    return fail("Event sheet cursor action has an invalid mode.");
                break;
            case ActionKind::SetLightEnabled:
            case ActionKind::SetLightShadowsEnabled:
                if (action.mode > 2)
                    return fail("Event sheet light action has an invalid mode.");
                break;
            case ActionKind::SetLightShadowQuality:
                if (action.mode > 2)
                    return fail("Event sheet light action has an invalid shadow quality.");
                break;
            case ActionKind::DeleteObject:
                if (action.mode > 1)
                    return fail("Event sheet delete action has an invalid mode.");
                break;
            case ActionKind::ChangeScene:
                if (action.mode > 1)
                    return fail("Event sheet change scene has an invalid mode.");
                if (action.text.size() > EventSheet::MaxExpressionLength)
                    return fail("Event sheet scene name exceeds the length limit.");
                break;
            case ActionKind::PauseSceneAndStart:
            case ActionKind::PreloadScene:
                // The scene name is a string expression, bounded like the
                // other expressions instead of the shorter material text.
                if (action.text.size() > EventSheet::MaxExpressionLength)
                    return fail("Event sheet scene name exceeds the length limit.");
                break;
            default: break;
            }
            if (action.kind != ActionKind::ChangeScene &&
                action.kind != ActionKind::PauseSceneAndStart &&
                action.kind != ActionKind::PreloadScene &&
                action.text.size() > EventSheet::MaxMaterialTextLength)
                return fail("Event sheet material text exceeds the length limit.");
        }
    }

    if (sheet.nextId == 0 || sheet.nextId <= largestId) {
        return fail("Event sheet id counter (" + std::to_string(sheet.nextId) +
                    ") is not ahead of the largest row id (" + std::to_string(largestId) +
                    ").");
    }
    if (error != nullptr)
        error->clear();
    return true;
}

} // namespace eg
