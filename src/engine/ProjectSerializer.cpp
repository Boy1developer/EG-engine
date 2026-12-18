#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/SceneSerializer.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <set>
#include <sstream>
#include <unordered_map>
#include <utility>
#include <variant>

namespace eg {
namespace {

constexpr std::uintmax_t kMaximumProjectDocumentBytes = 256U * 1024U * 1024U;
constexpr std::array<std::string_view, 9> kKnownKeys = {
    "format", "formatVersion", "name", "engineVersion", "created", "modified",
    "activeScene", "scenes", "startupScene"};

struct JsonValue {
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue, std::less<>>;
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> value;
};

// Minimal JSON parser for project manifests. Besides the parsed document it
// records the source text of every top-level value, so unknown keys can be
// preserved verbatim through a load/save round trip.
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

    const std::vector<std::pair<std::string, std::string>>& RootMembers() const
    {
        return m_rootMembers;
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
            SkipWhitespace();
            const std::size_t valueStart = m_position;
            JsonValue item;
            if (!ParseValue(item, depth)) return false;
            if (depth == 1) {
                const std::size_t valueEnd = m_position;
                m_rootMembers.emplace_back(
                    key, std::string(m_input.substr(valueStart, valueEnd - valueStart)));
            }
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
    std::vector<std::pair<std::string, std::string>> m_rootMembers;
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

bool IsKnownKey(const std::string_view key)
{
    return std::find(kKnownKeys.begin(), kKnownKeys.end(), key) != kKnownKeys.end();
}

const JsonValue* Find(const JsonValue::Object& object, const std::string_view key)
{
    const auto found = object.find(key);
    return found == object.end() ? nullptr : &found->second;
}

bool ReadOptionalString(const JsonValue::Object& object, const std::string_view key,
                        std::string& result, std::string* error)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr) {
        result.clear();
        return true;
    }
    const auto* text = std::get_if<std::string>(&value->value);
    if (text == nullptr) {
        SetError(error, "Project manifest field '" + std::string(key) + "' must be a string.");
        return false;
    }
    result = *text;
    return true;
}

// Normalizes scene entries, rejecting invalid or duplicate paths.
bool NormalizeScenes(const std::vector<std::string>& scenes,
                     std::vector<std::string>& normalized, std::string* error)
{
    normalized.clear();
    std::set<std::string> seen;
    for (const std::string& scene : scenes) {
        const std::optional<std::string> path = NormalizeProjectRelativePath(scene);
        if (!path.has_value()) {
            SetError(error, "Scene path '" + scene + "' is not a valid project-relative path.");
            return false;
        }
        if (!seen.insert(*path).second) {
            SetError(error, "Scene path '" + *path + "' is listed more than once.");
            return false;
        }
        normalized.push_back(*path);
    }
    return true;
}

// Scene names are display labels, not paths: they may contain spaces and
// non-ASCII text but no control characters, and they are unique per project.
bool IsValidSceneName(const std::string& name)
{
    if (name.empty() || name.size() > 200)
        return false;
    if (name.front() == ' ' || name.back() == ' ')
        return false;
    for (const unsigned char c : name) {
        if (c < 0x20U || c == 0x7fU)
            return false;
    }
    return true;
}

// Derives a unique display name for a legacy scene path ("scenes/Main.egscene"
// becomes "Main", a second "Main" becomes "Main 2").
std::string UniqueSceneNameFromPath(const std::string& path,
                                    const std::set<std::string>& usedNames)
{
    std::string base = PathToUtf8(Utf8Path(path).stem());
    if (base.empty())
        base = "Scene";
    std::string candidate = base;
    for (int suffix = 2; usedNames.count(candidate) != 0 && suffix < 10000; ++suffix)
        candidate = base + " " + std::to_string(suffix);
    return candidate;
}

std::string UtcNowIso8601()
{
    using namespace std::chrono;
    const auto totalSeconds =
        duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
    const long long days = totalSeconds / 86400;
    const long long daySeconds = totalSeconds % 86400;
    // Civil-from-days conversion (Howard Hinnant's public-domain algorithm).
    const long long z = days + 719468;
    const long long era = z / 146097;
    const long long dayOfEra = z - era * 146097;
    const long long yearOfEra =
        (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
    long long year = yearOfEra + era * 400;
    const long long dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const long long monthPrime = (5 * dayOfYear + 2) / 153;
    const long long day = dayOfYear - (153 * monthPrime + 2) / 5 + 1;
    const long long month = monthPrime < 10 ? monthPrime + 3 : monthPrime - 9;
    year += (month <= 2) ? 1 : 0;
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%04lld-%02lld-%02lldT%02lld:%02lld:%02lldZ", year,
                  month, day, daySeconds / 3600, (daySeconds % 3600) / 60, daySeconds % 60);
    return buffer;
}

std::string RebasingReference(const std::string& reference,
                              const std::filesystem::path& sceneDirectory,
                              const std::filesystem::path& projectRoot)
{
    if (reference.empty())
        return reference;
    const std::filesystem::path stored = Utf8Path(reference);
    const std::filesystem::path absolute =
        stored.is_absolute() ? stored : sceneDirectory / stored;
    const std::optional<std::string> relative =
        MakeProjectRelativePath(projectRoot, absolute);
    return relative.has_value() ? *relative : reference;
}

constexpr std::string Material::* kMaterialPathFields[] = {
    &Material::albedoMap, &Material::normalMap, &Material::ormMap, &Material::roughnessMap,
    &Material::metallicMap, &Material::aoMap, &Material::emissiveMap, &Material::sourceFile,
    &Material::specularMap, &Material::heightMap, &Material::detailMaskMap,
    &Material::detailAlbedoMap, &Material::detailNormalMap, &Material::clearCoatMaskMap,
    &Material::clearCoatRoughnessMap};

std::filesystem::path AbsoluteLexical(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::path absolute = std::filesystem::absolute(path, ec);
    if (ec)
        absolute = path;
    return absolute.lexically_normal();
}

bool FolderContainsManifest(const std::filesystem::path& folder)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec))
        return false;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (!ec && entry.path().extension() == ".egproj")
            return true;
    }
    return false;
}

