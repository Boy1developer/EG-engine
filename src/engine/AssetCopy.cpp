#include <eg/engine/AssetCopy.hpp>

#include <eg/engine/ProjectPaths.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <system_error>
#include <utility>

namespace eg {
namespace {

constexpr std::uint32_t kMaxSuffix = 9999;
constexpr std::size_t kChunkBytes = 64 * 1024;

void SetError(std::string* error, std::string message)
{
    if (error != nullptr)
        *error = std::move(message);
}

bool FilesEqual(const std::filesystem::path& left, const std::filesystem::path& right)
{
    std::error_code error;
    const std::uintmax_t leftSize = std::filesystem::file_size(left, error);
    if (error)
        return false;
    const std::uintmax_t rightSize = std::filesystem::file_size(right, error);
    if (error || leftSize != rightSize)
        return false;
    std::ifstream leftStream(left, std::ios::binary);
    std::ifstream rightStream(right, std::ios::binary);
    if (!leftStream || !rightStream)
        return false;
    std::array<char, kChunkBytes> leftBuffer{};
    std::array<char, kChunkBytes> rightBuffer{};
    std::uintmax_t remaining = leftSize;
    while (remaining > 0) {
        const auto step = static_cast<std::streamsize>(
            std::min<std::uintmax_t>(remaining, kChunkBytes));
        leftStream.read(leftBuffer.data(), step);
        rightStream.read(rightBuffer.data(), step);
        if (leftStream.gcount() != step || rightStream.gcount() != step)
            return false;
        if (std::memcmp(leftBuffer.data(), rightBuffer.data(),
                        static_cast<std::size_t>(step)) != 0)
            return false;
        remaining -= static_cast<std::uintmax_t>(step);
    }
    return true;
}

bool FileMatchesBytes(const std::filesystem::path& file, const void* data, const std::size_t size)
{
    std::error_code error;
    if (std::filesystem::file_size(file, error) != size || error)
        return false;
    if (size == 0)
        return true;
    std::ifstream stream(file, std::ios::binary);
    if (!stream)
        return false;
    const auto* bytes = static_cast<const char*>(data);
    std::array<char, kChunkBytes> buffer{};
    std::size_t offset = 0;
    while (offset < size) {
        const std::size_t step = std::min(kChunkBytes, size - offset);
        stream.read(buffer.data(), static_cast<std::streamsize>(step));
        if (stream.gcount() != static_cast<std::streamsize>(step))
            return false;
        if (std::memcmp(buffer.data(), bytes + offset, step) != 0)
            return false;
        offset += step;
    }
    return true;
}

std::filesystem::path CandidatePath(const std::filesystem::path& directory,
                                    const std::filesystem::path& fileName,
                                    const std::uint32_t suffix)
{
    if (suffix == 0)
        return directory / fileName;
    const std::string numbered = PathToUtf8(fileName.stem()) + ' ' + std::to_string(suffix) +
                                 PathToUtf8(fileName.extension());
    return directory / Utf8Path(numbered);
}

bool EnsureDirectory(const std::filesystem::path& directory, std::string* error)
{
    if (directory.empty()) {
        SetError(error, "The destination folder is empty.");
        return false;
    }
    std::error_code createError;
    std::filesystem::create_directories(directory, createError);
    if (createError) {
        SetError(error, "Could not create the folder '" + PathToUtf8(directory) +
                            "': " + createError.message());
        return false;
    }
    return true;
}

// Tries the plain name, then "name 2" .. "name 9999" (suffix 1 is skipped):
// `store(candidate)` claims a free candidate, `matches(candidate)` reuses a
// taken one with identical content. Returns the accepted candidate, if any.
template <typename Store, typename Matches>
std::optional<std::filesystem::path> FindSlot(const std::filesystem::path& directory,
                                              const std::filesystem::path& fileName,
                                              Store&& store, Matches&& matches, std::string* error)
{
    for (std::uint32_t suffix = 0; suffix <= kMaxSuffix; ++suffix) {
        if (suffix == 1)
            continue;
        const std::filesystem::path candidate = CandidatePath(directory, fileName, suffix);
        std::error_code existsError;
        const bool taken = std::filesystem::exists(candidate, existsError);
        if (existsError) {
            SetError(error, "Could not check '" + PathToUtf8(candidate) +
                                "': " + existsError.message());
            return std::nullopt;
        }
        if (!taken) {
            if (store(candidate))
                return candidate;
            // A racing writer may have taken the name; compare bytes below.
            // When the name is still free, store() already reported why not.
            std::error_code recheckError;
            if (!std::filesystem::exists(candidate, recheckError))
                return std::nullopt;
        }
        if (matches(candidate))
            return candidate;
    }
    SetError(error, "No free file name for '" + PathToUtf8(fileName) + "' in '" +
                        PathToUtf8(directory) + "' (tried up to suffix " +
                        std::to_string(kMaxSuffix) + ").");
    return std::nullopt;
}

} // namespace

std::optional<std::filesystem::path> CopyAssetKeepExisting(
    const std::filesystem::path& source, const std::filesystem::path& directory, std::string* error)
{
    std::error_code sourceError;
    if (!std::filesystem::is_regular_file(source, sourceError)) {
        SetError(error, "The source file does not exist: " + PathToUtf8(source));
        return std::nullopt;
    }
    if (!EnsureDirectory(directory, error))
        return std::nullopt;
    const std::filesystem::path fileName = source.filename();
    if (fileName.empty()) {
        SetError(error, "The source file has no name: " + PathToUtf8(source));
        return std::nullopt;
    }
    return FindSlot(directory, fileName,
                    [&](const std::filesystem::path& candidate) {
                        std::error_code copyError;
                        std::filesystem::copy_file(source, candidate, copyError);
                        if (!copyError)
                            return true;
                        std::error_code recheckError;
                        if (std::filesystem::exists(candidate, recheckError))
                            return false; // Raced: FindSlot compares bytes next.
                        SetError(error, "Could not copy '" + PathToUtf8(source) + "' to '" +
                                            PathToUtf8(candidate) + "': " + copyError.message());
                        return false;
                    },
                    [&](const std::filesystem::path& candidate) {
                        return FilesEqual(source, candidate);
                    },
                    error);
}

std::optional<std::filesystem::path> WriteAssetKeepExisting(
    const void* data, std::size_t size, const std::filesystem::path& directory,
    const std::filesystem::path& name, std::string* error)
{
    const std::filesystem::path fileName = name.filename();
    if (fileName.empty()) {
        SetError(error, "The file name is empty.");
        return std::nullopt;
    }
    if (data == nullptr && size > 0) {
        SetError(error, "No data was given for '" + PathToUtf8(fileName) + "'.");
        return std::nullopt;
    }
    if (!EnsureDirectory(directory, error))
        return std::nullopt;
    return FindSlot(directory, fileName,
                    [&](const std::filesystem::path& candidate) {
                        std::ofstream output(candidate, std::ios::binary | std::ios::trunc);
                        if (!output) {
                            SetError(error, "Could not create '" + PathToUtf8(candidate) + "'.");
                            return false;
                        }
                        if (size > 0)
                            output.write(static_cast<const char*>(data),
                                         static_cast<std::streamsize>(size));
                        output.close();
                        if (!output) {
                            std::error_code removeError;
                            std::filesystem::remove(candidate, removeError);
                            SetError(error, "Could not write '" + PathToUtf8(candidate) + "'.");
                            return false;
                        }
                        return true;
                    },
                    [&](const std::filesystem::path& candidate) {
                        return FileMatchesBytes(candidate, data, size);
                    },
                    error);
}

} // namespace eg
