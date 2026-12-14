#include <eg/engine/ProjectPaths.hpp>

#include <vector>

namespace eg {
namespace {

bool HasDrivePrefix(const std::string_view path)
{
    if (path.size() < 2 || path[1] != ':')
        return false;
    const char letter = path[0];
    return (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z');
}

bool HasInvalidNameCharacter(const unsigned char c)
{
    if (c < 0x20U || c == 0x7fU)
        return true;
    switch (c) {
    case '<': case '>': case ':': case '"': case '|': case '?': case '*':
        return true;
    default:
        return false;
    }
}

// One path segment (already split on '/' and '\\') must be usable as a
// Windows file-system name once stored in a project file.
bool IsValidPathSegment(const std::string_view segment)
{
    if (segment.empty() || segment == "." || segment == "..")
        return false;
    if (segment.front() == ' ' || segment.back() == ' ' || segment.back() == '.')
        return false;
    for (const unsigned char c : segment) {
        if (HasInvalidNameCharacter(c))
            return false;
    }
    return true;
}

std::string LowerAscii(std::string value)
{
    for (char& c : value) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return value;
}

std::filesystem::path NormalizedAbsolute(const std::filesystem::path& path)
{
    std::error_code error;
    std::filesystem::path absolute = std::filesystem::absolute(path, error);
    if (error)
        absolute = path;
    return absolute.lexically_normal();
}

std::size_t CountElements(const std::filesystem::path& path)
{
    std::size_t count = 0;
    for (auto element = path.begin(); element != path.end(); ++element)
        ++count;
    return count;
}

} // namespace

std::string PathToUtf8(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::filesystem::path Utf8Path(const std::string_view utf8Path)
{
    const auto* begin = reinterpret_cast<const char8_t*>(utf8Path.data());
    return std::filesystem::path(std::u8string(begin, begin + utf8Path.size()));
}

std::optional<std::string> NormalizeProjectRelativePath(const std::string_view path)
{
    if (path.empty() || HasDrivePrefix(path))
        return std::nullopt;
    if (path[0] == '/' || path[0] == '\\')
        return std::nullopt;

    std::vector<std::string_view> segments;
    std::size_t segmentStart = 0;
    for (std::size_t i = 0; i <= path.size(); ++i) {
        if (i != path.size() && path[i] != '/' && path[i] != '\\')
            continue;
        const std::string_view segment = path.substr(segmentStart, i - segmentStart);
        segmentStart = i + 1;
        if (segment.empty() || segment == ".")
            continue;
        if (segment == "..") {
            if (segments.empty())
                return std::nullopt;
            segments.pop_back();
            continue;
        }
        if (!IsValidPathSegment(segment))
            return std::nullopt;
        segments.push_back(segment);
    }
    if (segments.empty())
        return std::nullopt;

    std::string result;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (i != 0)
            result.push_back('/');
        result.append(segments[i]);
    }
    return result;
}

std::optional<std::filesystem::path> ResolveProjectPath(const std::filesystem::path& projectRoot,
                                                        const std::string_view projectRelativePath)
{
    const std::optional<std::string> normalized =
        NormalizeProjectRelativePath(projectRelativePath);
    if (!normalized.has_value())
        return std::nullopt;
    return projectRoot / Utf8Path(*normalized);
}

std::optional<std::string> MakeProjectRelativePath(const std::filesystem::path& projectRoot,
                                                   const std::filesystem::path& absolutePath)
{
    const std::filesystem::path root = NormalizedAbsolute(projectRoot);
    const std::filesystem::path candidate = NormalizedAbsolute(absolutePath);
    if (!IsPathInsideDirectory(root, candidate))
        return std::nullopt;

    const std::size_t skip = CountElements(root);
    std::string joined;
    std::size_t index = 0;
    for (auto element = candidate.begin(); element != candidate.end(); ++element, ++index) {
        if (index < skip)
            continue;
        if (!joined.empty())
            joined.push_back('/');
        joined += PathToUtf8(*element);
    }
    return NormalizeProjectRelativePath(joined);
}

bool IsPathInsideDirectory(const std::filesystem::path& directory,
                           const std::filesystem::path& candidate)
{
    const std::filesystem::path dir = NormalizedAbsolute(directory);
    const std::filesystem::path cand = NormalizedAbsolute(candidate);
    auto candIt = cand.begin();
    for (auto dirIt = dir.begin(); dirIt != dir.end(); ++dirIt, ++candIt) {
        if (candIt == cand.end())
            return false;
        if (LowerAscii(PathToUtf8(*dirIt)) != LowerAscii(PathToUtf8(*candIt)))
            return false;
    }
    return true;
}

bool IsSafeProjectFileName(const std::string_view name)
{
    if (name.empty() || name.size() > 255)
        return false;
    if (name.find_first_of("/\\") != std::string_view::npos)
        return false;
    if (!IsValidPathSegment(name))
        return false;

    // Windows reserved device names, with or without an extension.
    const std::size_t dot = name.find('.');
    const std::string base = LowerAscii(std::string(name.substr(0, dot)));
    if (base == "con" || base == "prn" || base == "aux" || base == "nul")
        return false;
    if (base.size() == 4 && base[3] >= '1' && base[3] <= '9' &&
        (base.compare(0, 3, "com") == 0 || base.compare(0, 3, "lpt") == 0))
        return false;
    return true;
}

} // namespace eg
