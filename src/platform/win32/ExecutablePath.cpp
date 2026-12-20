#include <eg/platform/ExecutablePath.hpp>

#include <windows.h>

#include <string>

namespace eg::platform {

std::filesystem::path ExecutablePath()
{
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(),
                                            static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size())
        return {};
    path.resize(length);
    return std::filesystem::path(path);
}

} // namespace eg::platform
