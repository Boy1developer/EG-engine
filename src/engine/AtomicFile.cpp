#include <eg/engine/AtomicFile.hpp>

#include <eg/engine/ProjectPaths.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace eg {
namespace {

void SetError(std::string* error, std::string message)
{
    if (error != nullptr)
        *error = std::move(message);
}

std::filesystem::path WithSuffix(const std::filesystem::path& path, const std::string_view suffix)
{
    std::filesystem::path result = path;
    result += std::string(suffix);
    return result;
}

void RemoveQuietly(const std::filesystem::path& path)
{
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

bool ReadWholeFile(const std::filesystem::path& path, std::string& contents, std::string* error)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        SetError(error, "Could not read the current file '" + PathToUtf8(path) + "'.");
        return false;
    }
    contents.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    if (stream.bad()) {
        SetError(error, "Failed while reading the current file '" + PathToUtf8(path) + "'.");
        return false;
    }
    return true;
}

#ifdef _WIN32
std::string WindowsErrorMessage(const DWORD code)
{
    return std::error_code(static_cast<int>(code), std::system_category()).message();
}

// Creates (or truncates) `path`, writes every byte and flushes it to disk.
bool WriteAllFlushed(const std::filesystem::path& path, std::string_view contents, std::string* error)
{
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        SetError(error, "Could not create '" + PathToUtf8(path) + "': " +
                            WindowsErrorMessage(code));
        return false;
    }
    DWORD failure = ERROR_SUCCESS;
    const char* cursor = contents.data();
    std::size_t remaining = contents.size();
    while (remaining > 0) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(remaining, 1U << 20));
        DWORD written = 0;
        if (!WriteFile(handle, cursor, chunk, &written, nullptr)) {
            failure = GetLastError();
            break;
        }
        if (written == 0) {
            failure = ERROR_WRITE_FAULT;
            break;
        }
        cursor += written;
        remaining -= written;
    }
    if (failure == ERROR_SUCCESS && !FlushFileBuffers(handle))
        failure = GetLastError();
    CloseHandle(handle);
    if (failure != ERROR_SUCCESS) {
        SetError(error, "Could not write '" + PathToUtf8(path) + "': " +
                            WindowsErrorMessage(failure));
        return false;
    }
    return true;
}

bool MoveReplace(const std::filesystem::path& from, const std::filesystem::path& to, std::string* error)
{
    if (MoveFileExW(from.c_str(), to.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0) {
        const DWORD code = GetLastError();
        SetError(error, "Could not replace '" + PathToUtf8(to) + "' with '" +
                            PathToUtf8(from) + "': " + WindowsErrorMessage(code));
        return false;
    }
    return true;
}
#else
bool WriteAllFlushed(const std::filesystem::path& path, std::string_view contents, std::string* error)
{
    const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (descriptor < 0) {
        const int savedErrno = errno;
        SetError(error, "Could not create '" + PathToUtf8(path) + "': " +
                            std::strerror(savedErrno));
        return false;
    }
    int failure = 0;
    const char* cursor = contents.data();
    std::size_t remaining = contents.size();
    while (remaining > 0) {
        const ssize_t written = ::write(descriptor, cursor, remaining);
        if (written <= 0) {
            failure = errno;
            break;
        }
        cursor += written;
        remaining -= static_cast<std::size_t>(written);
    }
    if (failure == 0 && ::fsync(descriptor) != 0)
        failure = errno;
    ::close(descriptor);
    if (failure != 0) {
        SetError(error, "Could not write '" + PathToUtf8(path) + "': " +
                            std::strerror(failure));
        return false;
    }
    return true;
}

bool MoveReplace(const std::filesystem::path& from, const std::filesystem::path& to, std::string* error)
{
    if (std::rename(from.c_str(), to.c_str()) != 0) {
        const int savedErrno = errno;
        SetError(error, "Could not replace '" + PathToUtf8(to) + "' with '" +
                            PathToUtf8(from) + "': " + std::strerror(savedErrno));
        return false;
    }
    std::filesystem::path parent = to.parent_path();
    if (parent.empty())
        parent = ".";
    const int descriptor = ::open(parent.c_str(), O_RDONLY);
    if (descriptor >= 0) {
        ::fsync(descriptor); // Best effort: make the rename itself durable.
        ::close(descriptor);
    }
    return true;
}
#endif

} // namespace

bool WriteFileDurably(const std::filesystem::path& target, std::string_view contents,
                      const bool keepBackup, std::string* error)
{
    if (target.empty()) {
        SetError(error, "The file path is empty.");
        return false;
    }
    const std::filesystem::path parent = target.parent_path();
    if (!parent.empty()) {
        std::error_code createError;
        std::filesystem::create_directories(parent, createError);
        if (createError) {
            SetError(error, "Could not create the folder '" + PathToUtf8(parent) +
                                "': " + createError.message());
            return false;
        }
    }

    const std::filesystem::path temporary = WithSuffix(target, ".tmp");
    const std::filesystem::path backup = WithSuffix(target, ".bak");
    const std::filesystem::path backupTemporary = WithSuffix(target, ".bak.tmp");

    if (!WriteAllFlushed(temporary, contents, error)) {
        RemoveQuietly(temporary);
        return false;
    }

    std::error_code existsError;
    const bool targetExists = std::filesystem::exists(target, existsError);
    if (existsError) {
        RemoveQuietly(temporary);
        SetError(error, "Could not check '" + PathToUtf8(target) + "': " + existsError.message());
        return false;
    }
    if (keepBackup && targetExists) {
        std::string previous;
        if (!ReadWholeFile(target, previous, error) ||
            !WriteAllFlushed(backupTemporary, previous, error) ||
            !MoveReplace(backupTemporary, backup, error)) {
            RemoveQuietly(temporary);
            RemoveQuietly(backupTemporary);
            return false;
        }
    }

    if (!MoveReplace(temporary, target, error)) {
        RemoveQuietly(temporary);
        RemoveQuietly(backupTemporary);
        return false;
    }
    if (error != nullptr)
        error->clear();
    return true;
}

} // namespace eg
