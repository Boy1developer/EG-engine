#pragma once

// Private JSON utilities shared by the scene serializer and the event
// clipboard so both documents are parsed and written by one implementation.
// The functions are inline: every engine source file may include this header.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace eg::json {

struct JsonValue {
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue, std::less<>>;
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> value;
};

class JsonParser {
public:
    explicit JsonParser(const std::string_view input) : m_input(input) {}

    bool Parse(JsonValue& result, std::string& error)
    {
        SkipWhitespace();
        if (!ParseValue(result, 0)) {
            error = m_error;
            return false;
        }
        SkipWhitespace();
        if (m_position != m_input.size()) {
            Fail("Unexpected characters after the JSON document");
            error = m_error;
            return false;
        }
        return true;
    }

private:
    void SkipWhitespace()
    {
        while (m_position < m_input.size()) {
            const char c = m_input[m_position];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                break;
            ++m_position;
        }
    }

    bool Fail(const char* message)
    {
        if (m_error.empty()) {
            m_error = message;
            m_error += " at byte ";
            m_error += std::to_string(m_position);
        }
        return false;
    }

    bool Consume(const char expected)
    {
        if (m_position >= m_input.size() || m_input[m_position] != expected)
            return Fail("Unexpected character");
        ++m_position;
        return true;
    }

    bool ParseValue(JsonValue& result, const unsigned depth)
    {
        if (depth > 64)
            return Fail("JSON nesting exceeds the supported limit");
        SkipWhitespace();
        if (m_position >= m_input.size())
            return Fail("Unexpected end of JSON input");
        switch (m_input[m_position]) {
        case '{': return ParseObject(result, depth + 1);
        case '[': return ParseArray(result, depth + 1);
        case '"': {
            std::string value;
            if (!ParseString(value)) return false;
            result.value = std::move(value);
            return true;
        }
        case 't': return ParseLiteral("true", JsonValue{true}, result);
        case 'f': return ParseLiteral("false", JsonValue{false}, result);
        case 'n': return ParseLiteral("null", JsonValue{nullptr}, result);
        default: return ParseNumber(result);
        }
    }

    bool ParseLiteral(const std::string_view literal, JsonValue value, JsonValue& result)
    {
        if (m_input.substr(m_position, literal.size()) != literal)
            return Fail("Invalid JSON literal");
        m_position += literal.size();
        result = std::move(value);
        return true;
    }