bool CreateProjectFolders(const std::filesystem::path& folder, std::string* error)
{
    const std::filesystem::path subfolders[] = {folder / "assets" / "models",
                                                folder / "assets" / "materials",
                                                folder / "settings"};
    std::error_code ec;
    for (const auto& subfolder : subfolders) {
        std::filesystem::create_directories(subfolder, ec);
        if (ec) {
            SetError(error, "Could not create project folder " + PathToUtf8(subfolder) + ": " +
                                ec.message());
            return false;
        }
    }
    return true;
}

std::filesystem::path UniqueChildPath(const std::filesystem::path& directory,
                                      const std::filesystem::path& desiredName)
{
    std::error_code ec;
    std::filesystem::path candidate = directory / desiredName;
    if (!std::filesystem::exists(candidate, ec))
        return candidate;
    const std::string stem = PathToUtf8(desiredName.stem());
    const std::string extension = PathToUtf8(desiredName.extension());
    for (int suffix = 2; suffix < 10000; ++suffix) {
        candidate = directory / Utf8Path(stem + " " + std::to_string(suffix) + extension);
        if (!std::filesystem::exists(candidate, ec))
            return candidate;
    }
    return candidate;
}

bool WriteTextFileAtomically(const std::filesystem::path& target, const std::string& contents,
                             std::string* error, const char* description)
{
    std::error_code ec;
    const std::filesystem::path parent = target.parent_path();
    if (!parent.empty() && !std::filesystem::exists(parent, ec)) {
        ec.clear();
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            SetError(error, std::string("Could not create folder ") + PathToUtf8(parent) + ": " +
                                ec.message());
            return false;
        }
    }

    std::filesystem::path temporary = target;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            SetError(error, std::string("Could not open temporary ") + description +
                                " file for writing: " + PathToUtf8(temporary));
            return false;
        }
        stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        stream.flush();
        if (!stream) {
            stream.close();
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            SetError(error, std::string("Failed to write ") + description +
                                " file: " + PathToUtf8(temporary));
            return false;
        }
    }

    std::filesystem::path backup = target;
    backup += ".bak";
    bool haveBackup = false;
    if (std::filesystem::exists(target, ec)) {
        ec.clear();
        std::error_code ignored;
        std::filesystem::remove(backup, ignored);
        std::filesystem::rename(target, backup, ec);
        if (ec) {
            std::filesystem::remove(temporary, ignored);
            SetError(error, std::string("Could not set aside the previous ") + description +
                                " file " + PathToUtf8(target) + ": " + ec.message());
            return false;
        }
        haveBackup = true;
    }

    std::filesystem::rename(temporary, target, ec);
    if (ec) {
        std::error_code ignored;
        if (haveBackup)
            std::filesystem::rename(backup, target, ignored);
        std::filesystem::remove(temporary, ignored);
        SetError(error, std::string("Could not replace ") + description + " file " +
                            PathToUtf8(target) + ": " + ec.message());
        return false;
    }

    if (error != nullptr) error->clear();
    return true;
}

bool WriteFloat(std::ostream& stream, const float value)
{
    if (!std::isfinite(value))
        return false;
    stream << std::setprecision(std::numeric_limits<float>::max_digits10) << value;
    return static_cast<bool>(stream);
}

bool WriteVec3(std::ostream& stream, const Vec3& value)
{
    stream.put('[');
    if (!WriteFloat(stream, value.x))
        return false;
    stream.put(',');
    if (!WriteFloat(stream, value.y))
        return false;
    stream.put(',');
    if (!WriteFloat(stream, value.z))
        return false;
    stream.put(']');
    return static_cast<bool>(stream);
}

bool ReadVec3Value(const JsonValue& value, Vec3& result)
{
    const auto* array = std::get_if<JsonValue::Array>(&value.value);
    if (array == nullptr || array->size() != 3)
        return false;
    float components[3] = {};
    for (std::size_t index = 0; index < 3; ++index) {
        const auto* number = std::get_if<double>(&(*array)[index].value);
        if (number == nullptr || !std::isfinite(*number))
            return false;
        components[index] = static_cast<float>(*number);
    }
    result = {components[0], components[1], components[2]};
    return true;
}

void RebaseMaterialPaths(Material& material, const std::filesystem::path& sceneDirectory,
                         const std::filesystem::path& projectRoot)
{
    for (std::string Material::* field : kMaterialPathFields)
        material.*field = RebasingReference(material.*field, sceneDirectory, projectRoot);
}

void RebaseObjectPaths(SceneObject& object, const std::filesystem::path& sceneDirectory,
                       const std::filesystem::path& projectRoot)
{
    object.modelPath = RebasingReference(object.modelPath, sceneDirectory, projectRoot);
    RebaseMaterialPaths(object.material, sceneDirectory, projectRoot);
    for (Material& slot : object.materialSlots)
        RebaseMaterialPaths(slot, sceneDirectory, projectRoot);
}

} // namespace

