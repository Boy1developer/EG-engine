#include <eg/engine/EventSheet.hpp>

#include <algorithm>
#include <iterator>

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
    return FindRow(events, id);
}

const Event* EventSheet::FindEvent(const std::uint64_t id) const
{
    const auto found = std::find_if(events.begin(), events.end(),
                                    [id](const Event& event) { return event.id == id; });
    return found == events.end() ? nullptr : &*found;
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
    const auto found = std::find_if(events.begin(), events.end(),
                                    [eventId](const Event& event) { return event.id == eventId; });
    if (found == events.end())
        return nullptr;
    Event event;
    event.id = AllocateId();
    const auto inserted = events.insert(found + 1, std::move(event));
    return &*inserted;
}

bool EventSheet::RemoveEvent(const std::uint64_t id) { return RemoveRow(events, id); }

bool EventSheet::MoveEvent(const std::uint64_t id, const int delta)
{
    return MoveRow(events, id, delta);
}

Event* EventSheet::DuplicateEvent(const std::uint64_t id)
{
    if (events.size() >= MaxEvents)
        return nullptr;
    const auto found = std::find_if(events.begin(), events.end(),
                                    [id](const Event& event) { return event.id == id; });
    if (found == events.end())
        return nullptr;
    Event copy = *found;
    copy.id = AllocateId();
    for (Condition& condition : copy.conditions)
        condition.id = AllocateId();
    for (Action& action : copy.actions)
        action.id = AllocateId();
    const auto inserted = events.insert(found + 1, std::move(copy));
    return &*inserted;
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

bool EventSheet::RemoveCondition(const std::uint64_t eventId, const std::uint64_t conditionId)
{
    Event* event = FindEvent(eventId);
    return event != nullptr && RemoveRow(event->conditions, conditionId);
}

bool EventSheet::MoveCondition(const std::uint64_t eventId, const std::uint64_t conditionId,
                               const int delta)
{
    Event* event = FindEvent(eventId);
    return event != nullptr && MoveRow(event->conditions, conditionId, delta);
}

Condition* EventSheet::DuplicateCondition(const std::uint64_t eventId,
                                          const std::uint64_t conditionId)
{
    Event* event = FindEvent(eventId);
    if (event == nullptr || event->conditions.size() >= MaxConditionsPerEvent)
        return nullptr;
    return DuplicateRow(event->conditions, conditionId, *this);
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

} // namespace eg
