#include <eg/engine/SceneSerializer.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace eg {
namespace {

// v11: adds the optional mouse fields to event sheet rows ("button").
// v10: adds the optional "eventSheet" key (per-scene visual logic).
// v9: stored asset paths are relative to the project root. The loader keeps
// reading v1-v8, whose paths stay relative to the scene file as before.
constexpr std::uint64_t kSceneFormatVersion = 11;
constexpr std::size_t kMaximumDocumentBytes = 64U * 1024U * 1024U;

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

void SetError(std::string* error, std::string message)
{
    if (error != nullptr) *error = std::move(message);
}

void WriteEscaped(std::ostream& stream, const std::string& value)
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

bool WriteFloat(std::ostream& stream, const float value)
{
    if (!std::isfinite(value)) return false;
    stream << std::setprecision(std::numeric_limits<float>::max_digits10) << value;
    return static_cast<bool>(stream);
}

bool WriteVec3(std::ostream& stream, const Vec3& value)
{
    stream.put('[');
    if (!WriteFloat(stream, value.x)) return false;
    stream.put(',');
    if (!WriteFloat(stream, value.y)) return false;
    stream.put(',');
    if (!WriteFloat(stream, value.z)) return false;
    stream.put(']');
    return static_cast<bool>(stream);
}

const JsonValue* Find(const JsonValue::Object& object, std::string_view key);

bool ReadFloat(const JsonValue::Object& object, const std::string_view key, float& result,
               const float minimum, const float maximum)
{
    const JsonValue* value = Find(object, key);
    const auto* number = value == nullptr ? nullptr : std::get_if<double>(&value->value);
    if (number == nullptr || !std::isfinite(*number) || *number < minimum || *number > maximum ||
        *number < -std::numeric_limits<float>::max() ||
        *number > std::numeric_limits<float>::max())
        return false;
    result = static_cast<float>(*number);
    return std::isfinite(result);
}

const JsonValue* Find(const JsonValue::Object& object, const std::string_view key)
{
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &it->second;
}

bool ReadString(const JsonValue::Object& object, const std::string_view key, std::string& result)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr) return false;
    const auto* text = std::get_if<std::string>(&value->value);
    if (text == nullptr) return false;
    result = *text;
    return true;
}

bool ReadOptionalString(const JsonValue::Object& object, const std::string_view key,
                        std::string& result)
{
    if (Find(object, key) == nullptr) {
        result.clear();
        return true;
    }
    return ReadString(object, key, result);
}

bool ReadVec3(const JsonValue::Object& object, const std::string_view key, Vec3& result)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr) return false;
    const auto* array = std::get_if<JsonValue::Array>(&value->value);
    if (array == nullptr || array->size() != 3) return false;
    std::array<float, 3> components{};
    for (std::size_t i = 0; i < components.size(); ++i) {
        const auto* number = std::get_if<double>(&(*array)[i].value);
        if (number == nullptr || !std::isfinite(*number) ||
            *number < -std::numeric_limits<float>::max() ||
            *number > std::numeric_limits<float>::max()) return false;
        components[i] = static_cast<float>(*number);
        if (!std::isfinite(components[i])) return false;
    }
    result = {components[0], components[1], components[2]};
    return true;
}

// Optional variants for fields added in newer format versions: a missing
// key keeps the caller's default value (backward compatibility with files
// written before the field existed).
bool ReadOptionalFloat(const JsonValue::Object& object, const std::string_view key,
                       float& result, const float minimum, const float maximum)
{
    if (Find(object, key) == nullptr) return true;
    return ReadFloat(object, key, result, minimum, maximum);
}

bool ReadOptionalBool(const JsonValue::Object& object, const std::string_view key,
                      bool& result)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr) return true;
    const auto* boolean = std::get_if<bool>(&value->value);
    if (boolean == nullptr) return false;
    result = *boolean;
    return true;
}

