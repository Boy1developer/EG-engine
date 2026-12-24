#include <eg/engine/EventClipboard.hpp>

#include "EventRowJson.hpp"
#include "JsonText.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <type_traits>
#include <unordered_set>
#include <utility>

namespace eg {

namespace {

// The whole clipboard document is bounded: it must stay a cheap parse on a
// user action (never per frame) and cannot smuggle a huge document in.
constexpr std::size_t kMaximumClipboardBytes = 1024U * 1024U;
constexpr double kClipboardVersion = 1.0;

const char* KindName(const EventClipboardKind kind)
{
    switch (kind) {
    case EventClipboardKind::Condition: return "condition";
    case EventClipboardKind::Action: return "action";
    case EventClipboardKind::Event: return "event";
    }
    return "condition";
}

std::optional<EventClipboardKind> KindFromName(const std::string& text)
{
    if (text == "condition") return EventClipboardKind::Condition;
    if (text == "action") return EventClipboardKind::Action;
    if (text == "event") return EventClipboardKind::Event;
    return std::nullopt;
}

bool ValidConditionLengths(const Condition& condition, std::string* error)
{
    if (condition.value.size() > EventSheet::MaxExpressionLength ||
        condition.secondValue.size() > EventSheet::MaxExpressionLength ||
        condition.text.size() > EventSheet::MaxMaterialTextLength) {
        json::SetError(error, "Event clipboard condition exceeds the field length limit.");
        return false;
    }
    return true;
}

bool ValidActionLengths(const Action& action, std::string* error)
{
    if (action.text.size() > EventSheet::MaxMaterialTextLength) {
        json::SetError(error, "Event clipboard action exceeds the field length limit.");
        return false;
    }
    for (const std::string& argument : action.args) {
        if (argument.size() > EventSheet::MaxExpressionLength) {
            json::SetError(error, "Event clipboard expression exceeds the length limit.");
            return false;
        }
    }
    return true;
}

bool ValidEventLengths(const Event& event, std::string* error)
{
    for (const Condition& condition : event.conditions) {
        if (!ValidConditionLengths(condition, error))
            return false;
    }
    for (const Action& action : event.actions) {
        if (!ValidActionLengths(action, error))
            return false;
    }
    return true;
}

} // namespace

std::string SerializeEventClipboard(const EventClipboardPayload& payload)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << "{\"eg\": \"event-clipboard\", \"version\": 1, \"kind\": \""
           << KindName(payload.kind) << "\", \"origin\": ";
    json::WriteEscaped(stream, payload.origin);
    stream << ", \"objects\": {";
    bool first = true;
    for (const auto& [id, name] : payload.objects) {
        if (!first)
            stream.put(',');
        first = false;
        stream << '"' << id << "\": ";
        json::WriteEscaped(stream, name);
    }
    stream << "}, \"rows\": [";
    first = true;
    const auto writeRow = [&stream, &first](const auto& row) {
        if (!first)
            stream.put(',');
        first = false;
        using Row = std::decay_t<decltype(row)>;
        if constexpr (std::is_same_v<Row, Condition>)
            eventjson::WriteCondition(stream, row);
        else if constexpr (std::is_same_v<Row, Action>)
            eventjson::WriteAction(stream, row);
        else
            eventjson::WriteEvent(stream, row);
    };
    switch (payload.kind) {
    case EventClipboardKind::Condition:
        for (const Condition& condition : payload.conditions)
            writeRow(condition);
        break;
    case EventClipboardKind::Action:
        for (const Action& action : payload.actions)
            writeRow(action);
        break;
    case EventClipboardKind::Event:
        for (const Event& event : payload.events)
            writeRow(event);
        break;
    }
    stream << "]}";
    return stream.str();
}