bool SerializeProject(const Project& project, std::string& output, std::string* error)
{
    std::set<std::string> seenNames;
    for (const ProjectScene& scene : project.scenes) {
        if (!scene.legacyPath.empty()) {
            SetError(error, "Scene '" + scene.name + "' still points at the legacy file '" +
                                scene.legacyPath + "'; open the project first so it migrates.");
            return false;
        }
        if (!IsValidSceneName(scene.name)) {
            SetError(error, "Scene name '" + scene.name +
                                "' is empty, too long, or contains control characters.");
            return false;
        }
        if (!seenNames.insert(scene.name).second) {
            SetError(error, "Scene name '" + scene.name + "' is used more than once.");
            return false;
        }
        if (scene.document.empty()) {
            SetError(error, "Scene '" + scene.name + "' has no scene document.");
            return false;
        }
    }
    if (!project.scenes.empty() && project.activeScene >= project.scenes.size()) {
        SetError(error, "activeScene index " + std::to_string(project.activeScene) +
                            " is outside the scene list.");
        return false;
    }

    for (const auto& [key, raw] : project.extensionFields) {
        if (IsKnownKey(key)) {
            SetError(error, "Extension field '" + key + "' shadows a known manifest key.");
            return false;
        }
        JsonValue value;
        std::string parseError;
        if (!JsonParser(raw).Parse(value, parseError)) {
            SetError(error, "Extension field '" + key + "' is not valid JSON: " + parseError);
            return false;
        }
    }

    std::ostringstream stream;
    bool firstField = true;
    const auto beginField = [&]() {
        stream << (firstField ? "{\n" : ",\n") << "  ";
        firstField = false;
    };

    beginField();
    stream << "\"format\": \"egproject\"";
    beginField();
    stream << "\"formatVersion\": " << kCurrentProjectFormatVersion;
    if (!project.name.empty()) {
        beginField();
        stream << "\"name\": ";
        WriteEscaped(stream, project.name);
    }
    if (!project.engineVersion.empty()) {
        beginField();
        stream << "\"engineVersion\": ";
        WriteEscaped(stream, project.engineVersion);
    }
    if (!project.created.empty()) {
        beginField();
        stream << "\"created\": ";
        WriteEscaped(stream, project.created);
    }
    if (!project.modified.empty()) {
        beginField();
        stream << "\"modified\": ";
        WriteEscaped(stream, project.modified);
    }
    if (!project.scenes.empty()) {
        beginField();
        stream << "\"activeScene\": " << project.activeScene;
    }

    beginField();
    stream << "\"scenes\": ";
    if (project.scenes.empty()) {
        stream << "[]";
    } else {
        stream << "[\n";
        for (std::size_t i = 0; i < project.scenes.size(); ++i) {
            const ProjectScene& scene = project.scenes[i];
            stream << "    {\n      \"name\": ";
            WriteEscaped(stream, scene.name);
            stream << ",\n      \"document\": ";
            WriteEscaped(stream, scene.document);
            stream << "\n    }";
            if (i + 1 < project.scenes.size())
                stream << ",";
            stream << "\n";
        }
        stream << "  ]";
    }

    for (const auto& [key, raw] : project.extensionFields) {
        beginField();
        WriteEscaped(stream, key);
        stream << ": " << raw;
    }

    stream << "\n}\n";
    if (!stream) {
        SetError(error, "Failed while writing the project manifest.");
        return false;
    }
    output = stream.str();
    if (error != nullptr) error->clear();
    return true;
}