    static void AppendUtf8(std::string& output, const std::uint32_t codepoint)
    {
        if (codepoint <= 0x7fU) {
            output.push_back(static_cast<char>(codepoint));
        } else if (codepoint <= 0x7ffU) {
            output.push_back(static_cast<char>(0xc0U | (codepoint >> 6U)));
            output.push_back(static_cast<char>(0x80U | (codepoint & 0x3fU)));
        } else if (codepoint <= 0xffffU) {
            output.push_back(static_cast<char>(0xe0U | (codepoint >> 12U)));
            output.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3fU)));
            output.push_back(static_cast<char>(0x80U | (codepoint & 0x3fU)));
        } else {
            output.push_back(static_cast<char>(0xf0U | (codepoint >> 18U)));
            output.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3fU)));
            output.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3fU)));
            output.push_back(static_cast<char>(0x80U | (codepoint & 0x3fU)));
        }
    }

    bool ParseHex4(std::uint32_t& value)
    {
        value = 0;
        if (m_input.size() - m_position < 4)
            return Fail("Incomplete Unicode escape");
        for (unsigned i = 0; i < 4; ++i) {
            const char c = m_input[m_position++];
            unsigned digit = 0;
            if (c >= '0' && c <= '9') digit = static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') digit = static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') digit = static_cast<unsigned>(c - 'A' + 10);
            else return Fail("Invalid Unicode escape");
            value = (value << 4U) | digit;
        }
        return true;
    }

    bool ParseString(std::string& result)
    {
        if (!Consume('"')) return false;
        while (m_position < m_input.size()) {
            const unsigned char c = static_cast<unsigned char>(m_input[m_position++]);
            if (c == '"') return true;
            if (c < 0x20U) return Fail("Unescaped control character in JSON string");
            if (c != '\\') {
                result.push_back(static_cast<char>(c));
                continue;
            }
            if (m_position >= m_input.size()) return Fail("Incomplete JSON escape");
            const char escaped = m_input[m_position++];
            switch (escaped) {
            case '"': result.push_back('"'); break;
            case '\\': result.push_back('\\'); break;
            case '/': result.push_back('/'); break;
            case 'b': result.push_back('\b'); break;
            case 'f': result.push_back('\f'); break;
            case 'n': result.push_back('\n'); break;
            case 'r': result.push_back('\r'); break;
            case 't': result.push_back('\t'); break;
            case 'u': {
                std::uint32_t codepoint = 0;
                if (!ParseHex4(codepoint)) return false;
                if (codepoint >= 0xd800U && codepoint <= 0xdbffU) {
                    if (m_input.size() - m_position < 6 || m_input[m_position] != '\\' ||
                        m_input[m_position + 1] != 'u')
                        return Fail("Missing low surrogate in Unicode escape");
                    m_position += 2;
                    std::uint32_t low = 0;
                    if (!ParseHex4(low)) return false;
                    if (low < 0xdc00U || low > 0xdfffU)
                        return Fail("Invalid low surrogate in Unicode escape");
                    codepoint = 0x10000U + ((codepoint - 0xd800U) << 10U) + (low - 0xdc00U);
                } else if (codepoint >= 0xdc00U && codepoint <= 0xdfffU) {
                    return Fail("Unexpected low surrogate in Unicode escape");
                }
                AppendUtf8(result, codepoint);
                break;
            }
            default: return Fail("Invalid JSON string escape");
            }
        }
        return Fail("Unterminated JSON string");
    }

    bool ParseNumber(JsonValue& result)
    {
        const std::size_t start = m_position;
        if (m_position < m_input.size() && m_input[m_position] == '-') ++m_position;
        if (m_position >= m_input.size()) return Fail("Incomplete JSON number");
        if (m_input[m_position] == '0') {
            ++m_position;
        } else if (m_input[m_position] >= '1' && m_input[m_position] <= '9') {
            while (m_position < m_input.size() && m_input[m_position] >= '0' &&
                   m_input[m_position] <= '9') ++m_position;
        } else {
            return Fail("Invalid JSON number");
        }
        if (m_position < m_input.size() && m_input[m_position] == '.') {
            ++m_position;
            const std::size_t fractionStart = m_position;
            while (m_position < m_input.size() && m_input[m_position] >= '0' &&
                   m_input[m_position] <= '9') ++m_position;
            if (fractionStart == m_position) return Fail("Invalid JSON fraction");
        }
        if (m_position < m_input.size() && (m_input[m_position] == 'e' || m_input[m_position] == 'E')) {
            ++m_position;
            if (m_position < m_input.size() && (m_input[m_position] == '+' || m_input[m_position] == '-'))
                ++m_position;
            const std::size_t exponentStart = m_position;
            while (m_position < m_input.size() && m_input[m_position] >= '0' &&
                   m_input[m_position] <= '9') ++m_position;
            if (exponentStart == m_position) return Fail("Invalid JSON exponent");
        }
        std::string token(m_input.substr(start, m_position - start));
        char* end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size() || !std::isfinite(value))
            return Fail("JSON number is not finite or representable");
        result.value = value;
        return true;
    }

    bool ParseArray(JsonValue& result, const unsigned depth)
    {
        ++m_position;
        JsonValue::Array array;
        SkipWhitespace();
        if (m_position < m_input.size() && m_input[m_position] == ']') {
            ++m_position;
            result.value = std::move(array);
            return true;
        }
        for (;;) {
            JsonValue item;
            if (!ParseValue(item, depth)) return false;
            array.push_back(std::move(item));
            SkipWhitespace();
            if (m_position >= m_input.size()) return Fail("Unterminated JSON array");
            if (m_input[m_position] == ']') {
                ++m_position;
                result.value = std::move(array);
                return true;
            }
            if (m_input[m_position++] != ',') return Fail("Expected comma in JSON array");
        }
    }

    bool ParseObject(JsonValue& result, const unsigned depth)
    {
        ++m_position;
        JsonValue::Object object;
        SkipWhitespace();
        if (m_position < m_input.size() && m_input[m_position] == '}') {
            ++m_position;
            result.value = std::move(object);
            return true;
        }
        for (;;) {
            SkipWhitespace();
            if (m_position >= m_input.size() || m_input[m_position] != '"')
                return Fail("Expected string key in JSON object");
            std::string key;
            if (!ParseString(key)) return false;
            SkipWhitespace();
            if (m_position >= m_input.size() || m_input[m_position++] != ':')
                return Fail("Expected colon after JSON object key");
            JsonValue item;
            if (!ParseValue(item, depth)) return false;
            if (!object.emplace(std::move(key), std::move(item)).second)
                return Fail("Duplicate key in JSON object");
            SkipWhitespace();
            if (m_position >= m_input.size()) return Fail("Unterminated JSON object");
            if (m_input[m_position] == '}') {
                ++m_position;
                result.value = std::move(object);
                return true;
            }
            if (m_input[m_position++] != ',') return Fail("Expected comma in JSON object");
        }
    }

    std::string_view m_input;
    std::size_t m_position = 0;
    std::string m_error;
};