std::optional<EventClipboardPayload> ParseEventClipboard(const std::string_view text,
                                                         std::string* error)
{
    if (text.size() > kMaximumClipboardBytes) {
        json::SetError(error, "Event clipboard text exceeds the 1 MiB limit.");
        return std::nullopt;
    }
    json::JsonValue root;
    std::string parseError;
    if (!json::JsonParser(text).Parse(root, parseError)) {
        json::SetError(error, "Event clipboard is not valid JSON: " + parseError);
        return std::nullopt;
    }
    const auto* object = std::get_if<json::JsonValue::Object>(&root.value);
    if (object == nullptr) {
        json::SetError(error, "Event clipboard root must be an object.");
        return std::nullopt;
    }
    std::string header;
    if (!json::ReadString(*object, "eg", header) || header != "event-clipboard") {
        json::SetError(error, "Clipboard text is not an event clipboard.");
        return std::nullopt;
    }
    const json::JsonValue* versionValue = json::Find(*object, "version");
    const auto* version = versionValue == nullptr ? nullptr
        : std::get_if<double>(&versionValue->value);
    if (version == nullptr || *version != kClipboardVersion) {
        json::SetError(error, "Unsupported event clipboard version.");
        return std::nullopt;
    }
    std::string kindText;
    if (!json::ReadString(*object, "kind", kindText)) {
        json::SetError(error, "Event clipboard has no kind.");
        return std::nullopt;
    }
    const std::optional<EventClipboardKind> kind = KindFromName(kindText);
    if (!kind) {
        json::SetError(error, "Unknown event clipboard kind '" + kindText + "'.");
        return std::nullopt;
    }
    EventClipboardPayload payload;
    payload.kind = *kind;
    if (const json::JsonValue* originValue = json::Find(*object, "origin")) {
        const auto* origin = std::get_if<std::string>(&originValue->value);
        if (origin == nullptr) {
            json::SetError(error, "Event clipboard origin must be a string.");
            return std::nullopt;
        }
        payload.origin = *origin;
    }
    if (const json::JsonValue* objectsValue = json::Find(*object, "objects")) {
        const auto* objects = std::get_if<json::JsonValue::Object>(&objectsValue->value);
        if (objects == nullptr) {
            json::SetError(error, "Event clipboard objects must be an object.");
            return std::nullopt;
        }
        for (const auto& [idText, nameValue] : *objects) {
            std::uint64_t id = 0;
            const auto [end, code] =
                std::from_chars(idText.data(), idText.data() + idText.size(), id);
            const auto* name = std::get_if<std::string>(&nameValue.value);
            if (code != std::errc{} || end != idText.data() + idText.size() || id == 0 ||
                name == nullptr) {
                json::SetError(error, "Event clipboard has an invalid object entry.");
                return std::nullopt;
            }
            payload.objects.emplace(id, *name);
        }
    }
    const json::JsonValue* rowsValue = json::Find(*object, "rows");
    const auto* rows = rowsValue == nullptr ? nullptr
        : std::get_if<json::JsonValue::Array>(&rowsValue->value);
    if (rows == nullptr) {
        json::SetError(error, "Event clipboard is missing its rows array.");
        return std::nullopt;
    }
    if (rows->size() > EventSheet::MaxEvents) {
        json::SetError(error, "Event clipboard has too many rows.");
        return std::nullopt;
    }
    if (rows->empty()) {
        json::SetError(error, "Event clipboard has no rows.");
        return std::nullopt;
    }
    for (const json::JsonValue& row : *rows) {
        switch (payload.kind) {
        case EventClipboardKind::Condition: {
            Condition condition;
            if (!eventjson::ReadCondition(row, condition, error))
                return std::nullopt;
            if (!ValidConditionLengths(condition, error))
                return std::nullopt;
            payload.conditions.push_back(std::move(condition));
            break;
        }
        case EventClipboardKind::Action: {
            Action action;
            if (!eventjson::ReadAction(row, action, error))
                return std::nullopt;
            if (!ValidActionLengths(action, error))
                return std::nullopt;
            payload.actions.push_back(std::move(action));
            break;
        }
        case EventClipboardKind::Event: {
            Event event;
            if (!eventjson::ReadEvent(row, event, error))
                return std::nullopt;
            if (!ValidEventLengths(event, error))
                return std::nullopt;
            // Event blocks store depths relative to their root: the first
            // event is depth 0 and no level is skipped.
            if (payload.events.empty()) {
                if (event.depth != 0) {
                    json::SetError(error, "The event block must start at depth 0.");
                    return std::nullopt;
                }
            } else if (event.depth > payload.events.back().depth + 1) {
                json::SetError(error, "The event block skips a nesting level.");
                return std::nullopt;
            }
            payload.events.push_back(std::move(event));
            break;
        }
        }
    }
    if (error != nullptr)
        error->clear();
    return payload;
}