bool DeserializeProject(const std::string_view input, Project& project, std::string* error)
{
    JsonParser parser(input);
    JsonValue root;
    std::string parseError;
    if (!parser.Parse(root, parseError)) {
        SetError(error, "Invalid project manifest JSON: " + parseError);
        return false;
    }
    const auto* object = std::get_if<JsonValue::Object>(&root.value);
    if (object == nullptr) {
        SetError(error, "Project manifest root must be a JSON object.");
        return false;
    }

    std::string format;
    if (!ReadOptionalString(*object, "format", format, error))
        return false;
    if (format != "egproject") {
        SetError(error, "File is not an EG Engine project manifest.");
        return false;
    }

    const JsonValue* versionValue = Find(*object, "formatVersion");
    const auto* versionNumber =
        versionValue == nullptr ? nullptr : std::get_if<double>(&versionValue->value);
    if (versionNumber == nullptr) {
        SetError(error, "Project manifest is missing a numeric formatVersion.");
        return false;
    }
    const double version = *versionNumber;
    if (std::floor(version) != version ||
        (version != 1.0 && version != static_cast<double>(kCurrentProjectFormatVersion))) {
        if (version > static_cast<double>(kCurrentProjectFormatVersion) &&
            std::floor(version) == version) {
            SetError(error, "Project manifest format version " +
                                std::to_string(static_cast<long long>(version)) +
                                " was created by a newer EG Engine (this build supports version " +
                                std::to_string(kCurrentProjectFormatVersion) + ").");
        } else {
            SetError(error, "Unsupported project manifest format version.");
        }
        return false;
    }
    // Version 1 lists scene files by path; version 2 embeds each scene.
    const bool legacyManifest = version == 1.0;

    Project result;
    if (!ReadOptionalString(*object, "name", result.name, error) ||
        !ReadOptionalString(*object, "engineVersion", result.engineVersion, error) ||
        !ReadOptionalString(*object, "created", result.created, error) ||
        !ReadOptionalString(*object, "modified", result.modified, error))
        return false;

    const JsonValue* scenesValue = Find(*object, "scenes");
    if (scenesValue != nullptr) {
        const auto* entries = std::get_if<JsonValue::Array>(&scenesValue->value);
        if (entries == nullptr) {
            SetError(error, legacyManifest
                                ? "Project manifest field 'scenes' must be an array of strings."
                                : "Project manifest field 'scenes' must be an array of scene "
                                  "objects.");
            return false;
        }
        if (legacyManifest) {
            std::vector<std::string> rawScenes;
            rawScenes.reserve(entries->size());
            for (const JsonValue& entry : *entries) {
                const auto* text = std::get_if<std::string>(&entry.value);
                if (text == nullptr) {
                    SetError(error,
                             "Project manifest field 'scenes' must be an array of strings.");
                    return false;
                }
                rawScenes.push_back(*text);
            }
            std::vector<std::string> normalized;
            if (!NormalizeScenes(rawScenes, normalized, error))
                return false;
            std::set<std::string> usedNames;
            for (const std::string& path : normalized) {
                ProjectScene sceneEntry;
                sceneEntry.name = UniqueSceneNameFromPath(path, usedNames);
                usedNames.insert(sceneEntry.name);
                sceneEntry.legacyPath = path;
                result.scenes.push_back(std::move(sceneEntry));
            }
        } else {
            std::set<std::string> usedNames;
            for (const JsonValue& entry : *entries) {
                const auto* entryObject = std::get_if<JsonValue::Object>(&entry.value);
                if (entryObject == nullptr) {
                    SetError(error, "Every project scene must be a JSON object.");
                    return false;
                }
                const JsonValue* nameValue = Find(*entryObject, "name");
                const JsonValue* documentValue = Find(*entryObject, "document");
                const auto* nameText =
                    nameValue == nullptr ? nullptr : std::get_if<std::string>(&nameValue->value);
                const auto* documentText = documentValue == nullptr
                                               ? nullptr
                                               : std::get_if<std::string>(&documentValue->value);
                if (nameText == nullptr || documentText == nullptr) {
                    SetError(error,
                             "Every project scene needs a string 'name' and a string "
                             "'document'.");
                    return false;
                }
                ProjectScene sceneEntry;
                sceneEntry.name = *nameText;
                sceneEntry.document = *documentText;
                if (!IsValidSceneName(sceneEntry.name)) {
                    SetError(error, "Scene name '" + sceneEntry.name +
                                        "' is empty, too long, or contains control "
                                        "characters.");
                    return false;
                }
                if (!usedNames.insert(sceneEntry.name).second) {
                    SetError(error, "Scene name '" + sceneEntry.name +
                                        "' is used more than once.");
                    return false;
                }
                if (sceneEntry.document.empty()) {
                    SetError(error, "Scene '" + sceneEntry.name + "' has no scene document.");
                    return false;
                }
                result.scenes.push_back(std::move(sceneEntry));
            }
        }
    }

    if (legacyManifest) {
        std::string startupScene;
        if (!ReadOptionalString(*object, "startupScene", startupScene, error))
            return false;
        if (!startupScene.empty()) {
            const std::optional<std::string> normalized =
                NormalizeProjectRelativePath(startupScene);
            if (!normalized.has_value()) {
                SetError(error, "startupScene '" + startupScene +
                                    "' is not a valid project-relative path.");
                return false;
            }
            bool found = false;
            for (std::size_t index = 0; index < result.scenes.size(); ++index) {
                if (result.scenes[index].legacyPath == *normalized) {
                    result.activeScene = index;
                    found = true;
                    break;
                }
            }
            if (!found) {
                SetError(error, "startupScene '" + *normalized + "' is not listed in scenes.");
                return false;
            }
        }
    } else {
        const JsonValue* activeValue = Find(*object, "activeScene");
        if (activeValue != nullptr) {
            const auto* activeNumber = std::get_if<double>(&activeValue->value);
            if (activeNumber == nullptr || *activeNumber < 0.0 ||
                std::floor(*activeNumber) != *activeNumber) {
                SetError(error, "Project manifest field 'activeScene' must be a whole "
                                "number.");
                return false;
            }
            const auto index = static_cast<std::size_t>(*activeNumber);
            if (!result.scenes.empty() && index >= result.scenes.size()) {
                SetError(error, "Project manifest field 'activeScene' points outside the "
                                "scene list.");
                return false;
            }
            result.activeScene = index;
        }
    }

    for (const auto& [key, raw] : parser.RootMembers()) {
        if (!IsKnownKey(key))
            result.extensionFields[key] = raw;
    }

    project = std::move(result);
    if (error != nullptr) error->clear();
    return true;
}

std::string CurrentUtcTimestamp()
{
    return UtcNowIso8601();
}

bool CreateProject(const std::filesystem::path& manifestPath, Project& project, std::string* error)
{
    if (manifestPath.empty()) {
        SetError(error, "Project file path is empty.");
        return false;
    }
    std::error_code ec;
    std::filesystem::path manifest =
        std::filesystem::absolute(manifestPath, ec).lexically_normal();
    if (ec)
        manifest = manifestPath;
    if (PathToUtf8(manifest.extension()) != ".egproj") {
        SetError(error, "Project file must end in .egproj: " + PathToUtf8(manifest));
        return false;
    }
    const std::string projectName = PathToUtf8(manifest.stem());
    if (!IsSafeProjectFileName(projectName)) {
        SetError(error, "Project name '" + projectName + "' is not a safe file name.");
        return false;
    }
    {
        std::error_code existsError;
        if (std::filesystem::exists(manifest, existsError)) {
            SetError(error, "Project file already exists: " + PathToUtf8(manifest) + ".");
            return false;
        }
    }
    const std::filesystem::path folder = manifest.parent_path();
    if (!CreateProjectFolders(folder, error))
        return false;

    Scene emptyScene;
    std::string document;
    if (!SerializeScene(emptyScene, document, error))
        return false;

    Project created;
    created.rootPath = folder;
    created.manifestPath = manifest;
    created.name = projectName;
    created.engineVersion = std::string(kEngineVersion);
    created.created = UtcNowIso8601();
    created.modified = created.created;
    created.activeScene = 0;
    created.scenes = {{"Scene 1", std::move(document), {}}};
    if (!SaveProject(created, error))
        return false;

    project = std::move(created);
    if (error != nullptr) error->clear();
    return true;
}

