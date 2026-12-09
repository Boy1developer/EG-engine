#include "BootLog.hpp"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <fstream>
#include <string>

namespace eg::wicked {
namespace {

std::filesystem::path g_path;

void WriteLine(const std::string& line) {
    if (g_path.empty())
        return;
    std::ofstream log(g_path, std::ios::app);
    if (!log)
        return;
    log << line << '\n';
}

std::string ModuleFromAddress(const void* address) {
    if (address == nullptr)
        return {};

    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(address), &module)) {
        return {};
    }

    wchar_t path[MAX_PATH] = {};
    if (GetModuleFileNameW(module, path, MAX_PATH) == 0)
        return {};

    // Only the file name matters, and the faulting offset is enough to find the instruction.
    const wchar_t* name = wcsrchr(path, L'\\');
    const std::wstring wide = name != nullptr ? name + 1 : path;
    std::string result;
    for (const wchar_t ch : wide) {
        if (ch < 0x80)
            result.push_back(static_cast<char>(ch));
    }
    const auto base = reinterpret_cast<uintptr_t>(module);
    const auto offset = reinterpret_cast<uintptr_t>(address) - base;
    char suffix[32] = {};
    std::snprintf(suffix, sizeof(suffix), "+0x%zX", static_cast<size_t>(offset));
    return result + suffix;
}

LONG WINAPI CrashHandler(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD* record = info != nullptr ? info->ExceptionRecord : nullptr;
    char message[512] = {};
    std::snprintf(message, sizeof(message), "crash: exception 0x%08X at %p (thread %lu)", record != nullptr ? record->ExceptionCode : 0u,
                  record != nullptr ? record->ExceptionAddress : nullptr,
                  static_cast<unsigned long>(GetCurrentThreadId()));
    WriteLine(message);

    const std::string module = ModuleFromAddress(record != nullptr ? record->ExceptionAddress : nullptr);
    if (!module.empty())
        WriteLine("crash: faulting module " + module);

    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

void BootLogOpen(const std::filesystem::path& path) {
    g_path = path;
}

void BootLog(const char* message) {
    WriteLine(message != nullptr ? message : "(null)");
}

void BootLogInstallCrashHandler() {
    SetUnhandledExceptionFilter(CrashHandler);
}

}  // namespace eg::wicked
