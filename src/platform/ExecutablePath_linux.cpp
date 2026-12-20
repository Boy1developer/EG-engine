#include <eg/platform/ExecutablePath.hpp>

#include <unistd.h>

#include <string>
#include <vector>

namespace eg::platform {

std::filesystem::path ExecutablePath()
{
    std::vector<char> buffer(4096);
    for (;;) {
        const ssize_t length = ::readlink("/proc/self/exe", buffer.data(), buffer.size());
        if (length < 0)
            return {};
        if (static_cast<std::size_t>(length) < buffer.size())
            return std::filesystem::path(
                std::string(buffer.data(), static_cast<std::size_t>(length)));
        buffer.resize(buffer.size() * 2);
    }
}

} // namespace eg::platform