inline void SetError(std::string* error, std::string message)
{
    if (error != nullptr) *error = std::move(message);
}

inline void WriteEscaped(std::ostream& stream, const std::string& value)
{
    constexpr char digits[] = "0123456789abcdef";
    stream.put('"');
    for (const unsigned char c : value) {
        switch (c) {
        case '"': stream << "\\\""; break;
        case '\\': stream << "\\\\"; break;
        case '\b': stream << "\\b"; break;
        case '\f': stream << "\\f"; break;
        case '\n': stream << "\\n"; break;
        case '\r': stream << "\\r"; break;
        case '\t': stream << "\\t"; break;
        default:
            if (c < 0x20U) {
                stream << "\\u00" << digits[c >> 4U] << digits[c & 0x0fU];
            } else {
                stream.put(static_cast<char>(c));
            }
        }
    }
    stream.put('"');
}

inline const JsonValue* Find(const JsonValue::Object& object, const std::string_view key)
{
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &it->second;
}

inline bool ReadString(const JsonValue::Object& object, const std::string_view key,
                       std::string& result)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr) return false;
    const auto* text = std::get_if<std::string>(&value->value);
    if (text == nullptr) return false;
    result = *text;
    return true;
}

inline bool ReadOptionalBool(const JsonValue::Object& object, const std::string_view key,
                             bool& result)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr) return true;
    const auto* boolean = std::get_if<bool>(&value->value);
    if (boolean == nullptr) return false;
    result = *boolean;
    return true;
}

inline bool ReadOptionalInt(const JsonValue::Object& object, const std::string_view key,
                            int& result, const int minimum, const int maximum)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr) return true;
    const auto* number = std::get_if<double>(&value->value);
    if (number == nullptr || !std::isfinite(*number) || *number < minimum ||
        *number > maximum || *number != std::floor(*number))
        return false;
    result = static_cast<int>(*number);
    return true;
}

// Event sheet ids are JSON numbers, so they must stay exactly representable.
inline constexpr double kMaximumExactJsonInteger = 9007199254740992.0; // 2^53

inline bool ReadId(const JsonValue::Object& object, const std::string_view key,
                   std::uint64_t& result, const bool required)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr)
        return !required;
    const auto* number = std::get_if<double>(&value->value);
    if (number == nullptr || !std::isfinite(*number) || *number < 0.0 ||
        *number > kMaximumExactJsonInteger || *number != std::floor(*number))
        return false;
    result = static_cast<std::uint64_t>(*number);
    return true;
}

} // namespace eg::json