bool SaveProject(const Project& project, std::string* error)
{
    if (project.manifestPath.empty()) {
        SetError(error, "Project has no manifest path to save to.");
        return false;
    }
    std::string document;
    if (!SerializeProject(project, document, error))
        return false;

    const std::filesystem::path target = project.manifestPath;
    std::error_code fileError;
    const std::filesystem::path parent = target.parent_path();
    if (!parent.empty() && !std::filesystem::exists(parent, fileError)) {
        fileError.clear();
        std::filesystem::create_directories(parent, fileError);
        if (fileError) {
            SetError(error, "Could not create the project folder " + PathToUtf8(parent) +
                                ": " + fileError.message());
            return false;
        }
    }

    std::filesystem::path temporary = target;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            SetError(error, "Could not open the temporary manifest file for writing: " +
                                PathToUtf8(temporary));
            return false;
        }
        stream.write(document.data(), static_cast<std::streamsize>(document.size()));
        stream.flush();
        if (!stream) {
            stream.close();
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            SetError(error, "Failed to write the manifest file: " + PathToUtf8(temporary));
            return false;
        }
    }

    // Keep the previous manifest as .bak, then move the new file into place.
    // Both renames target a name that does not exist yet, which keeps the
    // replace step portable without platform-specific APIs.
    std::filesystem::path backup = target;
    backup += ".bak";
    bool haveBackup = false;
    if (std::filesystem::exists(target, fileError)) {
        fileError.clear();
        std::error_code ignored;
        std::filesystem::remove(backup, ignored);
        std::filesystem::rename(target, backup, fileError);
        if (fileError) {
            std::filesystem::remove(temporary, ignored);
            SetError(error, "Could not set aside the previous manifest " + PathToUtf8(target) +
                                ": " + fileError.message());
            return false;
        }
        haveBackup = true;
    }

    std::filesystem::rename(temporary, target, fileError);
    if (fileError) {
        std::error_code ignored;
        if (haveBackup)
            std::filesystem::rename(backup, target, ignored);
        std::filesystem::remove(temporary, ignored);
        SetError(error, "Could not replace the manifest file " + PathToUtf8(target) + ": " +
                            fileError.message());
        return false;
    }

    if (error != nullptr) error->clear();
    return true;
}