bool ReadOptionalInt(const JsonValue::Object& object, const std::string_view key,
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

bool ReadOptionalVec3(const JsonValue::Object& object, const std::string_view key,
                      Vec3& result)
{
    if (Find(object, key) == nullptr) return true;
    return ReadVec3(object, key, result);
}

bool ReadMaterialObject(const JsonValue::Object& material, Material& result,
                        const std::uint64_t formatVersion)
{
    if (formatVersion < 4) {
        if (!ReadVec3(material, "color", result.baseColor) ||
            !ReadFloat(material, "roughness", result.roughness, 0.0F, 1.0F))
            return false;
    } else if (!ReadVec3(material, "baseColor", result.baseColor) ||
               !ReadFloat(material, "metallic", result.metallic, 0.0F, 1.0F) ||
               !ReadFloat(material, "roughness", result.roughness, 0.0F, 1.0F) ||
               !ReadVec3(material, "emissive", result.emissive) ||
               !ReadFloat(material, "normalScale", result.normalScale, 0.0F,
                          std::numeric_limits<float>::max()) ||
               !ReadFloat(material, "occlusionStrength", result.occlusionStrength,
                          0.0F, 1.0F) ||
               !ReadString(material, "albedoMap", result.albedoMap) ||
               !ReadString(material, "normalMap", result.normalMap) ||
               !ReadString(material, "ormMap", result.ormMap) ||
               !ReadOptionalString(material, "roughnessMap", result.roughnessMap) ||
               !ReadOptionalString(material, "metallicMap", result.metallicMap) ||
               !ReadOptionalString(material, "aoMap", result.aoMap) ||
               !ReadString(material, "emissiveMap", result.emissiveMap) ||
               !ReadString(material, "sourceFile", result.sourceFile)) {
        return false;
    }
    if (formatVersion >= 7) {
        // Extended PBR fields (surface/workflow/UV/detail/advanced layers).
        // All optional so v7 files missing a key still load with defaults.
        int surfaceType = static_cast<int>(result.surfaceType);
        int renderFace = static_cast<int>(result.renderFace);
        int workflow = static_cast<int>(result.workflow);
        int smoothnessSource = static_cast<int>(result.smoothnessSource);
        int aoChannel = result.aoChannel;
        int roughnessChannel = result.roughnessChannel;
        int metallicChannel = result.metallicChannel;
        const float floatMax = std::numeric_limits<float>::max();
        if (!ReadOptionalFloat(material, "opacity", result.opacity, 0.0F, 1.0F) ||
            !ReadOptionalFloat(material, "alphaCutoff", result.alphaCutoff, 0.0F, 1.0F) ||
            !ReadOptionalInt(material, "surfaceType", surfaceType, 0, 3) ||
            !ReadOptionalInt(material, "renderFace", renderFace, 0, 2) ||
            !ReadOptionalBool(material, "castShadows", result.castShadows) ||
            !ReadOptionalBool(material, "receiveShadows", result.receiveShadows) ||
            !ReadOptionalFloat(material, "emissionIntensity", result.emissionIntensity,
                               0.0F, floatMax) ||
            !ReadOptionalBool(material, "emissionEnabled", result.emissionEnabled) ||
            !ReadOptionalVec3(material, "specularColor", result.specularColor) ||
            !ReadOptionalString(material, "specularMap", result.specularMap) ||
            !ReadOptionalFloat(material, "ior", result.ior, 1.0F, 4.0F) ||
            !ReadOptionalBool(material, "specularHighlights", result.specularHighlights) ||
            !ReadOptionalBool(material, "environmentReflections",
                              result.environmentReflections) ||
            !ReadOptionalInt(material, "workflow", workflow, 0, 1) ||
            !ReadOptionalInt(material, "smoothnessSource", smoothnessSource, 0, 2) ||
            !ReadOptionalBool(material, "invertSmoothness", result.invertSmoothness) ||
            !ReadOptionalInt(material, "aoChannel", aoChannel, -1, 2) ||
            !ReadOptionalInt(material, "roughnessChannel", roughnessChannel, -1, 2) ||
            !ReadOptionalInt(material, "metallicChannel", metallicChannel, -1, 2) ||
            !ReadOptionalString(material, "heightMap", result.heightMap) ||
            !ReadOptionalFloat(material, "heightScale", result.heightScale, 0.0F, 10.0F) ||
            !ReadOptionalFloat(material, "mainTilingU", result.mainTilingU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "mainTilingV", result.mainTilingV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "mainOffsetU", result.mainOffsetU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "mainOffsetV", result.mainOffsetV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "emissiveTilingU", result.emissiveTilingU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "emissiveTilingV", result.emissiveTilingV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "emissiveOffsetU", result.emissiveOffsetU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "emissiveOffsetV", result.emissiveOffsetV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "detailTilingU", result.detailTilingU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "detailTilingV", result.detailTilingV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "detailOffsetU", result.detailOffsetU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "detailOffsetV", result.detailOffsetV, -10000.0F, 10000.0F) ||
            !ReadOptionalBool(material, "triplanar", result.triplanar) ||
            !ReadOptionalFloat(material, "triplanarSharpness", result.triplanarSharpness,
                               0.0F, 64.0F) ||
            !ReadOptionalString(material, "detailMaskMap", result.detailMaskMap) ||
            !ReadOptionalString(material, "detailAlbedoMap", result.detailAlbedoMap) ||
            !ReadOptionalString(material, "detailNormalMap", result.detailNormalMap) ||
            !ReadOptionalFloat(material, "detailNormalScale", result.detailNormalScale,
                               0.0F, floatMax) ||
            !ReadOptionalFloat(material, "clearCoat", result.clearCoat, 0.0F, 1.0F) ||
            !ReadOptionalFloat(material, "clearCoatSmoothness", result.clearCoatSmoothness,
                               0.0F, 1.0F) ||
            !ReadOptionalString(material, "clearCoatMaskMap", result.clearCoatMaskMap) ||
            !ReadOptionalString(material, "clearCoatRoughnessMap",
                                result.clearCoatRoughnessMap) ||
            !ReadOptionalFloat(material, "anisotropy", result.anisotropy, -1.0F, 1.0F) ||
            !ReadOptionalFloat(material, "anisotropyRotation", result.anisotropyRotation,
                               -3600.0F, 3600.0F) ||
            !ReadOptionalVec3(material, "sheenColor", result.sheenColor) ||
            !ReadOptionalFloat(material, "sheenRoughness", result.sheenRoughness, 0.0F, 1.0F) ||
            !ReadOptionalFloat(material, "transmission", result.transmission, 0.0F, 1.0F) ||
            !ReadOptionalFloat(material, "thickness", result.thickness, 0.0F, 1000.0F)) {
            return false;
        }
        result.surfaceType = static_cast<SurfaceType>(surfaceType);
        result.renderFace = static_cast<RenderFace>(renderFace);
        result.workflow = static_cast<MaterialWorkflow>(workflow);
        result.smoothnessSource = static_cast<SmoothnessSource>(smoothnessSource);
        result.aoChannel = static_cast<std::int8_t>(aoChannel);
        result.roughnessChannel = static_cast<std::int8_t>(roughnessChannel);
        result.metallicChannel = static_cast<std::int8_t>(metallicChannel);
    }
    return IsValidMaterialColor(result.baseColor) && IsValidMaterialEmissive(result.emissive);
}

bool ReadObject(const JsonValue& value, SceneObject& result, const std::uint64_t formatVersion)
{
    const auto* object = std::get_if<JsonValue::Object>(&value.value);
    if (object == nullptr) return false;
    std::string idText;
    std::string typeText;
    if (!ReadString(*object, "id", idText) || !ReadString(*object, "type", typeText) ||
        !ReadString(*object, "name", result.name)) return false;
    const auto [ptr, error] = std::from_chars(idText.data(), idText.data() + idText.size(), result.id);
    if (error != std::errc{} || ptr != idText.data() + idText.size() || result.id == 0) return false;
    if (formatVersion >= 5) {
        std::string templateIdText;
        if (!ReadString(*object, "templateId", templateIdText)) return false;
        const auto [templatePtr, templateError] = std::from_chars(
            templateIdText.data(), templateIdText.data() + templateIdText.size(), result.templateId);
        if (templateError != std::errc{} || templatePtr != templateIdText.data() + templateIdText.size())
            return false;
    }
    if (formatVersion >= 2) {
        std::string parentIdText;
        if (!ReadString(*object, "parentId", parentIdText)) return false;
        const auto [parentPtr, parentError] = std::from_chars(
            parentIdText.data(), parentIdText.data() + parentIdText.size(), result.parentId);
        if (parentError != std::errc{} || parentPtr != parentIdText.data() + parentIdText.size())
            return false;
    }
    const auto type = ObjectTypeFromString(typeText);
    if (!type) return false;
    result.type = *type;

    const JsonValue* transformValue = Find(*object, "transform");
    if (transformValue == nullptr) return false;
    const auto* transform = std::get_if<JsonValue::Object>(&transformValue->value);
    if (transform == nullptr || !ReadVec3(*transform, "position", result.transform.position) ||
        !ReadVec3(*transform, "rotation", result.transform.rotation) ||
        !ReadVec3(*transform, "scale", result.transform.scale)) return false;
    if (formatVersion >= 3) {
        const JsonValue* materialValue = Find(*object, "material");
        if (materialValue == nullptr) return false;
        const auto* material = std::get_if<JsonValue::Object>(&materialValue->value);
        if (material == nullptr || !ReadMaterialObject(*material, result.material, formatVersion))
            return false;
    }
    if (formatVersion >= 6) {
        if (!ReadString(*object, "modelPath", result.modelPath)) return false;
        std::string hashText;
        if (!ReadString(*object, "modelHash", hashText)) return false;
        const auto [hashPtr, hashError] = std::from_chars(
            hashText.data(), hashText.data() + hashText.size(), result.modelHash);
        if (hashError != std::errc{} || hashPtr != hashText.data() + hashText.size())
            return false;
        const JsonValue* slotsValue = Find(*object, "materialSlots");
        const auto* slots = slotsValue == nullptr ? nullptr
            : std::get_if<JsonValue::Array>(&slotsValue->value);
        if (slots == nullptr) return false;
        result.materialSlots.clear();
        result.materialSlots.reserve(slots->size());
        for (const JsonValue& slotValue : *slots) {
            const auto* slotObject = std::get_if<JsonValue::Object>(&slotValue.value);
            Material slot;
            if (slotObject == nullptr ||
                !ReadMaterialObject(*slotObject, slot, formatVersion))
                return false;
            result.materialSlots.push_back(std::move(slot));
        }
    }
    if (formatVersion >= 8) {
        // Per-object shadow flags and directional light settings (v8);
        // older files simply keep the defaults (flags on, default light).
        if (!ReadOptionalBool(*object, "castShadow", result.castShadow) ||
            !ReadOptionalBool(*object, "receiveShadow", result.receiveShadow))
            return false;
        if (result.type == ObjectType::DirectionalLight) {
            const JsonValue* lightValue = Find(*object, "directionalLight");
            if (lightValue != nullptr) {
                const auto* lightObject =
                    std::get_if<JsonValue::Object>(&lightValue->value);
                if (lightObject == nullptr) return false;
                DirectionalLight light = result.directionalLight;
                if (Find(*lightObject, "shadowQuality") != nullptr) {
                    std::string qualityName;
                    if (!ReadString(*lightObject, "shadowQuality", qualityName) ||
                        !ShadowQualityFromName(qualityName, light.shadowQuality))
                        return false;
                }
                if (!ReadOptionalBool(*lightObject, "enabled", light.enabled) ||
                    !ReadOptionalVec3(*lightObject, "color", light.color) ||
                    !ReadOptionalFloat(*lightObject, "intensity", light.intensity, 0.0F,
                                        16.0F) ||
                    !ReadOptionalBool(*lightObject, "shadowsEnabled",
                                       light.shadowsEnabled) ||
                    !ReadOptionalFloat(*lightObject, "shadowStrength",
                                        light.shadowStrength, 0.0F, 1.0F) ||
                    !ReadOptionalFloat(*lightObject, "shadowBias", light.shadowBias,
                                        0.0F, 0.1F) ||
                    !ReadOptionalBool(*lightObject, "showShadowVolume",
                                       light.showShadowVolume) ||
                    !IsValidMaterialColor(light.color))
                    return false;
                result.directionalLight = light;
            }
        }
    }
    return true;
}

bool ReadHemisphereLight(const JsonValue& value, HemisphereLight& result)
{
    const auto* object = std::get_if<JsonValue::Object>(&value.value);
    if (object == nullptr) return false;
    std::string idText;
    if (!ReadString(*object, "id", idText) || !ReadString(*object, "name", result.name))
        return false;
    const auto [ptr, error] = std::from_chars(idText.data(),
                                              idText.data() + idText.size(), result.id);
    if (error != std::errc{} || ptr != idText.data() + idText.size() || result.id == 0 ||
        result.id == std::numeric_limits<std::uint64_t>::max())
        return false;
    if (!ReadOptionalBool(*object, "enabled", result.enabled) ||
        !ReadOptionalVec3(*object, "skyColor", result.skyColor) ||
        !ReadOptionalVec3(*object, "groundColor", result.groundColor) ||
        !ReadOptionalVec3(*object, "up", result.up) ||
        !ReadOptionalFloat(*object, "intensity", result.intensity, 0.0F, 8.0F) ||
        !IsValidMaterialColor(result.skyColor) || !IsValidMaterialColor(result.groundColor) ||
        !std::isfinite(result.up.x) || !std::isfinite(result.up.y) ||
        !std::isfinite(result.up.z))
        return false;
    return true;
}

// --- Event sheet document (v10) ---

// Event sheet ids are JSON numbers, so they must stay exactly representable.
constexpr double kMaximumExactJsonInteger = 9007199254740992.0; // 2^53

bool ReadEventSheetId(const JsonValue::Object& object, const std::string_view key,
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

template <typename Enum, typename FromString>
bool ReadEventSheetEnum(const JsonValue::Object& object, const std::string_view key,
                        Enum& result, FromString fromString, const char* what,
                        const bool required, std::string* error)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr) {
        if (!required)
            return true;
        SetError(error, std::string("Event sheet is missing its ") + what + ".");
        return false;
    }
    const auto* text = std::get_if<std::string>(&value->value);
    if (text == nullptr) {
        SetError(error, std::string("Event sheet ") + what + " must be a string.");
        return false;
    }
    const auto parsed = fromString(*text);
    if (!parsed) {
        SetError(error, std::string("Unknown event sheet ") + what + " '" + *text + "'.");
        return false;
    }
    result = *parsed;
    return true;
}

