#pragma once

#include <filesystem>
#include <fstream>
#include <string_view>

namespace eg::editor {

// Appends one UTF-8 line to EGEngine-startup.log in the system temp
// directory. Diagnostics must keep working when the editor dies early, so
// every failure to open or write the log is silently ignored.
inline void WriteStartupLog(const std::string_view message)
{
    std::error_code error;
    const std::filesystem::path logPath =
        std::filesystem::temp_directory_path(error) / "EGEngine-startup.log";
    if (error)
        return;
    std::ofstream stream(logPath, std::ios::binary | std::ios::app);
    if (!stream)
        return;
    stream << message << '\n';
}

} // namespace eg::editor
