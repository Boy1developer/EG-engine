#include "EditorPanelsInternal.hpp"

#include <cstdlib>

namespace eg::editor::detail {

std::string PathToUtf8(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::filesystem::path Utf8Path(const std::string& value)
{
    const auto* begin = reinterpret_cast<const char8_t*>(value.data());
    return std::filesystem::path(std::u8string(begin, begin + value.size()));
}

// Per-user configuration directory: %APPDATA%\EGEngine on Windows, the XDG
// config location on Linux ($XDG_CONFIG_HOME or ~/.config).
std::filesystem::path UserConfigDirectory()
{
#ifdef _WIN32
    const char* appData = std::getenv("APPDATA");
    if (appData == nullptr || appData[0] == '\0')
        return {};
    return std::filesystem::path(appData) / "EGEngine";
#else
    if (const char* configHome = std::getenv("XDG_CONFIG_HOME");
        configHome != nullptr && configHome[0] != '\0')
        return std::filesystem::path(configHome) / "EGEngine";
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0')
        return {};
    return std::filesystem::path(home) / ".config" / "EGEngine";
#endif
}

std::filesystem::path RecentProjectsStoragePath()
{
    const std::filesystem::path directory = UserConfigDirectory();
    if (directory.empty())
        return {};
    return directory / "recent-projects.txt";
}

} // namespace eg::editor::detail
