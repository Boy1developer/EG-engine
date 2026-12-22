#pragma once

#include <eg/engine/EventSheet.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eg {

// What a copied block contains. A payload holds exactly one kind.
enum class EventClipboardKind : std::uint8_t { Condition, Action, Event };

// One copied block from an event sheet. The rows are stored exactly as the
// scene file stores them, so every present and future row field travels.
struct EventClipboardPayload {
    EventClipboardKind kind = EventClipboardKind::Condition;
    // Stable key of the scene the rows were copied from (project root and
    // scene name, or an unsaved-scene token). Used to trust object ids when
    // pasting back into the same scene.
    std::string origin;
    // Every object referenced by the rows: id -> name at copy time.
    std::map<std::uint64_t, std::string> objects;
    std::vector<Condition> conditions;
    std::vector<Action> actions;
    std::vector<Event> events;
};

// The clipboard is real text with a header, so foreign clipboard text is
// ignored: {"eg":"event-clipboard","version":1,"kind":...,"origin":...,
// "objects":{...},"rows":[...]}.
std::string SerializeEventClipboard(const EventClipboardPayload& payload);

// Strict and bounded (1 MiB, EventSheet::MaxEvents rows): rejects foreign or
// malformed text, unknown enum names, invalid ids and oversized fields.
// Never throws; returns nullopt and fills error on failure.
std::optional<EventClipboardPayload> ParseEventClipboard(std::string_view text,
                                                         std::string* error = nullptr);

// The destination scene when pasting: its origin key (so ids from the same
// scene are trusted) and its objects (id -> name).
struct EventClipboardObjectContext {
    std::string destinationOrigin;
    std::map<std::uint64_t, std::string> objects;
};

struct EventClipboardEditResult {
    bool ok = false;
    std::string error;
    // Ids of the rows or events the edit created, in document order.
    std::vector<std::uint64_t> createdIds;
    // Object references that were pointed at another object after the paste.
    std::size_t remappedObjects = 0;
    // Object references that could not be resolved and were set to 0.
    std::size_t clearedObjects = 0;
};

// Copy the selected rows/events in document order; the selection order is
// irrelevant. objectNames is the source scene's id -> name map.
EventClipboardPayload CopyConditions(const EventSheet& sheet,
                                     const std::vector<std::uint64_t>& rowIds,
                                     std::string origin,
                                     const std::map<std::uint64_t, std::string>& objectNames);
EventClipboardPayload CopyActions(const EventSheet& sheet,
                                  const std::vector<std::uint64_t>& rowIds,
                                  std::string origin,
                                  const std::map<std::uint64_t, std::string>& objectNames);
EventClipboardPayload CopyEvents(const EventSheet& sheet,
                                 const std::vector<std::uint64_t>& eventIds,
                                 std::string origin,
                                 const std::map<std::uint64_t, std::string>& objectNames);

// Insert the payload after afterRowId / afterEventId (0 = end). Every inserted
// id is fresh (EventSheet::AllocateId) and object references are resolved
// against the destination. All-or-nothing: on any limit or validation
// failure the sheet is left untouched and error says why.
EventClipboardEditResult InsertConditions(EventSheet& sheet, std::uint64_t eventId,
                                          std::uint64_t afterRowId,
                                          const EventClipboardPayload& payload,
                                          const EventClipboardObjectContext& context);
EventClipboardEditResult InsertActions(EventSheet& sheet, std::uint64_t eventId,
                                       std::uint64_t afterRowId,
                                       const EventClipboardPayload& payload,
                                       const EventClipboardObjectContext& context);
EventClipboardEditResult InsertEvents(EventSheet& sheet, std::uint64_t afterEventId,
                                      const EventClipboardPayload& payload,
                                      const EventClipboardObjectContext& context);

// Duplicate the selected rows of one event right after their source, or the
// selected events right after theirs. The existing single-row menu items use
// the same path with one id. Does not touch the clipboard.
EventClipboardEditResult DuplicateConditions(EventSheet& sheet, std::uint64_t eventId,
                                             const std::vector<std::uint64_t>& rowIds);
EventClipboardEditResult DuplicateActions(EventSheet& sheet, std::uint64_t eventId,
                                          const std::vector<std::uint64_t>& rowIds);
EventClipboardEditResult DuplicateEvents(EventSheet& sheet,
                                         const std::vector<std::uint64_t>& eventIds);

// Remove the selected rows/events; returns how many were removed.
std::size_t RemoveConditions(EventSheet& sheet, std::uint64_t eventId,
                             const std::vector<std::uint64_t>& rowIds);
std::size_t RemoveActions(EventSheet& sheet, std::uint64_t eventId,
                          const std::vector<std::uint64_t>& rowIds);
std::size_t RemoveEvents(EventSheet& sheet, const std::vector<std::uint64_t>& eventIds);

} // namespace eg