bool LoadProject(const std::filesystem::path& manifestPath, Project& project, std::string* error)
{
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(manifestPath, sizeError);
    if (sizeError) {
        SetError(error, "Could not read project manifest size: " + sizeError.message());
        return false;
    }
    if (fileSize == 0 || fileSize > kMaximumProjectDocumentBytes) {
        SetError(error, "Project manifest is empty or exceeds the 256 MiB limit.");
        return false;
    }
    std::ifstream stream(manifestPath, std::ios::binary);
    if (!stream) {
        SetError(error, "Could not open project manifest: " + PathToUtf8(manifestPath));
        return false;
    }
    std::string document((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad()) {
        SetError(error, "Failed while reading the project manifest: " + PathToUtf8(manifestPath));
        return false;
    }

    Project loaded;
    if (!DeserializeProject(document, loaded, error))
        return false;
    loaded.manifestPath = manifestPath;
    loaded.rootPath = manifestPath.parent_path();
    if (loaded.rootPath.empty())
        loaded.rootPath = ".";

    // Version 1 projects list scene files by path. Read them once so the
    // in-memory project always carries its scenes, and let the next save
    // upgrade the manifest to version 2.
    for (ProjectScene& sceneEntry : loaded.scenes) {
        if (sceneEntry.legacyPath.empty())
            continue;
        const std::filesystem::path legacy = Utf8Path(sceneEntry.legacyPath);
        const std::filesystem::path absolute =
            legacy.is_absolute() ? legacy : loaded.rootPath / legacy;
        Scene legacyScene;
        std::string loadError;
        if (!LoadScene(absolute, legacyScene, &loadError)) {
            SetError(error, "Could not read the scene '" + sceneEntry.legacyPath +
                                "' of project '" + PathToUtf8(manifestPath) + "': " + loadError);
            return false;
        }
        if (ReadSceneFormatVersion(absolute).value_or(9) < 9)
            RebaseScenePathsToProjectRoot(legacyScene, absolute.parent_path(), loaded.rootPath);
        if (!SerializeScene(legacyScene, sceneEntry.document, &loadError)) {
            SetError(error, "Could not upgrade the scene '" + sceneEntry.legacyPath +
                                "': " + loadError);
            return false;
        }
        sceneEntry.legacyPath.clear();
    }
    project = std::move(loaded);
    if (error != nullptr) error->clear();
    return true;
}

void RebaseScenePathsToProjectRoot(Scene& scene, const std::filesystem::path& sceneDirectory,
                                   const std::filesystem::path& projectRoot)
{
    for (SceneObject& object : scene.Objects())
        RebaseObjectPaths(object, sceneDirectory, projectRoot);
    for (ObjectTemplate& objectTemplate : scene.Templates())
        RebaseObjectPaths(objectTemplate.prototype, sceneDirectory, projectRoot);
}

bool SerializeEditorSettings(const EditorSettings& settings, std::string& output,
                             std::string* error)
{
    std::string lastScene;
    if (!settings.lastScene.empty()) {
        const auto normalized = NormalizeProjectRelativePath(settings.lastScene);
        if (!normalized.has_value()) {
            SetError(error, "Editor settings lastScene '" + settings.lastScene +
                                "' is not a valid project-relative path.");
            return false;
        }
        lastScene = *normalized;
    }

    std::ostringstream stream;
    bool firstField = true;
    const auto beginField = [&]() {
        stream << (firstField ? "{\n" : ",\n") << "  ";
        firstField = false;
    };

    beginField();
    stream << "\"format\": \"egeditor-settings\"";
    beginField();
    stream << "\"version\": 1";
    if (settings.hasCamera) {
        beginField();
        stream << "\"camera\": {\"position\": ";
        if (!WriteVec3(stream, settings.cameraPosition)) {
            SetError(error, "Editor settings camera position is not finite.");
            return false;
        }
        stream << ", \"forward\": ";
        if (!WriteVec3(stream, settings.cameraForward)) {
            SetError(error, "Editor settings camera forward is not finite.");
            return false;
        }
        stream << ", \"pivot\": ";
        if (!WriteVec3(stream, settings.cameraPivot)) {
            SetError(error, "Editor settings camera pivot is not finite.");
            return false;
        }
        stream.put('}');
    }
    beginField();
    stream << "\"showGrid\": " << (settings.showGrid ? "true" : "false");
    beginField();
    stream << "\"snapEnabled\": " << (settings.snapEnabled ? "true" : "false");
    beginField();
    stream << "\"mouseToEvents\": " << (settings.mouseToEvents ? "true" : "false");
    beginField();
    stream << "\"gizmoMode\": ";
    WriteEscaped(stream, settings.gizmoMode);
    if (!lastScene.empty()) {
        beginField();
        stream << "\"lastScene\": ";
        WriteEscaped(stream, lastScene);
    }
    if (!settings.lastSceneName.empty()) {
        if (!IsValidSceneName(settings.lastSceneName)) {
            SetError(error, "Editor settings lastSceneName '" + settings.lastSceneName +
                                "' is empty, too long, or contains control characters.");
            return false;
        }
        beginField();
        stream << "\"lastSceneName\": ";
        WriteEscaped(stream, settings.lastSceneName);
    }
    stream << "\n}\n";
    if (!stream) {
        SetError(error, "Failed while writing editor settings.");
        return false;
    }
    output = stream.str();
    if (error != nullptr) error->clear();
    return true;
}

bool DeserializeEditorSettings(const std::string_view input, EditorSettings& settings,
                               std::string* error)
{
    JsonParser parser(input);
    JsonValue root;
    std::string parseError;
    if (!parser.Parse(root, parseError)) {
        SetError(error, "Invalid editor settings JSON: " + parseError);
        return false;
    }
    const auto* object = std::get_if<JsonValue::Object>(&root.value);
    if (object == nullptr) {
        SetError(error, "Editor settings root must be a JSON object.");
        return false;
    }

    std::string format;
    if (!ReadOptionalString(*object, "format", format, error))
        return false;
    if (format != "egeditor-settings") {
        SetError(error, "File is not an EG Engine editor settings document.");
        return false;
    }

    const JsonValue* versionValue = Find(*object, "version");
    const auto* versionNumber =
        versionValue == nullptr ? nullptr : std::get_if<double>(&versionValue->value);
    if (versionNumber == nullptr) {
        SetError(error, "Editor settings are missing a numeric version.");
        return false;
    }
    if (*versionNumber != 1.0) {
        SetError(error, "Unsupported editor settings version.");
        return false;
    }

    EditorSettings result;
    const auto readBool = [&](const std::string_view key, bool& target) {
        const JsonValue* value = Find(*object, key);
        if (value == nullptr)
            return true;
        const auto* flag = std::get_if<bool>(&value->value);
        if (flag == nullptr) {
            SetError(error, "Editor settings field '" + std::string(key) +
                                "' must be a boolean.");
            return false;
        }
        target = *flag;
        return true;
    };
    if (!readBool("showGrid", result.showGrid) || !readBool("snapEnabled", result.snapEnabled) ||
        !readBool("mouseToEvents", result.mouseToEvents))
        return false;

    std::string gizmoMode;
    if (!ReadOptionalString(*object, "gizmoMode", gizmoMode, error))
        return false;
    if (!gizmoMode.empty()) {
        if (gizmoMode != "hand" && gizmoMode != "translate" && gizmoMode != "rotate" &&
            gizmoMode != "scale" && gizmoMode != "universal") {
            SetError(error, "Editor settings gizmoMode '" + gizmoMode + "' is not supported.");
            return false;
        }
        result.gizmoMode = gizmoMode;
    }

    std::string lastScene;
    if (!ReadOptionalString(*object, "lastScene", lastScene, error))
        return false;
    if (!lastScene.empty()) {
        const auto normalized = NormalizeProjectRelativePath(lastScene);
        if (!normalized.has_value()) {
            SetError(error, "Editor settings lastScene '" + lastScene +
                                "' is not a valid project-relative path.");
            return false;
        }
        result.lastScene = *normalized;
    }

    std::string lastSceneName;
    if (!ReadOptionalString(*object, "lastSceneName", lastSceneName, error))
        return false;
    if (!lastSceneName.empty()) {
        if (!IsValidSceneName(lastSceneName)) {
            SetError(error, "Editor settings lastSceneName '" + lastSceneName +
                                "' is empty, too long, or contains control characters.");
            return false;
        }
        result.lastSceneName = lastSceneName;
    }

    const JsonValue* cameraValue = Find(*object, "camera");
    if (cameraValue != nullptr) {
        const auto* camera = std::get_if<JsonValue::Object>(&cameraValue->value);
        if (camera == nullptr) {
            SetError(error, "Editor settings field 'camera' must be an object.");
            return false;
        }
        const auto readCameraVec3 = [&](const std::string_view key, Vec3& target) {
            const JsonValue* value = Find(*camera, key);
            if (value == nullptr || !ReadVec3Value(*value, target)) {
                SetError(error, "Editor settings camera field '" + std::string(key) +
                                    "' must be an array of three numbers.");
                return false;
            }
            return true;
        };
        if (!readCameraVec3("position", result.cameraPosition) ||
            !readCameraVec3("forward", result.cameraForward) ||
            !readCameraVec3("pivot", result.cameraPivot))
            return false;
        result.hasCamera = true;
    }

    settings = std::move(result);
    if (error != nullptr) error->clear();
    return true;
}

bool SaveEditorSettings(const EditorSettings& settings, const std::filesystem::path& path,
                        std::string* error)
{
    std::string document;
    if (!SerializeEditorSettings(settings, document, error))
        return false;
    return WriteTextFileAtomically(path, document, error, "editor settings");
}

bool LoadEditorSettings(const std::filesystem::path& path, EditorSettings& settings,
                        std::string* error)
{
    constexpr std::uintmax_t kMaximumSettingsBytes = 1024U * 1024U;
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
    if (sizeError) {
        SetError(error, "Could not read editor settings size: " + sizeError.message());
        return false;
    }
    if (fileSize == 0 || fileSize > kMaximumSettingsBytes) {
        SetError(error, "Editor settings file is empty or exceeds the 1 MiB limit.");
        return false;
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        SetError(error, "Could not open editor settings file: " + PathToUtf8(path));
        return false;
    }
    std::string document((std::istreambuf_iterator<char>(stream)),
                         std::istreambuf_iterator<char>());
    if (stream.bad()) {
        SetError(error, "Failed while reading editor settings file: " + PathToUtf8(path));
        return false;
    }
    return DeserializeEditorSettings(document, settings, error);
}

bool ConvertSceneFileToProject(const std::filesystem::path& sceneFile,
                               const std::filesystem::path& destinationFolder, Project& project,
                               std::string* error)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sceneFile, ec)) {
        SetError(error, "Scene file does not exist: " + PathToUtf8(sceneFile));
        return false;
    }
    const std::filesystem::path sourceAbsolute = AbsoluteLexical(sceneFile);
    const std::filesystem::path destination = AbsoluteLexical(destinationFolder);
    if (IsPathInsideDirectory(destination, sourceAbsolute)) {
        SetError(error, "The scene file is already inside the destination folder.");
        return false;
    }
    const std::string folderName = PathToUtf8(destination.filename());
    if (!IsSafeProjectFileName(folderName)) {
        SetError(error, "Project folder name '" + folderName + "' is not a safe file name.");
        return false;
    }
    if (FolderContainsManifest(destination)) {
        SetError(error, "Destination folder already contains a project manifest: " +
                            PathToUtf8(destination) + ".");
        return false;
    }
    const bool destinationExisted = std::filesystem::exists(destination, ec);
    ec.clear();
    if (destinationExisted && !std::filesystem::is_directory(destination, ec)) {
        ec.clear();
        SetError(error, "Destination exists and is not a folder: " + PathToUtf8(destination));
        return false;
    }

    Scene scene;
    if (!LoadScene(sourceAbsolute, scene, error))
        return false;

    const auto abortConversion = [&]() {
        if (!destinationExisted) {
            std::error_code ignored;
            std::filesystem::remove_all(destination, ignored);
        }
        return false;
    };

    if (!CreateProjectFolders(destination, error))
        return abortConversion();

    const std::filesystem::path sourceDirectory = sourceAbsolute.parent_path();
    const std::filesystem::path modelsDirectory = destination / "assets" / "models";
    const std::filesystem::path texturesDirectory = modelsDirectory / "textures";
    std::filesystem::create_directories(texturesDirectory, ec);
    if (ec) {
        SetError(error, "Could not create the textures folder " + PathToUtf8(texturesDirectory) +
                            ": " + ec.message());
        return abortConversion();
    }

    const auto copyInto =
        [&](const std::filesystem::path& resolved,
            const std::filesystem::path& directory) -> std::optional<std::string> {
        const std::filesystem::path target = UniqueChildPath(directory, resolved.filename());
        std::error_code copyError;
        std::filesystem::copy_file(resolved, target, copyError);
        if (copyError)
            return std::nullopt;
        return MakeProjectRelativePath(destination, target);
    };

    const auto resolveTexture =
        [&](const Material& material,
            const std::string& reference) -> std::optional<std::filesystem::path> {
        const std::filesystem::path stored = Utf8Path(reference);
        if (stored.is_absolute())
            return stored;
        if (!material.sourceFile.empty()) {
            std::filesystem::path source = Utf8Path(material.sourceFile);
            if (!source.is_absolute())
                source = sourceDirectory / source;
            const std::filesystem::path beside = source.parent_path() / stored;
            std::error_code existsError;
            if (std::filesystem::is_regular_file(beside, existsError))
                return beside;
        }
        return sourceDirectory / stored;
    };

    const auto convertMaterial = [&](Material& material) -> bool {
        bool allCopied = true;
        for (std::string Material::* field : kMaterialPathFields) {
            if (field == &Material::sourceFile)
                continue;
            std::string& reference = material.*field;
            if (reference.empty())
                continue;
            const auto resolved = resolveTexture(material, reference);
            std::error_code existsError;
            if (!resolved.has_value() ||
                !std::filesystem::is_regular_file(*resolved, existsError)) {
                allCopied = false;
                continue;
            }
            const auto copied = copyInto(*resolved, texturesDirectory);
            if (!copied.has_value()) {
                SetError(error, "Could not copy texture " + PathToUtf8(*resolved) + " into " +
                                    PathToUtf8(texturesDirectory) + ".");
                return false;
            }
            reference = *copied;
        }
        if (allCopied)
            material.sourceFile.clear();
        return true;
    };

    const auto convertObject = [&](SceneObject& object) -> bool {
        if (!object.modelPath.empty()) {
            std::filesystem::path resolved = Utf8Path(object.modelPath);
            if (!resolved.is_absolute())
                resolved = sourceDirectory / resolved;
            std::error_code existsError;
            if (std::filesystem::is_regular_file(resolved, existsError)) {
                const auto copied = copyInto(resolved, modelsDirectory);
                if (!copied.has_value()) {
                    SetError(error, "Could not copy model " + PathToUtf8(resolved) + " into " +
                                        PathToUtf8(modelsDirectory) + ".");
                    return false;
                }
                object.modelPath = *copied;
            }
        }
        if (!convertMaterial(object.material))
            return false;
        for (Material& slot : object.materialSlots) {
            if (!convertMaterial(slot))
                return false;
        }
        return true;
    };

    for (SceneObject& object : scene.Objects()) {
        if (!convertObject(object))
            return abortConversion();
    }
    for (ObjectTemplate& objectTemplate : scene.Templates()) {
        if (!convertObject(objectTemplate.prototype))
            return abortConversion();
    }

    std::string sceneDocument;
    if (!SerializeScene(scene, sceneDocument, error))
        return abortConversion();

    Project created;
    created.rootPath = destination;
    created.manifestPath = destination / Utf8Path(folderName + ".egproj");
    created.name = folderName;
    created.engineVersion = std::string(kEngineVersion);
    created.created = UtcNowIso8601();
    created.modified = created.created;
    created.activeScene = 0;
    std::string sceneName = PathToUtf8(sourceAbsolute.stem());
    if (sceneName.empty())
        sceneName = "Scene 1";
    created.scenes = {{std::move(sceneName), std::move(sceneDocument), {}}};
    if (!SaveProject(created, error))
        return abortConversion();

    project = std::move(created);
    if (error != nullptr) error->clear();
    return true;
}