namespace {

void CollectObjects(EventClipboardPayload& payload, const std::uint64_t objectId,
                    const std::uint64_t otherObjectId,
                    const std::map<std::uint64_t, std::string>& objectNames)
{
    for (const std::uint64_t id : {objectId, otherObjectId}) {
        if (id == 0)
            continue;
        const auto found = objectNames.find(id);
        if (found != objectNames.end())
            payload.objects[id] = found->second;
    }
}

// Pasted rows keep an object reference only when it is provably the same
// object: same scene (trust the id), or the destination has the same id and
// name, or exactly one destination object has the copied name. Everything
// else becomes 0, which the panel already shows as an incomplete row.
std::uint64_t ResolveObjectReference(const std::uint64_t id,
                                     const EventClipboardPayload& payload,
                                     const EventClipboardObjectContext& context,
                                     EventClipboardEditResult& result)
{
    if (id == 0)
        return 0;
    const auto destination = context.objects.find(id);
    if (!payload.origin.empty() && payload.origin == context.destinationOrigin &&
        destination != context.objects.end())
        return id;
    const auto copied = payload.objects.find(id);
    const std::string copiedName =
        copied == payload.objects.end() ? std::string() : copied->second;
    if (destination != context.objects.end() && !copiedName.empty() &&
        destination->second == copiedName)
        return id;
    if (!copiedName.empty()) {
        std::uint64_t uniqueId = 0;
        std::size_t matches = 0;
        for (const auto& [candidateId, candidateName] : context.objects) {
            if (candidateName == copiedName) {
                uniqueId = candidateId;
                ++matches;
            }
        }
        if (matches == 1) {
            ++result.remappedObjects;
            return uniqueId;
        }
    }
    ++result.clearedObjects;
    return 0;
}

void ResolveRow(Condition& condition, const EventClipboardPayload& payload,
                const EventClipboardObjectContext& context,
                EventClipboardEditResult& result)
{
    condition.objectId =
        ResolveObjectReference(condition.objectId, payload, context, result);
    condition.otherObjectId =
        ResolveObjectReference(condition.otherObjectId, payload, context, result);
}

void ResolveRow(Action& action, const EventClipboardPayload& payload,
                const EventClipboardObjectContext& context,
                EventClipboardEditResult& result)
{
    action.objectId = ResolveObjectReference(action.objectId, payload, context, result);
    action.otherObjectId =
        ResolveObjectReference(action.otherObjectId, payload, context, result);
}

template <typename Row>
std::vector<Row>& Column(Event& event)
{
    if constexpr (std::is_same_v<Row, Condition>)
        return event.conditions;
    else
        return event.actions;
}

bool CommitCandidate(EventSheet& sheet, EventSheet&& candidate, EventClipboardEditResult& result)
{
    std::string validationError;
    if (!ValidateEventSheet(candidate, &validationError)) {
        result.error = std::move(validationError);
        return false;
    }
    sheet = std::move(candidate);
    result.ok = true;
    return true;
}

template <typename Row>
EventClipboardEditResult InsertRows(EventSheet& sheet, const std::uint64_t eventId,
                                    const std::uint64_t afterRowId,
                                    const std::vector<Row>& rows,
                                    const EventClipboardPayload& payload,
                                    const EventClipboardObjectContext& context,
                                    const std::size_t maximum)
{
    EventClipboardEditResult result;
    if (rows.empty()) {
        result.error = "There are no rows to paste.";
        return result;
    }
    EventSheet candidate = sheet;
    Event* event = candidate.FindEvent(eventId);
    if (event == nullptr) {
        result.error = "The target event no longer exists.";
        return result;
    }
    std::vector<Row>& column = Column<Row>(*event);
    std::size_t index = column.size();
    if (afterRowId != 0) {
        const auto found = std::find_if(column.begin(), column.end(),
                                        [afterRowId](const Row& row) {
                                            return row.id == afterRowId;
                                        });
        if (found == column.end()) {
            result.error = "The row to paste after no longer exists.";
            return result;
        }
        index = static_cast<std::size_t>(found - column.begin()) + 1;
        if constexpr (std::is_same_v<Row, Condition>) {
            // Pasting after a container lands after its whole subtree, so
            // the pasted rows become siblings of the container (or, when
            // they are a copied child block, children of it).
            index = EventSheet::ConditionSubtreeEnd(
                column, index - 1);
        }
    }
    if (column.size() + rows.size() > maximum) {
        result.error = "The event cannot hold that many rows.";
        return result;
    }
    for (const Row& source : rows) {
        Row copy = source;
        copy.id = candidate.AllocateId();
        ResolveRow(copy, payload, context, result);
        const std::uint64_t id = copy.id;
        column.insert(column.begin() + static_cast<std::ptrdiff_t>(index), std::move(copy));
        result.createdIds.push_back(id);
        ++index;
    }
    if (!CommitCandidate(sheet, std::move(candidate), result))
        result.createdIds.clear();
    return result;
}

template <typename Row>
EventClipboardEditResult DuplicateRows(EventSheet& sheet, const std::uint64_t eventId,
                                       const std::vector<std::uint64_t>& rowIds,
                                       const std::size_t maximum)
{
    EventClipboardEditResult result;
    const std::unordered_set<std::uint64_t> wanted(rowIds.begin(), rowIds.end());
    if (wanted.empty()) {
        result.ok = true;
        return result;
    }
    EventSheet candidate = sheet;
    Event* event = candidate.FindEvent(eventId);
    if (event == nullptr) {
        result.error = "The event no longer exists.";
        return result;
    }
    std::vector<Row>& column = Column<Row>(*event);
    std::size_t selected = 0;
    for (const Row& row : column) {
        if (wanted.contains(row.id))
            ++selected;
    }
    if constexpr (std::is_same_v<Row, Condition>) {
        // Duplicating a container duplicates its whole block once.
        selected = 0;
        for (std::size_t index = 0; index < column.size();) {
            if (!wanted.contains(column[index].id)) {
                ++index;
                continue;
            }
            const std::size_t end = EventSheet::ConditionSubtreeEnd(column, index);
            selected += end - index;
            index = end;
        }
    }
    if (selected == 0) {
        result.ok = true;
        return result;
    }
    if (column.size() + selected > maximum) {
        result.error = "The event cannot hold that many rows.";
        return result;
    }
    for (std::size_t index = 0; index < column.size();) {
        if (!wanted.contains(column[index].id)) {
            ++index;
            continue;
        }
        if constexpr (std::is_same_v<Row, Condition>) {
            const std::size_t end = EventSheet::ConditionSubtreeEnd(column, index);
            std::vector<Row> copies(column.begin() + static_cast<std::ptrdiff_t>(index),
                                    column.begin() + static_cast<std::ptrdiff_t>(end));
            for (Row& copy : copies) {
                copy.id = candidate.AllocateId();
                result.createdIds.push_back(copy.id);
            }
            column.insert(column.begin() + static_cast<std::ptrdiff_t>(end),
                          std::make_move_iterator(copies.begin()),
                          std::make_move_iterator(copies.end()));
            index = end + copies.size();
        } else {
            Row copy = column[index];
            copy.id = candidate.AllocateId();
            const std::uint64_t id = copy.id;
            column.insert(column.begin() + static_cast<std::ptrdiff_t>(index) + 1,
                          std::move(copy));
            result.createdIds.push_back(id);
            index += 2;
        }
    }
    if (!CommitCandidate(sheet, std::move(candidate), result))
        result.createdIds.clear();
    return result;
}

template <typename Row>
std::size_t RemoveRowsById(EventSheet& sheet, const std::uint64_t eventId,
                           const std::vector<std::uint64_t>& rowIds)
{
    Event* event = sheet.FindEvent(eventId);
    if (event == nullptr)
        return 0;
    const std::unordered_set<std::uint64_t> wanted(rowIds.begin(), rowIds.end());
    if constexpr (std::is_same_v<Row, Condition>) {
        // Removing a container removes its children with it.
        std::vector<Row>& column = Column<Row>(*event);
        std::size_t removed = 0;
        for (std::size_t index = 0; index < column.size();) {
            if (!wanted.contains(column[index].id)) {
                ++index;
                continue;
            }
            const std::size_t end = EventSheet::ConditionSubtreeEnd(column, index);
            removed += end - index;
            column.erase(column.begin() + static_cast<std::ptrdiff_t>(index),
                         column.begin() + static_cast<std::ptrdiff_t>(end));
        }
        return removed;
    }
    return std::erase_if(Column<Row>(*event), [&wanted](const Row& row) {
        return wanted.contains(row.id);
    });
}

} // namespace

