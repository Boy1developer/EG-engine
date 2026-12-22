#pragma once

#include <filesystem>

#ifdef _WIN32
#include <windows.h>

// windows.h maps LoadImage to LoadImageA/W, which collides with eg::LoadImage
// in translation units that include this header.
#ifdef LoadImage
#undef LoadImage
#endif

#include <cwchar>
#include <iterator>
#include <string>
#else
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#endif

namespace eg::editor {

// Location of the startup log, so a startup failure can point the user at it.
// Windows keeps the historical %TEMP%\EGEngine-startup.log; Linux uses the
// per-user XDG state directory and falls back to the temp directory.
inline std::filesystem::path StartupLogPath()
{
#ifdef _WIN32
    wchar_t tempPath[32768]{};
    const DWORD length = GetTempPathW(static_cast<DWORD>(std::size(tempPath)), tempPath);
    if (length == 0 || length >= std::size(tempPath))
        return {};
    return std::filesystem::path(std::wstring(tempPath, length)) / L"EGEngine-startup.log";
#else
    if (const char* stateHome = std::getenv("XDG_STATE_HOME");
        stateHome != nullptr && stateHome[0] != '\0')
        return std::filesystem::path(stateHome) / "EGEngine" / "startup.log";
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0')
        return std::filesystem::path(home) / ".local" / "state" / "EGEngine" / "startup.log";
    return std::filesystem::temp_directory_path() / "EGEngine-startup.log";
#endif
}

#ifdef _WIN32
inline void WriteStartupLog(const wchar_t* message)
{
    const std::filesystem::path logPath = StartupLogPath();
    if (logPath.empty())
        return;
    HANDLE file = CreateFileW(logPath.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;

    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) && size.QuadPart == 0) {
        constexpr wchar_t byteOrderMark = 0xFEFF;
        DWORD written = 0;
        WriteFile(file, &byteOrderMark, sizeof(byteOrderMark), &written, nullptr);
    }
    DWORD written = 0;
    WriteFile(file, message, static_cast<DWORD>(std::wcslen(message) * sizeof(wchar_t)),
              &written, nullptr);
    constexpr wchar_t newline[] = L"\r\n";
    WriteFile(file, newline, sizeof(newline) - sizeof(wchar_t), &written, nullptr);
    CloseHandle(file);
}
#else
// wchar_t is UTF-32 on Linux, so the message is re-encoded before it hits the
// UTF-8 log file.
inline std::string WideToUtf8(const std::wstring_view text)
{
    std::string utf8;
    utf8.reserve(text.size());
    for (const wchar_t character : text) {
        const std::uint32_t codePoint = static_cast<std::uint32_t>(character);
        if (codePoint < 0x80) {
            utf8.push_back(static_cast<char>(codePoint));
        } else if (codePoint < 0x800) {
            utf8.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
            utf8.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        } else if (codePoint < 0x10000) {
            utf8.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
            utf8.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            utf8.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        } else {
            utf8.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
            utf8.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
            utf8.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            utf8.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        }
    }
    return utf8;
}

inline void WriteStartupLog(const wchar_t* message)
{
    if (message == nullptr)
        return;
    const std::filesystem::path logPath = StartupLogPath();
    std::error_code error;
    std::filesystem::create_directories(logPath.parent_path(), error);
    std::ofstream file(logPath, std::ios::app | std::ios::binary);
    if (!file)
        return;
    file << WideToUtf8(message) << '\n';
}
#endif

} // namespace eg::editor