bool ReadCondition(const JsonValue& value, Condition& result, std::string* error)
{
    const auto* object = std::get_if<JsonValue::Object>(&value.value);
    if (object == nullptr) {
        SetError(error, "Event sheet condition must be an object.");
        return false;
    }
    if (!ReadEventSheetId(*object, "id", result.id, true) || result.id == 0) {
        SetError(error, "Event sheet condition has an invalid id.");
        return false;
    }
    if (!ReadEventSheetEnum(*object, "type", result.kind, ConditionKindFromString,
                            "condition type", true, error))
        return false;
    if (!ReadOptionalBool(*object, "negate", result.negate) ||
        !ReadEventSheetId(*object, "object", result.objectId, false) ||
        !ReadEventSheetId(*object, "other", result.otherObjectId, false)) {
        SetError(error, "Event sheet condition has an invalid field.");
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
    if (!ReadOptionalInt(*object, "axis", axis, 0, 2)) {
        SetError(error, "Event sheet condition has an invalid axis.");
        return false;
    }
    result.axis = static_cast<std::uint8_t>(axis);
    int mode = result.mode;
    if (!ReadOptionalInt(*object, "mode", mode, 0, 3)) {
        SetError(error, "Event sheet condition has an invalid mode.");
        return false;
    }
    result.mode = static_cast<std::uint8_t>(mode);
    if (const JsonValue* propertyValue = Find(*object, "materialProperty")) {
        const auto* propertyText = std::get_if<std::string>(&propertyValue->value);
        if (propertyText == nullptr) {
            SetError(error, "Event sheet material property must be a string.");
            return false;
        }
        result.materialProperty = MaterialPropertyIndex(*propertyText);
        if (result.materialProperty == 0) {
            SetError(error, "Unknown event sheet material property '" + *propertyText + "'.");
            return false;
        }
    }
    int slot = result.slot;
    if (!ReadOptionalInt(*object, "slot", slot, 0, 255)) {
        SetError(error, "Event sheet condition has an invalid material slot.");
        return false;
    }
    result.slot = static_cast<std::uint8_t>(slot);
    if (Find(*object, "text") != nullptr && !ReadString(*object, "text", result.text)) {
        SetError(error, "Event sheet condition text must be a string.");
        return false;
    }
    if (Find(*object, "value") != nullptr && !ReadString(*object, "value", result.value)) {
        SetError(error, "Event sheet condition value must be a string.");
        return false;
    }
    return true;
}

bool ReadAction(const JsonValue& value, Action& result, std::string* error)
{
    const auto* object = std::get_if<JsonValue::Object>(&value.value);
    if (object == nullptr) {
        SetError(error, "Event sheet action must be an object.");
        return false;
    }
    if (!ReadEventSheetId(*object, "id", result.id, true) || result.id == 0) {
        SetError(error, "Event sheet action has an invalid id.");
        return false;
    }
    if (!ReadEventSheetEnum(*object, "type", result.kind, ActionKindFromString,
                            "action type", true, error))
        return false;
    if (!ReadEventSheetId(*object, "object", result.objectId, false) ||
        !ReadEventSheetId(*object, "other", result.otherObjectId, false)) {
        SetError(error, "Event sheet action has an invalid object reference.");
        return false;
    }
    if (!ReadEventSheetEnum(*object, "property", result.property, ObjectPropertyFromString,
                            "property", false, error) ||
        !ReadEventSheetEnum(*object, "modify", result.modify, ModifyOpFromString,
                            "modification operator", false, error))
        return false;
    int axis = result.localAxis;
    if (!ReadOptionalInt(*object, "axis", axis, 0, 2)) {
        SetError(error, "Event sheet action has an invalid local axis.");
        return false;
    }
    result.localAxis = static_cast<std::uint8_t>(axis);
    if (const JsonValue* argsValue = Find(*object, "args")) {
        const auto* args = std::get_if<JsonValue::Array>(&argsValue->value);
        if (args == nullptr || args->size() > EventSheet::MaxArgsPerAction) {
            SetError(error, "Event sheet action has an invalid argument list.");
            return false;
        }
        for (const JsonValue& argument : *args) {
            const auto* text = std::get_if<std::string>(&argument.value);
            if (text == nullptr) {
                SetError(error, "Event sheet action arguments must be strings.");
                return false;
            }
            result.args.push_back(*text);
        }
    }
    int mode = result.mode;
    if (!ReadOptionalInt(*object, "mode", mode, 0, 255)) {
        SetError(error, "Event sheet action has an invalid mode.");
        return false;
    }
    result.mode = static_cast<std::uint8_t>(mode);
    if (const JsonValue* propertyValue = Find(*object, "materialProperty")) {
        const auto* propertyText = std::get_if<std::string>(&propertyValue->value);
        if (propertyText == nullptr) {
            SetError(error, "Event sheet material property must be a string.");
            return false;
        }
        result.materialProperty = MaterialPropertyIndex(*propertyText);
        if (result.materialProperty == 0) {
            SetError(error, "Unknown event sheet material property '" + *propertyText + "'.");
            return false;
        }
    }
    int slot = result.slot;
    if (!ReadOptionalInt(*object, "slot", slot, 0, 255)) {
        SetError(error, "Event sheet action has an invalid material slot.");
        return false;
    }
    result.slot = static_cast<std::uint8_t>(slot);
    if (Find(*object, "text") != nullptr && !ReadString(*object, "text", result.text)) {
        SetError(error, "Event sheet action text must be a string.");
        return false;
    }
    return true;
}

bool ReadEvent(const JsonValue& value, Event& result, std::string* error)
{
    const auto* object = std::get_if<JsonValue::Object>(&value.value);
    if (object == nullptr) {
        SetError(error, "Event sheet event must be an object.");
        return false;
    }
    if (!ReadEventSheetId(*object, "id", result.id, true) || result.id == 0) {
        SetError(error, "Event sheet event has an invalid id.");
        return false;
    }
    if (!ReadOptionalBool(*object, "enabled", result.enabled)) {
        SetError(error, "Event sheet event has an invalid enabled flag.");
        return false;
    }
    const JsonValue* conditionsValue = Find(*object, "conditions");
    const auto* conditions = conditionsValue == nullptr ? nullptr
        : std::get_if<JsonValue::Array>(&conditionsValue->value);
    if (conditions != nullptr && conditions->size() > EventSheet::MaxConditionsPerEvent) {
        SetError(error, "Event has too many conditions.");
        return false;
    }
    if (conditionsValue != nullptr && conditions == nullptr) {
        SetError(error, "Event sheet conditions must be an array.");
        return false;
    }
    if (conditions != nullptr) {
        result.conditions.reserve(conditions->size());
        for (const JsonValue& conditionValue : *conditions) {
            Condition condition;
            if (!ReadCondition(conditionValue, condition, error))
                return false;
            result.conditions.push_back(std::move(condition));
        }
    }
    const JsonValue* actionsValue = Find(*object, "actions");
    const auto* actions = actionsValue == nullptr ? nullptr
        : std::get_if<JsonValue::Array>(&actionsValue->value);
    if (actions != nullptr && actions->size() > EventSheet::MaxActionsPerEvent) {
        SetError(error, "Event has too many actions.");
        return false;
    }
    if (actionsValue != nullptr && actions == nullptr) {
        SetError(error, "Event sheet actions must be an array.");
        return false;
    }
    if (actions != nullptr) {
        result.actions.reserve(actions->size());
        for (const JsonValue& actionValue : *actions) {
            Action action;
            if (!ReadAction(actionValue, action, error))
                return false;
            result.actions.push_back(std::move(action));
        }
    }
    return true;
}

bool ReadEventSheet(const JsonValue& value, EventSheet& result, std::string* error)
{
    const auto* object = std::get_if<JsonValue::Object>(&value.value);
    if (object == nullptr) {
        SetError(error, "Scene eventSheet must be an object.");
        return false;
    }
    if (!ReadEventSheetId(*object, "nextId", result.nextId, false)) {
        SetError(error, "Event sheet has an invalid id counter.");
        return false;
    }
    const JsonValue* eventsValue = Find(*object, "events");
    const auto* events = eventsValue == nullptr ? nullptr
        : std::get_if<JsonValue::Array>(&eventsValue->value);
    if (events == nullptr) {
        SetError(error, "Scene eventSheet is missing its events array.");
        return false;
    }
    if (events->size() > EventSheet::MaxEvents) {
        SetError(error, "Event sheet has too many events.");
        return false;
    }
    result.events.reserve(events->size());
    for (const JsonValue& eventValue : *events) {
        Event event;
        if (!ReadEvent(eventValue, event, error))
            return false;
        result.events.push_back(std::move(event));
    }
    return ValidateEventSheet(result, error);
}

} // namespace