EventClipboardPayload CopyConditions(const EventSheet& sheet,
                                     const std::vector<std::uint64_t>& rowIds,
                                     std::string origin,
                                     const std::map<std::uint64_t, std::string>& objectNames)
{
    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Condition;
    payload.origin = std::move(origin);
    const std::unordered_set<std::uint64_t> wanted(rowIds.begin(), rowIds.end());
    for (const Event& event : sheet.events) {
        // A selected container copies its whole subtree as one block; a
        // selected child copies its own subtree. Document order is kept.
        for (std::size_t index = 0; index < event.conditions.size();) {
            if (!wanted.contains(event.conditions[index].id)) {
                ++index;
                continue;
            }
            const std::size_t end =
                EventSheet::ConditionSubtreeEnd(event.conditions, index);
            for (std::size_t row = index; row < end; ++row) {
                const Condition& condition = event.conditions[row];
                CollectObjects(payload, condition.objectId, condition.otherObjectId,
                               objectNames);
                payload.conditions.push_back(condition);
            }
            index = end;
        }
    }
    return payload;
}

EventClipboardPayload CopyActions(const EventSheet& sheet,
                                  const std::vector<std::uint64_t>& rowIds,
                                  std::string origin,
                                  const std::map<std::uint64_t, std::string>& objectNames)
{
    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Action;
    payload.origin = std::move(origin);
    const std::unordered_set<std::uint64_t> wanted(rowIds.begin(), rowIds.end());
    for (const Event& event : sheet.events) {
        for (const Action& action : event.actions) {
            if (!wanted.contains(action.id))
                continue;
            CollectObjects(payload, action.objectId, action.otherObjectId, objectNames);
            payload.actions.push_back(action);
        }
    }
    return payload;
}

