#pragma once

#include <eg/engine/EventSheet.hpp>

#include <string>
#include <string_view>

namespace eg {

// The event sheet row representation used by scene files: one JSON object
// per condition, action or event. The scene serializer and the event
// clipboard share these functions, so every present and future
// ConditionKind/ActionKind round-trips without a second serializer.
std::string SerializeConditionRow(const Condition& condition);
std::string SerializeActionRow(const Action& action);
std::string SerializeEventRow(const Event& event);

// Strict: rejects malformed JSON, unknown enum names and out-of-range values
// (the same checks a scene file gets). Never throws.
bool DeserializeConditionRow(std::string_view text, Condition& result,
                             std::string* error = nullptr);
bool DeserializeActionRow(std::string_view text, Action& result,
                          std::string* error = nullptr);
bool DeserializeEventRow(std::string_view text, Event& result,
                         std::string* error = nullptr);

} // namespace eg