namespace {

bool WriteMaterialObject(std::ostringstream& stream, const Material& material,
                         const char* materialError, std::string* error)
{
    if (!IsValidMaterial(material)) {
        SetError(error, materialError);
        return false;
    }
    stream << "{\"baseColor\": ";
    if (!WriteVec3(stream, material.baseColor)) {
        SetError(error, "Scene contains an invalid material color.");
        return false;
    }
    stream << ", \"metallic\": ";
    if (!WriteFloat(stream, material.metallic)) return false;
    stream << ", \"roughness\": ";
    if (!WriteFloat(stream, material.roughness)) return false;
    stream << ", \"emissive\": ";
    if (!WriteVec3(stream, material.emissive)) return false;
    stream << ", \"normalScale\": ";
    if (!WriteFloat(stream, material.normalScale)) return false;
    stream << ", \"occlusionStrength\": ";
    if (!WriteFloat(stream, material.occlusionStrength)) return false;
    stream << ", \"albedoMap\": ";
    WriteEscaped(stream, material.albedoMap);
    stream << ", \"normalMap\": ";
    WriteEscaped(stream, material.normalMap);
    stream << ", \"ormMap\": ";
    WriteEscaped(stream, material.ormMap);
    stream << ", \"roughnessMap\": ";
    WriteEscaped(stream, material.roughnessMap);
    stream << ", \"metallicMap\": ";
    WriteEscaped(stream, material.metallicMap);
    stream << ", \"aoMap\": ";
    WriteEscaped(stream, material.aoMap);
    stream << ", \"emissiveMap\": ";
    WriteEscaped(stream, material.emissiveMap);
    stream << ", \"sourceFile\": ";
    WriteEscaped(stream, material.sourceFile);
    // Extended PBR fields (scene format v7); readers for older versions use
    // the Material defaults above.
    const auto writeFloatField = [&stream](const char* key, const float value) {
        stream << ", \"" << key << "\": ";
        return WriteFloat(stream, value);
    };
    const auto writeBoolField = [&stream](const char* key, const bool value) {
        stream << ", \"" << key << "\": " << (value ? "true" : "false");
        return static_cast<bool>(stream);
    };
    const auto writeIntField = [&stream](const char* key, const int value) {
        stream << ", \"" << key << "\": " << value;
        return static_cast<bool>(stream);
    };
    const auto writeStringField = [&stream](const char* key, const std::string& value) {
        stream << ", \"" << key << "\": ";
        WriteEscaped(stream, value);
        return static_cast<bool>(stream);
    };
    const auto writeVec3Field = [&stream](const char* key, const Vec3& value) {
        stream << ", \"" << key << "\": ";
        return WriteVec3(stream, value);
    };
    if (!writeFloatField("opacity", material.opacity) ||
        !writeFloatField("alphaCutoff", material.alphaCutoff) ||
        !writeIntField("surfaceType", static_cast<int>(material.surfaceType)) ||
        !writeIntField("renderFace", static_cast<int>(material.renderFace)) ||
        !writeBoolField("castShadows", material.castShadows) ||
        !writeBoolField("receiveShadows", material.receiveShadows) ||
        !writeFloatField("emissionIntensity", material.emissionIntensity) ||
        !writeBoolField("emissionEnabled", material.emissionEnabled) ||
        !writeVec3Field("specularColor", material.specularColor) ||
        !writeStringField("specularMap", material.specularMap) ||
        !writeFloatField("ior", material.ior) ||
        !writeBoolField("specularHighlights", material.specularHighlights) ||
        !writeBoolField("environmentReflections", material.environmentReflections) ||
        !writeIntField("workflow", static_cast<int>(material.workflow)) ||
        !writeIntField("smoothnessSource", static_cast<int>(material.smoothnessSource)) ||
        !writeBoolField("invertSmoothness", material.invertSmoothness) ||
        !writeIntField("aoChannel", material.aoChannel) ||
        !writeIntField("roughnessChannel", material.roughnessChannel) ||
        !writeIntField("metallicChannel", material.metallicChannel) ||
        !writeStringField("heightMap", material.heightMap) ||
        !writeFloatField("heightScale", material.heightScale) ||
        !writeFloatField("mainTilingU", material.mainTilingU) ||
        !writeFloatField("mainTilingV", material.mainTilingV) ||
        !writeFloatField("mainOffsetU", material.mainOffsetU) ||
        !writeFloatField("mainOffsetV", material.mainOffsetV) ||
        !writeFloatField("emissiveTilingU", material.emissiveTilingU) ||
        !writeFloatField("emissiveTilingV", material.emissiveTilingV) ||
        !writeFloatField("emissiveOffsetU", material.emissiveOffsetU) ||
        !writeFloatField("emissiveOffsetV", material.emissiveOffsetV) ||
        !writeFloatField("detailTilingU", material.detailTilingU) ||
        !writeFloatField("detailTilingV", material.detailTilingV) ||
        !writeFloatField("detailOffsetU", material.detailOffsetU) ||
        !writeFloatField("detailOffsetV", material.detailOffsetV) ||
        !writeBoolField("triplanar", material.triplanar) ||
        !writeFloatField("triplanarSharpness", material.triplanarSharpness) ||
        !writeStringField("detailMaskMap", material.detailMaskMap) ||
        !writeStringField("detailAlbedoMap", material.detailAlbedoMap) ||
        !writeStringField("detailNormalMap", material.detailNormalMap) ||
        !writeFloatField("detailNormalScale", material.detailNormalScale) ||
        !writeFloatField("clearCoat", material.clearCoat) ||
        !writeFloatField("clearCoatSmoothness", material.clearCoatSmoothness) ||
        !writeStringField("clearCoatMaskMap", material.clearCoatMaskMap) ||
        !writeStringField("clearCoatRoughnessMap", material.clearCoatRoughnessMap) ||
        !writeFloatField("anisotropy", material.anisotropy) ||
        !writeFloatField("anisotropyRotation", material.anisotropyRotation) ||
        !writeVec3Field("sheenColor", material.sheenColor) ||
        !writeFloatField("sheenRoughness", material.sheenRoughness) ||
        !writeFloatField("transmission", material.transmission) ||
        !writeFloatField("thickness", material.thickness)) {
        SetError(error, "Scene contains an invalid extended PBR value.");
        return false;
    }
    stream.put('}');
    return static_cast<bool>(stream);
}

// Writes one object (or a library prototype with placeholder id/link values)
// in the current scene format. Shared so objects and prototypes cannot drift.
bool WriteSerializedObject(std::ostringstream& stream, const SceneObject& object,
                           const std::uint64_t id, const std::uint64_t templateId,
                           const char* materialError, std::string* error)
{
    const std::string_view typeName = ObjectTypeName(object.type);
    if (typeName.empty()) {
        SetError(error, "Scene contains an unsupported object type.");
        return false;
    }
    stream << "\n    {\"id\": \"" << id << "\", \"templateId\": \"" << templateId
           << "\", \"type\": \"" << typeName << "\", \"name\": ";
    WriteEscaped(stream, object.name);
    stream << ", \"parentId\": \"" << object.parentId
           << "\", \"transform\": {\"position\": ";
    if (!WriteVec3(stream, object.transform.position)) {
        SetError(error, "Scene contains a non-finite position value.");
        return false;
    }
    stream << ", \"rotation\": ";
    if (!WriteVec3(stream, object.transform.rotation)) {
        SetError(error, "Scene contains a non-finite rotation value.");
        return false;
    }
    stream << ", \"scale\": ";
    if (!WriteVec3(stream, object.transform.scale)) {
        SetError(error, "Scene contains a non-finite scale value.");
        return false;
    }
    stream << "}, \"material\": ";
    if (!WriteMaterialObject(stream, object.material, materialError, error)) return false;
    stream << ", \"modelPath\": ";
    WriteEscaped(stream, object.modelPath);
    stream << ", \"modelHash\": \"" << object.modelHash << "\", \"materialSlots\": [";
    bool firstSlot = true;
    for (const Material& slot : object.materialSlots) {
        if (!firstSlot) stream.put(',');
        firstSlot = false;
        if (!WriteMaterialObject(stream, slot, materialError, error)) return false;
    }
    stream << "], \"castShadow\": " << (object.castShadow ? "true" : "false")
           << ", \"receiveShadow\": " << (object.receiveShadow ? "true" : "false");
    if (object.type == ObjectType::DirectionalLight) {
        const DirectionalLight& light = object.directionalLight;
        const auto finiteInRange = [](const float value, const float minimum,
                                      const float maximum) {
            return std::isfinite(value) && value >= minimum && value <= maximum;
        };
        if (!IsValidMaterialColor(light.color) ||
            !finiteInRange(light.intensity, 0.0F, 16.0F) ||
            !finiteInRange(light.shadowStrength, 0.0F, 1.0F) ||
            !finiteInRange(light.shadowBias, 0.0F, 0.1F)) {
            SetError(error, "Scene contains invalid directional light values.");
            return false;
        }
        stream << ", \"directionalLight\": {\"enabled\": "
               << (light.enabled ? "true" : "false") << ", \"color\": ";
        if (!WriteVec3(stream, light.color)) {
            SetError(error, "Scene contains invalid directional light values.");
            return false;
        }
        stream << ", \"intensity\": ";
        if (!WriteFloat(stream, light.intensity)) return false;
        stream << ", \"shadowsEnabled\": " << (light.shadowsEnabled ? "true" : "false")
               << ", \"shadowQuality\": \"" << ShadowQualityName(light.shadowQuality)
               << "\", \"shadowStrength\": ";
        if (!WriteFloat(stream, light.shadowStrength)) return false;
        stream << ", \"shadowBias\": ";
        if (!WriteFloat(stream, light.shadowBias)) return false;
        stream << ", \"showShadowVolume\": "
               << (light.showShadowVolume ? "true" : "false") << "}";
    }
    stream << "}";
    return static_cast<bool>(stream);
}

void WriteCondition(std::ostringstream& stream, const Condition& condition)
{
    stream << "{\"id\": " << condition.id << ", \"type\": \"" << ToString(condition.kind)
           << "\", \"negate\": " << (condition.negate ? "true" : "false")
           << ", \"object\": " << condition.objectId;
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
        WriteEscaped(stream, condition.value);
    }
    if (const MaterialPropertyInfo* material = MaterialPropertyAt(condition.materialProperty))
        stream << ", \"materialProperty\": \"" << material->id << '"';
    if (condition.slot != 0)
        stream << ", \"slot\": " << static_cast<unsigned>(condition.slot);
    if (!condition.text.empty()) {
        stream << ", \"text\": ";
        WriteEscaped(stream, condition.text);
    }
    stream.put('}');
}

