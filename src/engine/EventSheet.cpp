#include <eg/engine/EventSheet.hpp>

#include <eg/engine/MaterialProperties.hpp>

#include <algorithm>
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
        if (!acceptId(event.id, eventName))
            return fail(idError);
        if (event.conditions.size() > EventSheet::MaxConditionsPerEvent)
            return fail("Event has too many conditions.");
        if (event.actions.size() > EventSheet::MaxActionsPerEvent)
            return fail("Event has too many actions.");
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
            if (condition.mode > ConditionModeLimit(condition.kind))
                return fail("Event sheet condition has an invalid mode.");
            if (condition.value.size() > EventSheet::MaxExpressionLength)
                return fail("Event sheet expression exceeds the length limit.");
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
            default: break;
            }
            if (action.text.size() > EventSheet::MaxMaterialTextLength)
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