EventClipboardPayload CopyEvents(const EventSheet& sheet,
                                 const std::vector<std::uint64_t>& eventIds,
                                 std::string origin,
                                 const std::map<std::uint64_t, std::string>& objectNames)
{
    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Event;
    payload.origin = std::move(origin);
    const std::unordered_set<std::uint64_t> wanted(eventIds.begin(), eventIds.end());
    for (std::size_t index = 0; index < sheet.events.size(); ++index) {
        if (!wanted.contains(sheet.events[index].id))
            continue;
        // A selected child travels with its selected parent.
        const std::size_t parent = sheet.ParentIndex(index);
        if (parent != EventSheet::npos && wanted.contains(sheet.events[parent].id))
            continue;
        // Depths are relative to the copied root so a paste can rebase them.
        std::vector<Event> subtree = sheet.CopySubtree(sheet.events[index].id);
        for (const Event& event : subtree) {
            for (const Condition& condition : event.conditions)
                CollectObjects(payload, condition.objectId, condition.otherObjectId,
                               objectNames);
            for (const Action& action : event.actions)
                CollectObjects(payload, action.objectId, action.otherObjectId, objectNames);
        }
        payload.events.insert(payload.events.end(),
                              std::make_move_iterator(subtree.begin()),
                              std::make_move_iterator(subtree.end()));
    }
    return payload;
}

EventClipboardEditResult InsertConditions(EventSheet& sheet, const std::uint64_t eventId,
                                          const std::uint64_t afterRowId,
                                          const EventClipboardPayload& payload,
                                          const EventClipboardObjectContext& context)
{
    if (payload.kind != EventClipboardKind::Condition) {
        EventClipboardEditResult result;
        result.error = "The clipboard does not hold conditions.";
        return result;
    }
    return InsertRows(sheet, eventId, afterRowId, payload.conditions, payload, context,
                      EventSheet::MaxConditionsPerEvent);
}

EventClipboardEditResult InsertActions(EventSheet& sheet, const std::uint64_t eventId,
                                       const std::uint64_t afterRowId,
                                       const EventClipboardPayload& payload,
                                       const EventClipboardObjectContext& context)
{
    if (payload.kind != EventClipboardKind::Action) {
        EventClipboardEditResult result;
        result.error = "The clipboard does not hold actions.";
        return result;
    }
    return InsertRows(sheet, eventId, afterRowId, payload.actions, payload, context,
                      EventSheet::MaxActionsPerEvent);
}