void WriteAction(std::ostringstream& stream, const Action& action)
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
            WriteEscaped(stream, action.args[index]);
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
        WriteEscaped(stream, action.text);
    }
    stream.put('}');
}

bool WriteEventSheet(std::ostringstream& stream, const EventSheet& sheet, std::string* error)
{
    std::string validationError;
    if (!ValidateEventSheet(sheet, &validationError)) {
        SetError(error, std::move(validationError));
        return false;
    }
    stream << "{\"nextId\": " << sheet.nextId << ", \"events\": [";
    for (std::size_t index = 0; index < sheet.events.size(); ++index) {
        const Event& event = sheet.events[index];
        if (index != 0)
            stream.put(',');
        stream << "\n    {\"id\": " << event.id
               << ", \"enabled\": " << (event.enabled ? "true" : "false")
               << ", \"conditions\": [";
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
    stream << "\n  ]}";
    return static_cast<bool>(stream);
}

} // namespace

bool SerializeScene(const Scene& scene, std::string& output, std::string* error)
{
    Scene validatedScene;
    if (!validatedScene.ReplaceObjects(scene.Objects()) ||
        !validatedScene.ReplaceTemplates(scene.Templates()) ||
        !validatedScene.ReplaceHemisphereLights(scene.HemisphereLights())) {
        SetError(error, "Scene contains an invalid hierarchy or library template.");
        return false;
    }
    if (!ValidateEventSheet(scene.Events(), error))
        return false;
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    for (const SceneObject& object : scene.Objects()) {
        if (object.templateId != 0 && scene.FindTemplate(object.templateId) == nullptr) {
            SetError(error, "Scene object references a missing library template.");
            return false;
        }
    }
    stream << "{\n  \"format\": \"eg-engine-scene\",\n  \"version\": "
           << kSceneFormatVersion << ",\n  \"objects\": [";
    bool first = true;
    for (const SceneObject& object : scene.Objects()) {
        if (object.id == 0 || object.id == std::numeric_limits<std::uint64_t>::max()) {
            SetError(error, "Scene contains an invalid object ID.");
            return false;
        }
        if (!first) stream.put(',');
        first = false;
        if (!WriteSerializedObject(stream, object, object.id, object.templateId,
                                   "Scene contains invalid material values.", error))
            return false;
    }
    stream << "\n  ],\n  \"templates\": [";
    first = true;
    for (const ObjectTemplate& objectTemplate : scene.Templates()) {
        const SceneObject& prototype = objectTemplate.prototype;
        if (objectTemplate.id == 0 || objectTemplate.id == std::numeric_limits<std::uint64_t>::max() ||
            objectTemplate.name.empty() || ObjectTypeName(prototype.type).empty()) {
            SetError(error, "Scene contains an invalid library template.");
            return false;
        }
        if (!first) stream.put(',');
        first = false;
        stream << "\n    {\"id\": \"" << objectTemplate.id << "\", \"name\": ";
        WriteEscaped(stream, objectTemplate.name);
        // Prototypes are stored with placeholder id/link/parent values (see reader).
        SceneObject storedPrototype = prototype;
        storedPrototype.parentId = 0;
        stream << ", \"prototype\": ";
        if (!WriteSerializedObject(stream, storedPrototype, 1, 0,
                                   "Scene contains invalid library template material values.",
                                   error))
            return false;
        stream.put('}');
    }
    stream << "\n  ],\n  \"hemisphereLights\": [";
    first = true;
    for (const HemisphereLight& light : scene.HemisphereLights()) {
        const auto finiteInRange = [](const float value, const float minimum,
                                      const float maximum) {
            return std::isfinite(value) && value >= minimum && value <= maximum;
        };
        if (light.id == 0 || light.id == std::numeric_limits<std::uint64_t>::max() ||
            !IsValidMaterialColor(light.skyColor) || !IsValidMaterialColor(light.groundColor) ||
            !std::isfinite(light.up.x) || !std::isfinite(light.up.y) ||
            !std::isfinite(light.up.z) ||
            !finiteInRange(light.intensity, 0.0F, 8.0F)) {
            SetError(error, "Scene contains an invalid hemisphere light.");
            return false;
        }
        if (!first) stream.put(',');
        first = false;
        stream << "\n    {\"id\": \"" << light.id << "\", \"name\": ";
        WriteEscaped(stream, light.name);
        stream << ", \"enabled\": " << (light.enabled ? "true" : "false")
               << ", \"skyColor\": ";
        if (!WriteVec3(stream, light.skyColor)) {
            SetError(error, "Scene contains an invalid hemisphere light.");
            return false;
        }
        stream << ", \"groundColor\": ";
        if (!WriteVec3(stream, light.groundColor)) {
            SetError(error, "Scene contains an invalid hemisphere light.");
            return false;
        }
        stream << ", \"intensity\": ";
        if (!WriteFloat(stream, light.intensity)) return false;
        stream << ", \"up\": ";
        if (!WriteVec3(stream, light.up)) {
            SetError(error, "Scene contains an invalid hemisphere light.");
            return false;
        }
        stream.put('}');
    }
    stream << "\n  ]";
    stream << ",\n  \"nextIds\": {\"object\": " << scene.NextObjectId()
           << ", \"template\": " << scene.NextTemplateId()
           << ", \"light\": " << scene.NextLightId() << "}";
    if (!scene.Events().events.empty()) {
        stream << ",\n  \"eventSheet\": ";
        if (!WriteEventSheet(stream, scene.Events(), error))
            return false;
    }
    stream << "\n}\n";
    if (!stream) {
        SetError(error, "Failed while creating the scene document.");
        return false;
    }
    output = std::move(stream).str();
    if (output.size() > kMaximumDocumentBytes) {
        SetError(error, "Scene document exceeds the 64 MiB size limit.");
        output.clear();
        return false;
    }
    if (error != nullptr) error->clear();
    return true;
}

