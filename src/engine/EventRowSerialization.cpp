#include <eg/engine/EventRowSerialization.hpp>

#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/MaterialProperties.hpp>

#include "EventRowJson.hpp"

#include <cmath>
#include <locale>
#include <sstream>
#include <string>
#include <utility>

namespace eg {

namespace {

template <typename Enum, typename FromString>
bool ReadEventSheetEnum(const json::JsonValue::Object& object, const std::string_view key,
                        Enum& result, FromString fromString, const char* what,
                        const bool required, std::string* error)
{
    const json::JsonValue* value = json::Find(object, key);
    if (value == nullptr) {
        if (!required)
            return true;
        json::SetError(error, std::string("Event sheet is missing its ") + what + ".");
        return false;
    }
    const auto* text = std::get_if<std::string>(&value->value);
    if (text == nullptr) {
        json::SetError(error, std::string("Event sheet ") + what + " must be a string.");
        return false;
    }
    const auto parsed = fromString(*text);
    if (!parsed) {
        json::SetError(error, std::string("Unknown event sheet ") + what + " '" + *text + "'.");
        return false;
    }
    result = *parsed;
    return true;
}

} // namespace

namespace eventjson {

bool ReadCondition(const json::JsonValue& value, Condition& result, std::string* error)
{
    const auto* object = std::get_if<json::JsonValue::Object>(&value.value);
    if (object == nullptr) {
        json::SetError(error, "Event sheet condition must be an object.");
        return false;
    }
    if (!json::ReadId(*object, "id", result.id, true) || result.id == 0) {
        json::SetError(error, "Event sheet condition has an invalid id.");
        return false;
    }
    if (!ReadEventSheetEnum(*object, "type", result.kind, ConditionKindFromString,
                            "condition type", true, error))
        return false;
    if (!json::ReadOptionalBool(*object, "negate", result.negate) ||
        !json::ReadId(*object, "object", result.objectId, false) ||
        !json::ReadId(*object, "other", result.otherObjectId, false)) {
        json::SetError(error, "Event sheet condition has an invalid field.");
        return false;
    }
    if (!ReadEventSheetEnum(*object, "property", result.property, ObjectPropertyFromString,
                            "property", false, error) ||
        !ReadEventSheetEnum(*object, "key", result.key, KeyCodeFromString, "key", false,
                            error) ||
        !ReadEventSheetEnum(*object, "button", result.button, MouseButtonFromString,
                            "mouse button", false, error) ||
        !ReadEventSheetEnum(*object, "op", result.compare, CompareOpFromString,
                            "compare operator", false, error))
        return false;
    int axis = result.axis;
    if (!json::ReadOptionalInt(*object, "axis", axis, 0, 2)) {
        json::SetError(error, "Event sheet condition has an invalid axis.");
        return false;
    }
    result.axis = static_cast<std::uint8_t>(axis);
    int mode = result.mode;
    if (!json::ReadOptionalInt(*object, "mode", mode, 0, 3)) {
        json::SetError(error, "Event sheet condition has an invalid mode.");
        return false;
    }
    result.mode = static_cast<std::uint8_t>(mode);
    int depth = result.depth;
    if (!json::ReadOptionalInt(*object, "depth", depth, 0, EventSheet::MaxConditionDepth)) {
        json::SetError(error, "Event sheet condition has an invalid depth.");
        return false;
    }
    result.depth = static_cast<std::uint8_t>(depth);
    if (const json::JsonValue* propertyValue = json::Find(*object, "materialProperty")) {
        const auto* propertyText = std::get_if<std::string>(&propertyValue->value);
        if (propertyText == nullptr) {
            json::SetError(error, "Event sheet material property must be a string.");
            return false;
        }
        result.materialProperty = MaterialPropertyIndex(*propertyText);
        if (result.materialProperty == 0) {
            json::SetError(error, "Unknown event sheet material property '" + *propertyText + "'.");
            return false;
        }
    }
    int slot = result.slot;
    if (!json::ReadOptionalInt(*object, "slot", slot, 0, 255)) {
        json::SetError(error, "Event sheet condition has an invalid material slot.");
        return false;
    }
    result.slot = static_cast<std::uint8_t>(slot);
    if (json::Find(*object, "text") != nullptr && !json::ReadString(*object, "text", result.text)) {
        json::SetError(error, "Event sheet condition text must be a string.");
        return false;
    }
    if (json::Find(*object, "value") != nullptr &&
        !json::ReadString(*object, "value", result.value)) {
        json::SetError(error, "Event sheet condition value must be a string.");
        return false;
    }
    if (json::Find(*object, "secondValue") != nullptr &&
        !json::ReadString(*object, "secondValue", result.secondValue)) {
        json::SetError(error, "Event sheet condition second value must be a string.");
        return false;
    }
    return true;
}

bool ReadAction(const json::JsonValue& value, Action& result, std::string* error)
{
    const auto* object = std::get_if<json::JsonValue::Object>(&value.value);
    if (object == nullptr) {
        json::SetError(error, "Event sheet action must be an object.");
        return false;
    }
    if (!json::ReadId(*object, "id", result.id, true) || result.id == 0) {
        json::SetError(error, "Event sheet action has an invalid id.");
        return false;
    }
    if (!ReadEventSheetEnum(*object, "type", result.kind, ActionKindFromString,
                            "action type", true, error))
        return false;
    if (!json::ReadId(*object, "object", result.objectId, false) ||
        !json::ReadId(*object, "other", result.otherObjectId, false)) {
        json::SetError(error, "Event sheet action has an invalid object reference.");
        return false;
    }
    if (!ReadEventSheetEnum(*object, "property", result.property, ObjectPropertyFromString,
                            "property", false, error) ||
        !ReadEventSheetEnum(*object, "modify", result.modify, ModifyOpFromString,
                            "modification operator", false, error))
        return false;
    int axis = result.localAxis;
    if (!json::ReadOptionalInt(*object, "axis", axis, 0, 2)) {
        json::SetError(error, "Event sheet action has an invalid local axis.");
        return false;
    }
    result.localAxis = static_cast<std::uint8_t>(axis);
    if (const json::JsonValue* argsValue = json::Find(*object, "args")) {
        const auto* args = std::get_if<json::JsonValue::Array>(&argsValue->value);
        if (args == nullptr || args->size() > EventSheet::MaxArgsPerAction) {
            json::SetError(error, "Event sheet action has an invalid argument list.");
            return false;
        }
        for (const json::JsonValue& argument : *args) {
            const auto* text = std::get_if<std::string>(&argument.value);
            if (text == nullptr) {
                json::SetError(error, "Event sheet action arguments must be strings.");
                return false;
            }
            result.args.push_back(*text);
        }
    }
    int mode = result.mode;
    if (!json::ReadOptionalInt(*object, "mode", mode, 0, 255)) {
        json::SetError(error, "Event sheet action has an invalid mode.");
        return false;
    }
    result.mode = static_cast<std::uint8_t>(mode);
    if (const json::JsonValue* propertyValue = json::Find(*object, "materialProperty")) {
        const auto* propertyText = std::get_if<std::string>(&propertyValue->value);
        if (propertyText == nullptr) {
            json::SetError(error, "Event sheet material property must be a string.");
            return false;
        }
        result.materialProperty = MaterialPropertyIndex(*propertyText);
        if (result.materialProperty == 0) {
            json::SetError(error, "Unknown event sheet material property '" + *propertyText + "'.");
            return false;
        }
    }
    int slot = result.slot;
    if (!json::ReadOptionalInt(*object, "slot", slot, 0, 255)) {
        json::SetError(error, "Event sheet action has an invalid material slot.");
        return false;
    }
    result.slot = static_cast<std::uint8_t>(slot);
    if (json::Find(*object, "text") != nullptr && !json::ReadString(*object, "text", result.text)) {
        json::SetError(error, "Event sheet action text must be a string.");
        return false;
    }
    return true;
}

bool ReadEvent(const json::JsonValue& value, Event& result, std::string* error)
{
    const auto* object = std::get_if<json::JsonValue::Object>(&value.value);
    if (object == nullptr) {
        json::SetError(error, "Event sheet event must be an object.");
        return false;
    }
    if (!json::ReadId(*object, "id", result.id, true) || result.id == 0) {
        json::SetError(error, "Event sheet event has an invalid id.");
        return false;
    }
    if (!json::ReadOptionalBool(*object, "enabled", result.enabled)) {
        json::SetError(error, "Event sheet event has an invalid enabled flag.");
        return false;
    }
    int depth = result.depth;
    if (!json::ReadOptionalInt(*object, "depth", depth, 0, EventSheet::MaxEventDepth)) {
        json::SetError(error, "Event sheet event has an invalid depth.");
        return false;
    }
    result.depth = static_cast<std::uint8_t>(depth);
    const json::JsonValue* conditionsValue = json::Find(*object, "conditions");
    const auto* conditions = conditionsValue == nullptr ? nullptr
        : std::get_if<json::JsonValue::Array>(&conditionsValue->value);
    if (conditions != nullptr && conditions->size() > EventSheet::MaxConditionsPerEvent) {
        json::SetError(error, "Event has too many conditions.");
        return false;
    }
    if (conditionsValue != nullptr && conditions == nullptr) {
        json::SetError(error, "Event sheet conditions must be an array.");
        return false;
    }
    if (conditions != nullptr) {
        result.conditions.reserve(conditions->size());
        for (const json::JsonValue& conditionValue : *conditions) {
            Condition condition;
            if (!ReadCondition(conditionValue, condition, error))
                return false;
            result.conditions.push_back(std::move(condition));
        }
    }
    const json::JsonValue* actionsValue = json::Find(*object, "actions");
    const auto* actions = actionsValue == nullptr ? nullptr
        : std::get_if<json::JsonValue::Array>(&actionsValue->value);
    if (actions != nullptr && actions->size() > EventSheet::MaxActionsPerEvent) {
        json::SetError(error, "Event has too many actions.");
        return false;
    }
    if (actionsValue != nullptr && actions == nullptr) {
        json::SetError(error, "Event sheet actions must be an array.");
        return false;
    }
    if (actions != nullptr) {
        result.actions.reserve(actions->size());
        for (const json::JsonValue& actionValue : *actions) {
            Action action;
            if (!ReadAction(actionValue, action, error))
                return false;
            result.actions.push_back(std::move(action));
        }
    }
    return true;
}

void WriteCondition(std::ostream& stream, const Condition& condition)
{
    stream << "{\"id\": " << condition.id << ", \"type\": \"" << ToString(condition.kind)
           << "\", \"negate\": " << (condition.negate ? "true" : "false");
    if (condition.depth != 0)
        stream << ", \"depth\": " << static_cast<unsigned>(condition.depth);
    stream << ", \"object\": " << condition.objectId;
    if (condition.otherObjectId != 0)
        stream << ", \"other\": " << condition.otherObjectId;
    stream << ", \"property\": \"" << ToString(condition.property) << '"';
    if (condition.key != KeyCode::None)
        stream << ", \"key\": \"" << ToString(condition.key) << '"';
    if (condition.button != MouseButton::None)
        stream << ", \"button\": \"" << ToString(condition.button) << '"';
    if (condition.axis != 0)
        stream << ", \"axis\": " << static_cast<unsigned>(condition.axis);
    if (condition.mode != 0)
        stream << ", \"mode\": " << static_cast<unsigned>(condition.mode);
    stream << ", \"op\": \"" << ToString(condition.compare) << '"';
    if (!condition.value.empty()) {
        stream << ", \"value\": ";
        json::WriteEscaped(stream, condition.value);
    }
    if (!condition.secondValue.empty()) {
        stream << ", \"secondValue\": ";
        json::WriteEscaped(stream, condition.secondValue);
    }
    if (const MaterialPropertyInfo* material = MaterialPropertyAt(condition.materialProperty))
        stream << ", \"materialProperty\": \"" << material->id << '"';
    if (condition.slot != 0)
        stream << ", \"slot\": " << static_cast<unsigned>(condition.slot);
    if (!condition.text.empty()) {
        stream << ", \"text\": ";
        json::WriteEscaped(stream, condition.text);
    }
    stream.put('}');
}

void WriteAction(std::ostream& stream, const Action& action)
{
    stream << "{\"id\": " << action.id << ", \"type\": \"" << ToString(action.kind)
           << "\", \"object\": " << action.objectId;
    if (action.otherObjectId != 0)
        stream << ", \"other\": " << action.otherObjectId;
    stream << ", \"property\": \"" << ToString(action.property)
           << "\", \"modify\": \"" << ToString(action.modify) << '"';
    if (action.localAxis != 0)
        stream << ", \"axis\": " << static_cast<unsigned>(action.localAxis);
    if (!action.args.empty()) {
        stream << ", \"args\": [";
        for (std::size_t index = 0; index < action.args.size(); ++index) {
            if (index != 0)
                stream.put(',');
            json::WriteEscaped(stream, action.args[index]);
        }
        stream.put(']');
    }
    if (action.mode != 0)
        stream << ", \"mode\": " << static_cast<unsigned>(action.mode);
    if (const MaterialPropertyInfo* material = MaterialPropertyAt(action.materialProperty))
        stream << ", \"materialProperty\": \"" << material->id << '"';
    if (action.slot != 0)
        stream << ", \"slot\": " << static_cast<unsigned>(action.slot);
    if (!action.text.empty()) {
        stream << ", \"text\": ";
        json::WriteEscaped(stream, action.text);
    }
    stream.put('}');
}

void WriteEvent(std::ostream& stream, const Event& event)
{
    stream << "{\"id\": " << event.id
           << ", \"enabled\": " << (event.enabled ? "true" : "false");
    if (event.depth != 0)
        stream << ", \"depth\": " << static_cast<unsigned>(event.depth);
    stream << ", \"conditions\": [";
    for (std::size_t conditionIndex = 0; conditionIndex < event.conditions.size();
         ++conditionIndex) {
        if (conditionIndex != 0)
            stream.put(',');
        WriteCondition(stream, event.conditions[conditionIndex]);
    }
    stream << "], \"actions\": [";
    for (std::size_t actionIndex = 0; actionIndex < event.actions.size(); ++actionIndex) {
        if (actionIndex != 0)
            stream.put(',');
        WriteAction(stream, event.actions[actionIndex]);
    }
    stream << "]}";
}

bool ReadEventSheet(const json::JsonValue& value, EventSheet& result, std::string* error)
{
    const auto* object = std::get_if<json::JsonValue::Object>(&value.value);
    if (object == nullptr) {
        json::SetError(error, "Scene eventSheet must be an object.");
        return false;
    }
    if (!json::ReadId(*object, "nextId", result.nextId, false)) {
        json::SetError(error, "Event sheet has an invalid id counter.");
        return false;
    }
    const json::JsonValue* eventsValue = json::Find(*object, "events");
    const auto* events = eventsValue == nullptr ? nullptr
        : std::get_if<json::JsonValue::Array>(&eventsValue->value);
    if (events == nullptr) {
        json::SetError(error, "Scene eventSheet is missing its events array.");
        return false;
    }
    if (events->size() > EventSheet::MaxEvents) {
        json::SetError(error, "Event sheet has too many events.");
        return false;
    }
    result.events.reserve(events->size());
    for (const json::JsonValue& eventValue : *events) {
        Event event;
        if (!ReadEvent(eventValue, event, error))
            return false;
        result.events.push_back(std::move(event));
    }
    return ValidateEventSheet(result, error);
}

bool WriteEventSheet(std::ostream& stream, const EventSheet& sheet, std::string* error)
{
    std::string validationError;
    if (!ValidateEventSheet(sheet, &validationError)) {
        json::SetError(error, std::move(validationError));
        return false;
    }
    stream << "{\"nextId\": " << sheet.nextId << ", \"events\": [";
    for (std::size_t index = 0; index < sheet.events.size(); ++index) {
        if (index != 0)
            stream.put(',');
        stream << "\n    ";
        WriteEvent(stream, sheet.events[index]);
    }
    stream << "\n  ]}";
    return static_cast<bool>(stream);
}

} // namespace eventjson

namespace {

bool ParseRow(std::string_view text, json::JsonValue& value, std::string* error)
{
    json::JsonParser parser(text);
    std::string parseError;
    if (!parser.Parse(value, parseError)) {
        json::SetError(error, "Event row is not valid JSON: " + parseError);
        return false;
    }
    return true;
}

} // namespace

std::string SerializeConditionRow(const Condition& condition)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    eventjson::WriteCondition(stream, condition);
    return stream.str();
}

std::string SerializeActionRow(const Action& action)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    eventjson::WriteAction(stream, action);
    return stream.str();
}

std::string SerializeEventRow(const Event& event)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    eventjson::WriteEvent(stream, event);
    return stream.str();
}

bool DeserializeConditionRow(std::string_view text, Condition& result, std::string* error)
{
    json::JsonValue value;
    if (!ParseRow(text, value, error))
        return false;
    Condition parsed;
    if (!eventjson::ReadCondition(value, parsed, error))
        return false;
    result = std::move(parsed);
    return true;
}

bool DeserializeActionRow(std::string_view text, Action& result, std::string* error)
{
    json::JsonValue value;
    if (!ParseRow(text, value, error))
        return false;
    Action parsed;
    if (!eventjson::ReadAction(value, parsed, error))
        return false;
    result = std::move(parsed);
    return true;
}

bool DeserializeEventRow(std::string_view text, Event& result, std::string* error)
{
    json::JsonValue value;
    if (!ParseRow(text, value, error))
        return false;
    Event parsed;
    if (!eventjson::ReadEvent(value, parsed, error))
        return false;
    result = std::move(parsed);
    return true;
}

} // namespace eg