EventClipboardEditResult InsertEvents(EventSheet& sheet, const std::uint64_t afterEventId,
                                      const EventClipboardPayload& payload,
                                      const EventClipboardObjectContext& context)
{
    EventClipboardEditResult result;
    if (payload.kind != EventClipboardKind::Event) {
        result.error = "The clipboard does not hold events.";
        return result;
    }
    if (payload.events.empty()) {
        result.error = "There are no events to paste.";
        return result;
    }
    std::size_t insertIndex = sheet.events.size();
    std::uint8_t depth = 0;
    if (afterEventId != 0) {
        const std::size_t index = sheet.IndexOf(afterEventId);
        if (index == EventSheet::npos) {
            result.error = "The event to paste after no longer exists.";
            return result;
        }
        // A sibling after the whole subtree, at the target event's depth.
        insertIndex = sheet.SubtreeEnd(index);
        depth = sheet.events[index].depth;
    }
    std::vector<Event> subtree = payload.events;
    for (Event& event : subtree) {
        for (Condition& condition : event.conditions)
            ResolveRow(condition, payload, context, result);
        for (Action& action : event.actions)
            ResolveRow(action, payload, context, result);
    }
    EventSheet candidate = sheet;
    const std::size_t count = subtree.size();
    if (candidate.InsertSubtree(insertIndex, depth, std::move(subtree)) == nullptr) {
        result.error = "The events cannot be inserted here (depth or event limit).";
        result.remappedObjects = 0;
        result.clearedObjects = 0;
        return result;
    }
    for (std::size_t index = insertIndex; index < insertIndex + count; ++index)
        result.createdIds.push_back(candidate.events[index].id);
    if (!CommitCandidate(sheet, std::move(candidate), result)) {
        result.createdIds.clear();
        result.remappedObjects = 0;
        result.clearedObjects = 0;
    }
    return result;
}

EventClipboardEditResult DuplicateConditions(EventSheet& sheet, const std::uint64_t eventId,
                                             const std::vector<std::uint64_t>& rowIds)
{
    return DuplicateRows<Condition>(sheet, eventId, rowIds,
                                    EventSheet::MaxConditionsPerEvent);
}

EventClipboardEditResult DuplicateActions(EventSheet& sheet, const std::uint64_t eventId,
                                          const std::vector<std::uint64_t>& rowIds)
{
    return DuplicateRows<Action>(sheet, eventId, rowIds, EventSheet::MaxActionsPerEvent);
}

EventClipboardEditResult DuplicateEvents(EventSheet& sheet,
                                         const std::vector<std::uint64_t>& eventIds)
{
    EventClipboardEditResult result;
    const std::unordered_set<std::uint64_t> wanted(eventIds.begin(), eventIds.end());
    if (wanted.empty()) {
        result.ok = true;
        return result;
    }
    // Topmost selected events in document order: a selected child is copied
    // with its selected parent's subtree.
    std::vector<std::uint64_t> roots;
    std::size_t total = 0;
    for (std::size_t index = 0; index < sheet.events.size(); ++index) {
        if (!wanted.contains(sheet.events[index].id))
            continue;
        const std::size_t parent = sheet.ParentIndex(index);
        if (parent != EventSheet::npos && wanted.contains(sheet.events[parent].id))
            continue;
        roots.push_back(sheet.events[index].id);
        total += sheet.SubtreeEnd(index) - index;
    }
    if (roots.empty()) {
        result.ok = true;
        return result;
    }
    if (sheet.events.size() + total > EventSheet::MaxEvents) {
        result.error = "The sheet cannot hold that many events.";
        return result;
    }
    for (const std::uint64_t root : roots) {
        const Event* copy = sheet.DuplicateEvent(root);
        if (copy != nullptr)
            result.createdIds.push_back(copy->id);
    }
    result.ok = true;
    return result;
}

std::size_t RemoveConditions(EventSheet& sheet, const std::uint64_t eventId,
                             const std::vector<std::uint64_t>& rowIds)
{
    return RemoveRowsById<Condition>(sheet, eventId, rowIds);
}

std::size_t RemoveActions(EventSheet& sheet, const std::uint64_t eventId,
                          const std::vector<std::uint64_t>& rowIds)
{
    return RemoveRowsById<Action>(sheet, eventId, rowIds);
}

std::size_t RemoveEvents(EventSheet& sheet, const std::vector<std::uint64_t>& eventIds)
{
    const std::unordered_set<std::uint64_t> wanted(eventIds.begin(), eventIds.end());
    std::size_t removed = 0;
    std::size_t index = 0;
    while (index < sheet.events.size()) {
        if (!wanted.contains(sheet.events[index].id)) {
            ++index;
            continue;
        }
        // Removes the subtree; the next event shifts into this index.
        removed += sheet.SubtreeEnd(index) - index;
        sheet.RemoveEvent(sheet.events[index].id);
    }
    return removed;
}

} // namespace eg