bool DeserializeScene(const std::string_view input, Scene& scene, std::string* error)
{
    if (input.size() > kMaximumDocumentBytes) {
        SetError(error, "Scene document exceeds the 64 MiB size limit.");
        return false;
    }
    JsonValue root;
    std::string parseError;
    if (!JsonParser(input).Parse(root, parseError)) {
        SetError(error, std::move(parseError));
        return false;
    }
    const auto* object = std::get_if<JsonValue::Object>(&root.value);
    if (object == nullptr) {
        SetError(error, "Scene document root must be a JSON object.");
        return false;
    }
    std::string format;
    if (!ReadString(*object, "format", format) || format != "eg-engine-scene") {
        SetError(error, "File is not an EG Engine scene document.");
        return false;
    }
    const JsonValue* versionValue = Find(*object, "version");
    const auto* version = versionValue == nullptr ? nullptr : std::get_if<double>(&versionValue->value);
    if (version == nullptr || !std::isfinite(*version) || *version < 1.0 ||
        *version > static_cast<double>(kSceneFormatVersion) ||
        *version != std::floor(*version)) {
        SetError(error, "Unsupported or missing EG Engine scene format version.");
        return false;
    }
    const JsonValue* objectsValue = Find(*object, "objects");
    const auto* objects = objectsValue == nullptr ? nullptr : std::get_if<JsonValue::Array>(&objectsValue->value);
    if (objects == nullptr) {
        SetError(error, "Scene document is missing its objects array.");
        return false;
    }
    std::vector<SceneObject> loaded;
    loaded.reserve(objects->size());
    for (const JsonValue& value : *objects) {
        SceneObject item;
        if (!ReadObject(value, item, static_cast<std::uint64_t>(*version))) {
            SetError(error, "Scene object has an invalid ID, type, name, or transform.");
            return false;
        }
        loaded.push_back(std::move(item));
    }
    std::vector<ObjectTemplate> templates;
    if (*version >= 5.0) {
        const JsonValue* templatesValue = Find(*object, "templates");
        const auto* templateArray = templatesValue == nullptr ? nullptr :
            std::get_if<JsonValue::Array>(&templatesValue->value);
        if (templateArray == nullptr) {
            SetError(error, "Scene document is missing its templates array.");
            return false;
        }
        templates.reserve(templateArray->size());
        for (const JsonValue& value : *templateArray) {
            const auto* entry = std::get_if<JsonValue::Object>(&value.value);
            if (entry == nullptr) {
                SetError(error, "Scene library template is invalid.");
                return false;
            }
            ObjectTemplate item;
            std::string idText;
            const JsonValue* prototypeValue = Find(*entry, "prototype");
            if (!ReadString(*entry, "id", idText) || !ReadString(*entry, "name", item.name) ||
                prototypeValue == nullptr) {
                SetError(error, "Scene library template is invalid.");
                return false;
            }
            const auto [idPtr, idError] = std::from_chars(
                idText.data(), idText.data() + idText.size(), item.id);
            if (idError != std::errc{} || idPtr != idText.data() + idText.size() ||
                !ReadObject(*prototypeValue, item.prototype,
                            static_cast<std::uint64_t>(*version))) {
                SetError(error, "Scene library template is invalid.");
                return false;
            }
            item.prototype.templateId = 0;
            item.prototype.id = 0;
            item.prototype.parentId = 0;
            // Directional lights are never library templates; skip any
            // stored prototype of that type instead of rejecting the file
            // (objects referencing it then fail the missing-template check
            // below, which is the correct outcome for such a file).
            if (item.prototype.type == ObjectType::DirectionalLight)
                continue;
            templates.push_back(std::move(item));
        }
        for (const SceneObject& item : loaded) {
            if (item.templateId != 0 && std::none_of(templates.begin(), templates.end(),
                    [&item](const ObjectTemplate& objectTemplate) {
                        return objectTemplate.id == item.templateId;
                    })) {
                SetError(error, "Scene object references a missing library template.");
                return false;
            }
        }
    }
    std::vector<HemisphereLight> hemisphereLights;
    if (*version >= 8.0) {
        if (const JsonValue* lightsValue = Find(*object, "hemisphereLights")) {
            const auto* lightArray =
                std::get_if<JsonValue::Array>(&lightsValue->value);
            if (lightArray == nullptr) {
                SetError(error, "Scene hemisphereLights must be an array.");
                return false;
            }
            hemisphereLights.reserve(lightArray->size());
            for (const JsonValue& value : *lightArray) {
                HemisphereLight light;
                if (!ReadHemisphereLight(value, light)) {
                    SetError(error, "Scene hemisphere light is invalid.");
                    return false;
                }
                hemisphereLights.push_back(std::move(light));
            }
        }
    }
    // Validate on a scratch scene first so a rejected document leaves the
    // target untouched, then apply through the target's Replace* methods so
    // its monotonic ID/template-ID allocators are preserved across loads.
    EventSheet eventSheet;
    if (*version >= 10.0) {
        if (const JsonValue* sheetValue = Find(*object, "eventSheet")) {
            if (!ReadEventSheet(*sheetValue, eventSheet, error))
                return false;
        }
    }
    std::uint64_t nextObjectId = 0;
    std::uint64_t nextTemplateId = 0;
    std::uint64_t nextLightId = 0;
    if (*version >= 10.0) {
        // Optional: documents written before the counters existed fall back
        // to max(existing id) + 1, which can reuse a deleted top id.
        if (const JsonValue* nextIdsValue = Find(*object, "nextIds")) {
            const auto* nextIds = std::get_if<JsonValue::Object>(&nextIdsValue->value);
            if (nextIds == nullptr ||
                !ReadEventSheetId(*nextIds, "object", nextObjectId, false) ||
                !ReadEventSheetId(*nextIds, "template", nextTemplateId, false) ||
                !ReadEventSheetId(*nextIds, "light", nextLightId, false)) {
                SetError(error, "Scene nextIds is invalid.");
                return false;
            }
        }
    }
    Scene validated;
    if (!validated.ReplaceObjects(loaded) || !validated.ReplaceTemplates(templates) ||
        !validated.ReplaceHemisphereLights(hemisphereLights)) {
        SetError(error, "Scene document contains duplicate IDs or an invalid hierarchy.");
        return false;
    }
    if (!scene.ReplaceObjects(std::move(loaded)) ||
        !scene.ReplaceTemplates(std::move(templates)) ||
        !scene.ReplaceHemisphereLights(std::move(hemisphereLights))) {
        SetError(error, "Scene document contains duplicate IDs or an invalid hierarchy.");
        return false;
    }
    scene.SetEventSheet(std::move(eventSheet));
    scene.ReserveObjectIds(nextObjectId);
    scene.ReserveTemplateIds(nextTemplateId);
    scene.ReserveLightIds(nextLightId);
    if (error != nullptr) error->clear();
    return true;
}

