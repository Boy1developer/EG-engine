#include <eg/engine/Recovery.hpp>

#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/SceneSerializer.hpp>

#include <cstdint>
#include <string>
#include <system_error>
#include <utility>

namespace eg {
namespace {

void SetError(std::string* error, std::string message)
{
    if (error != nullptr)
        *error = std::move(message);
}

// FNV-1a 64-bit of the scene name as 16 lowercase hex digits: stable across
// runs and platforms, and safe as a file name for any scene name.
std::string Fnv1aHex(const std::string& name)
{
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : name) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    const char* const digits = "0123456789abcdef";
    std::string hex(16, '0');
    for (int index = 15; index >= 0; --index) {
        hex[static_cast<std::size_t>(index)] = digits[hash & 0xFU];
        hash >>= 4U;
    }
    return hex;
}

} // namespace

std::filesystem::path RecoveryPath(const std::filesystem::path& projectRoot,
                                   const std::string& sceneName,
                                   const std::filesystem::path& userConfigDir)
{
    if (!projectRoot.empty())
        return projectRoot / "settings" / Utf8Path("recovery-" + Fnv1aHex(sceneName) + ".egscene");
    return userConfigDir / "recovery" / "untitled.egscene";
}

bool WriteRecovery(const Scene& scene, const std::filesystem::path& path, std::string* error)
{
    if (path.empty()) {
        SetError(error, "The recovery path is empty.");
        return false;
    }
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code createError;
        std::filesystem::create_directories(parent, createError);
        if (createError) {
            SetError(error, "Could not create the recovery folder '" + PathToUtf8(parent) +
                                "': " + createError.message());
            return false;
        }
    }
    return SaveScene(scene, path, error);
}

bool HasNewerRecovery(const std::filesystem::path& path, const std::filesystem::path& manifestPath)
{
    std::error_code error;
    const auto recoveryTime = std::filesystem::last_write_time(path, error);
    if (error)
        return false;
    if (manifestPath.empty())
        return true;
    const std::uintmax_t manifestSize = std::filesystem::file_size(manifestPath, error);
    if (error || manifestSize == 0)
        return true;
    const auto manifestTime = std::filesystem::last_write_time(manifestPath, error);
    if (error)
        return true;
    return recoveryTime > manifestTime;
}

void DiscardRecovery(const std::filesystem::path& path)
{
    std::error_code error;
    std::filesystem::remove(path, error);
}

} // namespace eg
