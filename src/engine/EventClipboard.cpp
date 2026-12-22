#include <eg/engine/EventClipboard.hpp>

#include "EventRowJson.hpp"
#include "JsonText.hpp"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <type_traits>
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
            payload.events.push_back(std::move(event));
            break;
        }
        }
    }
    if (error != nullptr)
        error->clear();
    return payload;
}

} // namespace eg