bool SerializeMaterial(const MaterialDocument& document, std::string& output,
                       std::string* error)
{
    const Material& material = document.material;
    if (document.name.empty() || !IsValidMaterial(material)) {
        SetError(error, "Material document contains an invalid name or PBR value.");
        return false;
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << "{\n  \"format\": \"eg-engine-material\",\n  \"version\": 2,\n  \"name\": ";
    WriteEscaped(stream, document.name);
    stream << ",\n  \"baseColor\": ";
    if (!WriteVec3(stream, material.baseColor)) return false;
    stream << ",\n  \"metallic\": ";
    if (!WriteFloat(stream, material.metallic)) return false;
    stream << ",\n  \"roughness\": ";
    if (!WriteFloat(stream, material.roughness)) return false;
    stream << ",\n  \"emissive\": ";
    if (!WriteVec3(stream, material.emissive)) return false;
    stream << ",\n  \"normalScale\": ";
    if (!WriteFloat(stream, material.normalScale)) return false;
    stream << ",\n  \"occlusionStrength\": ";
    if (!WriteFloat(stream, material.occlusionStrength)) return false;
    stream << ",\n  \"textures\": {\n    \"albedo\": ";
    WriteEscaped(stream, material.albedoMap);
    stream << ",\n    \"normal\": ";
    WriteEscaped(stream, material.normalMap);
    stream << ",\n    \"orm\": ";
    WriteEscaped(stream, material.ormMap);
    stream << ",\n    \"roughness\": ";
    WriteEscaped(stream, document.roughnessMap.empty()
        ? material.roughnessMap : document.roughnessMap);
    stream << ",\n    \"metallic\": ";
    WriteEscaped(stream, document.metallicMap.empty()
        ? material.metallicMap : document.metallicMap);
    stream << ",\n    \"ao\": ";
    WriteEscaped(stream, document.aoMap.empty() ? material.aoMap : document.aoMap);
    stream << ",\n    \"emissive\": ";
    WriteEscaped(stream, material.emissiveMap);
    stream << ",\n    \"height\": ";
    WriteEscaped(stream, material.heightMap);
    stream << ",\n    \"specular\": ";
    WriteEscaped(stream, material.specularMap);
    stream << ",\n    \"detailMask\": ";
    WriteEscaped(stream, material.detailMaskMap);
    stream << ",\n    \"detailAlbedo\": ";
    WriteEscaped(stream, material.detailAlbedoMap);
    stream << ",\n    \"detailNormal\": ";
    WriteEscaped(stream, material.detailNormalMap);
    stream << ",\n    \"clearCoatMask\": ";
    WriteEscaped(stream, material.clearCoatMaskMap);
    stream << ",\n    \"clearCoatRoughness\": ";
    WriteEscaped(stream, material.clearCoatRoughnessMap);
    stream << "\n  },\n  \"extended\": {";
    bool firstExtended = true;
    const auto writeFloatField = [&](const char* key, const float value) {
        stream << (firstExtended ? "\n    \"" : ",\n    \"") << key << "\": ";
        firstExtended = false;
        return WriteFloat(stream, value);
    };
    const auto writeBoolField = [&](const char* key, const bool value) {
        stream << (firstExtended ? "\n    \"" : ",\n    \"") << key << "\": "
               << (value ? "true" : "false");
        firstExtended = false;
        return static_cast<bool>(stream);
    };
    const auto writeIntField = [&](const char* key, const int value) {
        stream << (firstExtended ? "\n    \"" : ",\n    \"") << key << "\": " << value;
        firstExtended = false;
        return static_cast<bool>(stream);
    };
    const auto writeVec3Field = [&](const char* key, const Vec3& value) {
        stream << (firstExtended ? "\n    \"" : ",\n    \"") << key << "\": ";
        firstExtended = false;
        return WriteVec3(stream, value);
    };
    if (!writeFloatField("opacity", material.opacity) ||
        !writeFloatField("alphaCutoff", material.alphaCutoff) ||
        !writeIntField("surfaceType", static_cast<int>(material.surfaceType)) ||
        !writeIntField("renderFace", static_cast<int>(material.renderFace)) ||
        !writeBoolField("castShadows", material.castShadows) ||
        !writeBoolField("receiveShadows", material.receiveShadows) ||
        !writeFloatField("emissionIntensity", material.emissionIntensity) ||
        !writeBoolField("emissionEnabled", material.emissionEnabled) ||
        !writeVec3Field("specularColor", material.specularColor) ||
        !writeFloatField("ior", material.ior) ||
        !writeBoolField("specularHighlights", material.specularHighlights) ||
        !writeBoolField("environmentReflections", material.environmentReflections) ||
        !writeIntField("workflow", static_cast<int>(material.workflow)) ||
        !writeIntField("smoothnessSource", static_cast<int>(material.smoothnessSource)) ||
        !writeBoolField("invertSmoothness", material.invertSmoothness) ||
        !writeIntField("aoChannel", material.aoChannel) ||
        !writeIntField("roughnessChannel", material.roughnessChannel) ||
        !writeIntField("metallicChannel", material.metallicChannel) ||
        !writeFloatField("heightScale", material.heightScale) ||
        !writeFloatField("mainTilingU", material.mainTilingU) ||
        !writeFloatField("mainTilingV", material.mainTilingV) ||
        !writeFloatField("mainOffsetU", material.mainOffsetU) ||
        !writeFloatField("mainOffsetV", material.mainOffsetV) ||
        !writeFloatField("emissiveTilingU", material.emissiveTilingU) ||
        !writeFloatField("emissiveTilingV", material.emissiveTilingV) ||
        !writeFloatField("emissiveOffsetU", material.emissiveOffsetU) ||
        !writeFloatField("emissiveOffsetV", material.emissiveOffsetV) ||
        !writeFloatField("detailTilingU", material.detailTilingU) ||
        !writeFloatField("detailTilingV", material.detailTilingV) ||
        !writeFloatField("detailOffsetU", material.detailOffsetU) ||
        !writeFloatField("detailOffsetV", material.detailOffsetV) ||
        !writeBoolField("triplanar", material.triplanar) ||
        !writeFloatField("triplanarSharpness", material.triplanarSharpness) ||
        !writeFloatField("detailNormalScale", material.detailNormalScale) ||
        !writeFloatField("clearCoat", material.clearCoat) ||
        !writeFloatField("clearCoatSmoothness", material.clearCoatSmoothness) ||
        !writeFloatField("anisotropy", material.anisotropy) ||
        !writeFloatField("anisotropyRotation", material.anisotropyRotation) ||
        !writeVec3Field("sheenColor", material.sheenColor) ||
        !writeFloatField("sheenRoughness", material.sheenRoughness) ||
        !writeFloatField("transmission", material.transmission) ||
        !writeFloatField("thickness", material.thickness)) {
        SetError(error, "Material document contains an invalid extended PBR value.");
        return false;
    }
    stream << "\n  }\n}\n";
    if (!stream || stream.str().size() > kMaximumDocumentBytes) {
        SetError(error, "Material document exceeds the 64 MiB size limit.");
        return false;
    }
    output = std::move(stream).str();
    if (error != nullptr) error->clear();
    return true;
}

bool DeserializeMaterial(const std::string_view input, MaterialDocument& document,
                         std::string* error)
{
    if (input.size() > kMaximumDocumentBytes) {
        SetError(error, "Material document exceeds the 64 MiB size limit.");
        return false;
    }
    JsonValue root;
    std::string parseError;
    if (!JsonParser(input).Parse(root, parseError)) {
        SetError(error, "Invalid material JSON: " + parseError);
        return false;
    }
    const auto* object = std::get_if<JsonValue::Object>(&root.value);
    if (object == nullptr) {
        SetError(error, "Material document root must be an object.");
        return false;
    }
    std::string format;
    std::string name;
    if (!ReadString(*object, "format", format) || format != "eg-engine-material" ||
        !ReadString(*object, "name", name) || name.empty()) {
        SetError(error, "Material document has an unsupported format or missing name.");
        return false;
    }
    const JsonValue* versionValue = Find(*object, "version");
    const auto* version = versionValue == nullptr ? nullptr : std::get_if<double>(&versionValue->value);
    if (version == nullptr || (*version != 1.0 && *version != 2.0)) {
        SetError(error, "Unsupported material document version.");
        return false;
    }
    MaterialDocument result;
    result.name = std::move(name);
    if (!ReadVec3(*object, "baseColor", result.material.baseColor) ||
        !ReadFloat(*object, "metallic", result.material.metallic, 0.0F, 1.0F) ||
        !ReadFloat(*object, "roughness", result.material.roughness, 0.0F, 1.0F) ||
        !ReadVec3(*object, "emissive", result.material.emissive) ||
        !ReadFloat(*object, "normalScale", result.material.normalScale, 0.0F,
                   std::numeric_limits<float>::max()) ||
        !ReadFloat(*object, "occlusionStrength", result.material.occlusionStrength, 0.0F, 1.0F) ||
        !IsValidMaterialColor(result.material.baseColor) || !IsValidMaterialEmissive(result.material.emissive)) {
        SetError(error, "Material document contains invalid PBR values.");
        return false;
    }
    const JsonValue* texturesValue = Find(*object, "textures");
    const auto* textures = texturesValue == nullptr
        ? nullptr : std::get_if<JsonValue::Object>(&texturesValue->value);
    if (textures == nullptr ||
        !ReadString(*textures, "albedo", result.material.albedoMap) ||
        !ReadString(*textures, "normal", result.material.normalMap) ||
        !ReadString(*textures, "orm", result.material.ormMap) ||
        !ReadString(*textures, "roughness", result.roughnessMap) ||
        !ReadString(*textures, "metallic", result.metallicMap) ||
        !ReadString(*textures, "ao", result.aoMap) ||
        !ReadString(*textures, "emissive", result.material.emissiveMap)) {
        SetError(error, "Material document is missing one or more texture paths.");
        return false;
    }
    result.material.roughnessMap = result.roughnessMap;
    result.material.metallicMap = result.metallicMap;
    result.material.aoMap = result.aoMap;
    // Extended fields (v2): all optional so v1 documents load with defaults.
    if (!ReadOptionalString(*textures, "height", result.material.heightMap) ||
        !ReadOptionalString(*textures, "specular", result.material.specularMap) ||
        !ReadOptionalString(*textures, "detailMask", result.material.detailMaskMap) ||
        !ReadOptionalString(*textures, "detailAlbedo", result.material.detailAlbedoMap) ||
        !ReadOptionalString(*textures, "detailNormal", result.material.detailNormalMap) ||
        !ReadOptionalString(*textures, "clearCoatMask", result.material.clearCoatMaskMap) ||
        !ReadOptionalString(*textures, "clearCoatRoughness",
                            result.material.clearCoatRoughnessMap)) {
        SetError(error, "Material document contains an invalid extended texture path.");
        return false;
    }
    const JsonValue* extendedValue = Find(*object, "extended");
    if (extendedValue != nullptr) {
        const auto* extended = std::get_if<JsonValue::Object>(&extendedValue->value);
        int surfaceType = static_cast<int>(result.material.surfaceType);
        int renderFace = static_cast<int>(result.material.renderFace);
        int workflow = static_cast<int>(result.material.workflow);
        int smoothnessSource = static_cast<int>(result.material.smoothnessSource);
        int aoChannel = result.material.aoChannel;
        int roughnessChannel = result.material.roughnessChannel;
        int metallicChannel = result.material.metallicChannel;
        const float floatMax = std::numeric_limits<float>::max();
        bool extendedOk = extended != nullptr &&
            ReadOptionalFloat(*extended, "opacity", result.material.opacity, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "alphaCutoff", result.material.alphaCutoff, 0.0F, 1.0F) &&
            ReadOptionalInt(*extended, "surfaceType", surfaceType, 0, 3) &&
            ReadOptionalInt(*extended, "renderFace", renderFace, 0, 2) &&
            ReadOptionalBool(*extended, "castShadows", result.material.castShadows) &&
            ReadOptionalBool(*extended, "receiveShadows", result.material.receiveShadows) &&
            ReadOptionalFloat(*extended, "emissionIntensity",
                              result.material.emissionIntensity, 0.0F, floatMax) &&
            ReadOptionalBool(*extended, "emissionEnabled", result.material.emissionEnabled) &&
            ReadOptionalVec3(*extended, "specularColor", result.material.specularColor) &&
            ReadOptionalFloat(*extended, "ior", result.material.ior, 1.0F, 4.0F) &&
            ReadOptionalBool(*extended, "specularHighlights",
                             result.material.specularHighlights) &&
            ReadOptionalBool(*extended, "environmentReflections",
                             result.material.environmentReflections) &&
            ReadOptionalInt(*extended, "workflow", workflow, 0, 1) &&
            ReadOptionalInt(*extended, "smoothnessSource", smoothnessSource, 0, 2) &&
            ReadOptionalBool(*extended, "invertSmoothness", result.material.invertSmoothness) &&
            ReadOptionalInt(*extended, "aoChannel", aoChannel, -1, 2) &&
            ReadOptionalInt(*extended, "roughnessChannel", roughnessChannel, -1, 2) &&
            ReadOptionalInt(*extended, "metallicChannel", metallicChannel, -1, 2) &&
            ReadOptionalFloat(*extended, "heightScale", result.material.heightScale, 0.0F, 10.0F) &&
            ReadOptionalFloat(*extended, "mainTilingU", result.material.mainTilingU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "mainTilingV", result.material.mainTilingV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "mainOffsetU", result.material.mainOffsetU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "mainOffsetV", result.material.mainOffsetV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "emissiveTilingU", result.material.emissiveTilingU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "emissiveTilingV", result.material.emissiveTilingV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "emissiveOffsetU", result.material.emissiveOffsetU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "emissiveOffsetV", result.material.emissiveOffsetV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "detailTilingU", result.material.detailTilingU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "detailTilingV", result.material.detailTilingV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "detailOffsetU", result.material.detailOffsetU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "detailOffsetV", result.material.detailOffsetV, -10000.0F, 10000.0F) &&
            ReadOptionalBool(*extended, "triplanar", result.material.triplanar) &&
            ReadOptionalFloat(*extended, "triplanarSharpness",
                              result.material.triplanarSharpness, 0.0F, 64.0F) &&
            ReadOptionalFloat(*extended, "detailNormalScale",
                              result.material.detailNormalScale, 0.0F, floatMax) &&
            ReadOptionalFloat(*extended, "clearCoat", result.material.clearCoat, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "clearCoatSmoothness",
                              result.material.clearCoatSmoothness, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "anisotropy", result.material.anisotropy, -1.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "anisotropyRotation",
                              result.material.anisotropyRotation, -3600.0F, 3600.0F) &&
            ReadOptionalVec3(*extended, "sheenColor", result.material.sheenColor) &&
            ReadOptionalFloat(*extended, "sheenRoughness", result.material.sheenRoughness, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "transmission", result.material.transmission, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "thickness", result.material.thickness, 0.0F, 1000.0F);
        if (!extendedOk || !IsValidMaterial(result.material)) {
            SetError(error, "Material document contains invalid extended PBR values.");
            return false;
        }
        result.material.surfaceType = static_cast<SurfaceType>(surfaceType);
        result.material.renderFace = static_cast<RenderFace>(renderFace);
        result.material.workflow = static_cast<MaterialWorkflow>(workflow);
        result.material.smoothnessSource = static_cast<SmoothnessSource>(smoothnessSource);
        result.material.aoChannel = static_cast<std::int8_t>(aoChannel);
        result.material.roughnessChannel = static_cast<std::int8_t>(roughnessChannel);
        result.material.metallicChannel = static_cast<std::int8_t>(metallicChannel);
    }
    document = std::move(result);
    if (error != nullptr) error->clear();
    return true;
}

bool SaveMaterial(const MaterialDocument& material, const std::filesystem::path& path,
                  std::string* error)
{
    std::string contents;
    if (!SerializeMaterial(material, contents, error)) return false;
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        SetError(error, "Could not open material file for writing: " + PathToUtf8(path));
        return false;
    }
    stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    stream.flush();
    if (!stream) {
        SetError(error, "Failed while writing material file: " + PathToUtf8(path));
        return false;
    }
    if (error != nullptr) error->clear();
    return true;
}

