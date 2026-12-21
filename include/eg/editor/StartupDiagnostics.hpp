#pragma once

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
#endif

namespace eg::editor {

#ifdef _WIN32
inline void WriteStartupLog(const wchar_t* message)
{
    wchar_t tempPath[32768]{};
    const DWORD length = GetTempPathW(static_cast<DWORD>(std::size(tempPath)), tempPath);
    if (length == 0 || length >= std::size(tempPath))
        return;
    std::wstring logPath(tempPath, length);
    logPath += L"EGEngine-startup.log";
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
// Linux shim: the portable std::filesystem diagnostics replace this in the
// Linux port step (see .codex/LINUX_VULKAN_PLAN.md).
inline void WriteStartupLog(const wchar_t*) {}
#endif

} // namespace eg::editor