bool CopySceneAssetsToDirectory(Scene& scene, const std::filesystem::path& sourceDirectory,
                                const std::filesystem::path& destinationDirectory,
                                std::string* error)
{
    const std::filesystem::path sourceDir = AbsoluteLexical(sourceDirectory);
    const std::filesystem::path destinationDir = AbsoluteLexical(destinationDirectory);
    if (sourceDir == destinationDir) {
        // Saving in place: every relative reference already resolves here.
        if (error != nullptr) error->clear();
        return true;
    }
    const std::filesystem::path modelsDirectory = destinationDir / "assets" / "models";
    const std::filesystem::path texturesDirectory = modelsDirectory / "textures";

    // One copy per source file, however many objects/materials reference it.
    std::unordered_map<std::string, std::string> copiedBySource;
    const auto copyInto =
        [&](const std::filesystem::path& resolved,
            const std::filesystem::path& directory) -> std::optional<std::string> {
        const std::string key = PathToUtf8(AbsoluteLexical(resolved));
        if (const auto found = copiedBySource.find(key); found != copiedBySource.end())
            return found->second;
        std::optional<std::string> result;
        if (IsPathInsideDirectory(destinationDir, resolved)) {
            // Already at the destination: only re-express the reference.
            result = MakeProjectRelativePath(destinationDir, resolved);
        } else {
            std::error_code directoryError;
            std::filesystem::create_directories(directory, directoryError);
            if (!directoryError) {
                const std::filesystem::path target =
                    UniqueChildPath(directory, resolved.filename());
                std::error_code copyError;
                std::filesystem::copy_file(resolved, target, copyError);
                if (!copyError)
                    result = MakeProjectRelativePath(destinationDir, target);
            }
        }
        if (result.has_value())
            copiedBySource.emplace(key, *result);
        return result;
    };

    const auto resolveTexture =
        [&](const Material& material,
            const std::string& reference) -> std::optional<std::filesystem::path> {
        const std::filesystem::path stored = Utf8Path(reference);
        if (stored.is_absolute())
            return stored;
        if (!material.sourceFile.empty()) {
            std::filesystem::path source = Utf8Path(material.sourceFile);
            if (!source.is_absolute())
                source = sourceDir / source;
            const std::filesystem::path beside = source.parent_path() / stored;
            std::error_code existsError;
            if (std::filesystem::is_regular_file(beside, existsError))
                return beside;
        }
        return sourceDir / stored;
    };

    const auto convertMaterial = [&](Material& material) -> bool {
        bool allCopied = true;
        for (std::string Material::* field : kMaterialPathFields) {
            if (field == &Material::sourceFile)
                continue;
            std::string& reference = material.*field;
            if (reference.empty())
                continue;
            const auto resolved = resolveTexture(material, reference);
            std::error_code existsError;
            if (!resolved.has_value() ||
                !std::filesystem::is_regular_file(*resolved, existsError)) {
                allCopied = false;
                continue;
            }
            const auto copied = copyInto(*resolved, texturesDirectory);
            if (!copied.has_value()) {
                SetError(error, "Could not copy texture " + PathToUtf8(*resolved) + " into " +
                                    PathToUtf8(texturesDirectory) + ".");
                return false;
            }
            reference = *copied;
        }
        if (allCopied)
            material.sourceFile.clear();
        return true;
    };

    const auto convertObject = [&](SceneObject& object) -> bool {
        if (!object.modelPath.empty()) {
            std::filesystem::path resolved = Utf8Path(object.modelPath);
            if (!resolved.is_absolute())
                resolved = sourceDir / resolved;
            std::error_code existsError;
            if (std::filesystem::is_regular_file(resolved, existsError)) {
                const auto copied = copyInto(resolved, modelsDirectory);
                if (!copied.has_value()) {
                    SetError(error, "Could not copy model " + PathToUtf8(resolved) + " into " +
                                        PathToUtf8(modelsDirectory) + ".");
                    return false;
                }
                object.modelPath = *copied;
            }
        }
        if (!convertMaterial(object.material))
            return false;
        for (Material& slot : object.materialSlots) {
            if (!convertMaterial(slot))
                return false;
        }
        return true;
    };

    for (SceneObject& object : scene.Objects()) {
        if (!convertObject(object))
            return false;
    }
    for (ObjectTemplate& objectTemplate : scene.Templates()) {
        if (!convertObject(objectTemplate.prototype))
            return false;
    }
    if (error != nullptr) error->clear();
    return true;
}

} // namespace eg
