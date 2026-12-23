#pragma once

// Internal event row (de)serialization on parsed JSON values. The scene
// serializer and the event clipboard both use these so every row kind is
// read and written by one implementation; the public string-based API in
// <eg/engine/EventRowSerialization.hpp> wraps them for callers outside the
// engine sources.

#include <eg/engine/EventSheet.hpp>

#include "JsonText.hpp"

#include <iosfwd>
#include <string>

namespace eg::eventjson {

bool ReadCondition(const json::JsonValue& value, Condition& result, std::string* error);
bool ReadAction(const json::JsonValue& value, Action& result, std::string* error);
bool ReadEvent(const json::JsonValue& value, Event& result, std::string* error);

bool ReadEventSheet(const json::JsonValue& value, EventSheet& result, std::string* error);
bool WriteEventSheet(std::ostream& stream, const EventSheet& sheet, std::string* error);

void WriteCondition(std::ostream& stream, const Condition& condition);
void WriteAction(std::ostream& stream, const Action& action);
void WriteEvent(std::ostream& stream, const Event& event);

} // namespace eg::eventjson
