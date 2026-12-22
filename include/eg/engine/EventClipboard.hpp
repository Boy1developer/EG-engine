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

} // namespace eg