bool LoadMaterial(const std::filesystem::path& path, MaterialDocument& material,
                  std::string* error)
{
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
    if (sizeError || fileSize == 0 || fileSize > kMaximumDocumentBytes) {
        SetError(error, sizeError ? "Could not read material file size: " + sizeError.message()
                                  : "Material file is empty or exceeds the 64 MiB limit.");
        return false;
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        SetError(error, "Could not open material file: " + PathToUtf8(path));
        return false;
    }
    std::string contents((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad()) {
        SetError(error, "Failed while reading material file: " + PathToUtf8(path));
        return false;
    }
    return DeserializeMaterial(contents, material, error);
}

bool PackOrmImage(const ImageData* ao, const ImageData* roughness, const ImageData* metallic,
                  const float defaultAo, const float defaultRoughness,
                  const float defaultMetallic, ImageData& output)
{
    const auto validDefault = [](const float value) {
        return std::isfinite(value) && value >= 0.0F && value <= 1.0F;
    };
    if (!validDefault(defaultAo) || !validDefault(defaultRoughness) ||
        !validDefault(defaultMetallic)) return false;
    const ImageData* sources[] = {ao, roughness, metallic};
    const ImageData* dimensions = nullptr;
    for (const ImageData* source : sources) {
        if (source == nullptr) continue;
        if (source->width == 0 || source->height == 0 ||
            static_cast<std::uint64_t>(source->width) * source->height > 64U * 1024U * 1024U ||
            source->rgba.size() != static_cast<std::size_t>(source->width) * source->height * 4U)
            return false;
        if (dimensions != nullptr && (source->width != dimensions->width ||
                                      source->height != dimensions->height)) return false;
        dimensions = source;
    }
    if (dimensions == nullptr) return false;
    ImageData packed;
    packed.width = dimensions->width;
    packed.height = dimensions->height;
    const std::size_t pixelCount = static_cast<std::size_t>(packed.width) * packed.height;
    packed.rgba.resize(pixelCount * 4U);
    const std::uint8_t defaults[] = {
        static_cast<std::uint8_t>(std::lround(defaultAo * 255.0F)),
        static_cast<std::uint8_t>(std::lround(defaultRoughness * 255.0F)),
        static_cast<std::uint8_t>(std::lround(defaultMetallic * 255.0F))};
    for (std::size_t pixel = 0; pixel < pixelCount; ++pixel) {
        for (std::size_t channel = 0; channel < 3; ++channel)
            packed.rgba[pixel * 4U + channel] = sources[channel] == nullptr
                ? defaults[channel] : sources[channel]->rgba[pixel * 4U];
        packed.rgba[pixel * 4U + 3U] = 255;
    }
    output = std::move(packed);
    return true;
}

std::optional<std::uint64_t> PeekSceneFormatVersion(const std::string_view input)
{
    JsonValue root;
    std::string parseError;
    if (!JsonParser(input).Parse(root, parseError))
        return std::nullopt;
    const auto* object = std::get_if<JsonValue::Object>(&root.value);
    if (object == nullptr)
        return std::nullopt;
    const JsonValue* versionValue = Find(*object, "version");
    if (versionValue == nullptr)
        return std::nullopt;
    const auto* version = std::get_if<double>(&versionValue->value);
    if (version == nullptr || !std::isfinite(*version) || std::floor(*version) != *version ||
        *version < 0.0)
        return std::nullopt;
    return static_cast<std::uint64_t>(*version);
}

std::optional<std::uint64_t> ReadSceneFormatVersion(const std::filesystem::path& path)
{
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
    if (sizeError || fileSize > kMaximumDocumentBytes)
        return std::nullopt;
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return std::nullopt;
    std::string document((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad())
        return std::nullopt;
    return PeekSceneFormatVersion(document);
}

bool SaveScene(const Scene& scene, const std::filesystem::path& path, std::string* error)
{
    std::string document;
    if (!SerializeScene(scene, document, error)) return false;
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            SetError(error, "Could not open temporary scene file for writing: " + PathToUtf8(temporary));
            return false;
        }
        stream.write(document.data(), static_cast<std::streamsize>(document.size()));
        stream.flush();
        if (!stream) {
            stream.close();
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            SetError(error, "Failed to write the scene file: " + PathToUtf8(temporary));
            return false;
        }
    }
#ifdef _WIN32
    if (MoveFileExW(temporary.c_str(), path.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0) {
        const DWORD code = GetLastError();
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        SetError(error, "Could not replace the scene file (Windows error " +
                            std::to_string(code) + ").");
        return false;
    }
#else
    std::error_code renameError;
    std::filesystem::rename(temporary, path, renameError);
    if (renameError) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        SetError(error, "Could not replace the scene file: " + renameError.message());
        return false;
    }
#endif
    if (error != nullptr) error->clear();
    return true;
}

bool LoadScene(const std::filesystem::path& path, Scene& scene, std::string* error)
{
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
    if (sizeError) {
        SetError(error, "Could not read scene file size: " + sizeError.message());
        return false;
    }
    if (fileSize > kMaximumDocumentBytes) {
        SetError(error, "Scene file exceeds the 64 MiB size limit.");
        return false;
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        SetError(error, "Could not open scene file: " + PathToUtf8(path));
        return false;
    }
    std::string document((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad()) {
        SetError(error, "Failed while reading the scene file: " + PathToUtf8(path));
        return false;
    }
    return DeserializeScene(document, scene, error);
}

} // namespace eg
