#include <eg/engine/SceneReferences.hpp>

#include <string>

namespace eg {

namespace {

bool IsSpace(const char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool IsIdentifierStart(const char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool IsIdentifierChar(const char c)
{
    return IsIdentifierStart(c) || (c >= '0' && c <= '9');
}

bool EqualsIgnoreCase(const std::string_view left, const std::string_view right)
{
    if (left.size() != right.size())
        return false;
    for (std::size_t index = 0; index < left.size(); ++index) {
        const char a = left[index] >= 'A' && left[index] <= 'Z'
            ? static_cast<char>(left[index] + 32)
            : left[index];
        const char b = right[index] >= 'A' && right[index] <= 'Z'
            ? static_cast<char>(right[index] + 32)
            : right[index];
        if (a != b)
            return false;
    }
    return true;
}

std::string QuoteName(const std::string_view name)
{
    std::string quoted = "\"";
    for (const char c : name) {
        if (c == '"' || c == '\\')
            quoted.push_back('\\');
        quoted.push_back(c);
    }
    quoted.push_back('"');
    return quoted;
}

// Parses one quoted literal at text[pos] (only \" and \\ escapes, like the
// string language). On success value is the unquoted text and end is just
// past the closing quote.
bool ParseQuotedAt(const std::string& text, const std::size_t pos, std::string& value,
                   std::size_t& end)
{
    if (pos >= text.size() || text[pos] != '"')
        return false;
    std::size_t index = pos + 1;
    value.clear();
    for (;;) {
        if (index >= text.size())
            return false;
        const char c = text[index++];
        if (c == '"')
            break;
        if (c == '\\') {
            if (index >= text.size())
                return false;
            const char escaped = text[index++];
            if (escaped != '"' && escaped != '\\')
                return false;
            value.push_back(escaped);
        } else {
            value.push_back(c);
        }
    }
    end = index;
    return true;
}

bool IsSceneNameFunction(const std::string_view word)
{
    for (const char* candidate : {"SceneLoadingProgress", "ScenePreloaded", "SceneExists",
                                  "IsScenePaused", "SceneIndex"}) {
        if (EqualsIgnoreCase(word, candidate))
            return true;
    }
    return false;
}

// Rewrites the literal argument of every named numeric scene function in a
// numeric (or string) field. Quoted stretches are copied verbatim, so text
// inside other string literals never matches.
std::string RewriteNumericField(const std::string& text, const std::string_view oldName,
                                const std::string_view newName, bool& changed)
{
    changed = false;
    std::string output;
    output.reserve(text.size());
    std::size_t index = 0;
    const auto skipSpaces = [&](std::size_t& at) {
        while (at < text.size() && IsSpace(text[at]))
            ++at;
    };
    while (index < text.size()) {
        const char c = text[index];
        if (c == '"') {
            const std::size_t start = index++;
            while (index < text.size()) {
                const char current = text[index++];
                if (current == '\\' && index < text.size())
                    ++index;
                else if (current == '"')
                    break;
            }
            output.append(text.substr(start, index - start));
            continue;
        }
        if (IsIdentifierStart(c)) {
            const std::size_t start = index;
            while (index < text.size() && IsIdentifierChar(text[index]))
                ++index;
            const std::string_view word =
                std::string_view(text).substr(start, index - start);
            bool replaced = false;
            if (IsSceneNameFunction(word)) {
                std::size_t argument = index;
                skipSpaces(argument);
                if (argument < text.size() && text[argument] == '(') {
                    ++argument;
                    skipSpaces(argument);
                    if (argument < text.size() && text[argument] == '"') {
                        std::string literal;
                        std::size_t end = 0;
                        if (ParseQuotedAt(text, argument, literal, end) &&
                            literal == oldName) {
                            output.append(text.substr(start, argument - start));
                            output.append(QuoteName(newName));
                            index = end;
                            changed = true;
                            replaced = true;
                        }
                    }
                }
            }
            if (!replaced)
                output.append(word);
            continue;
        }
        output.push_back(c);
        ++index;
    }
    return output;
}

} // namespace

std::size_t RenameSceneReferences(EventSheet& sheet, const std::string_view oldName,
                                  const std::string_view newName)
{
    if (oldName.empty() || oldName == newName)
        return 0;
    std::size_t changedFields = 0;
    const auto applyNumeric = [&](std::string& field) {
        bool changed = false;
        std::string rewritten = RewriteNumericField(field, oldName, newName, changed);
        if (changed && rewritten.size() <= EventSheet::MaxExpressionLength) {
            field = std::move(rewritten);
            ++changedFields;
        }
    };
    const auto applyNameField = [&](std::string& field) {
        std::size_t begin = 0;
        while (begin < field.size() && IsSpace(field[begin]))
            ++begin;
        std::string literal;
        std::size_t end = 0;
        if (begin < field.size() && ParseQuotedAt(field, begin, literal, end) &&
            literal == oldName) {
            std::size_t after = end;
            while (after < field.size() && IsSpace(field[after]))
                ++after;
            if (after == field.size()) {
                std::string quoted = QuoteName(newName);
                if (quoted.size() <= EventSheet::MaxExpressionLength) {
                    field = std::move(quoted);
                    ++changedFields;
                }
                return;
            }
        }
        // Not one plain literal (concatenation, SceneName(), ...): only a
        // ToString(...) inside may still hold a numeric scene reference.
        applyNumeric(field);
    };

    for (Event& event : sheet.events) {
        for (Condition& condition : event.conditions) {
            const bool nameField = condition.kind == ConditionKind::SceneExists ||
                condition.kind == ConditionKind::ScenePreloaded ||
                condition.kind == ConditionKind::SceneLoadingProgress;
            if (nameField)
                applyNameField(condition.value);
            else
                applyNumeric(condition.value);
            applyNumeric(condition.secondValue);
        }
        for (Action& action : event.actions) {
            if (action.kind == ActionKind::ChangeScene ||
                action.kind == ActionKind::PauseSceneAndStart ||
                action.kind == ActionKind::PreloadScene)
                applyNameField(action.text);
            for (std::string& argument : action.args)
                applyNumeric(argument);
        }
    }
    return changedFields;
}

} // namespace eg
