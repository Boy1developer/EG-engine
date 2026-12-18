#include <eg/engine/ProjectCopy.hpp>
#include <eg/engine/ProjectPaths.hpp>

#include <utility>
#include <vector>

namespace eg {
namespace {

void SetError(std::string* error, std::string message)
{
    if (error != nullptr) *error = std::move(message);
}

std::filesystem::path NormalizedAbsolute(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::path absolute = std::filesystem::absolute(path, ec);
    if (ec)
        absolute = path;
    return absolute.lexically_normal();
}

} // namespace

bool CopyProjectFolder(const std::filesystem::path& sourceFolder,
                       const std::filesystem::path& targetFolder, std::string* error)
{
    if (sourceFolder.empty() || targetFolder.empty()) {
        SetError(error, "Project copy needs both a source and a destination folder.");
        return false;
    }

    const std::filesystem::path source = NormalizedAbsolute(sourceFolder);
    const std::filesystem::path target = NormalizedAbsolute(targetFolder);

    std::error_code ec;
    if (!std::filesystem::is_directory(source, ec)) {
        SetError(error, "Source project folder does not exist: " + PathToUtf8(source));
        return false;
    }
    if (IsPathInsideDirectory(source, target)) {
        SetError(error, "Destination folder is inside the source project; a project cannot "
                        "be copied into itself.");
        return false;
    }

    const bool targetExists = std::filesystem::exists(target, ec);
    ec.clear();
    if (targetExists) {
        if (!std::filesystem::is_directory(target, ec)) {
            SetError(error, "Destination exists and is not a folder: " + PathToUtf8(target));
            return false;
        }
        const bool targetEmpty = std::filesystem::is_empty(target, ec);
        ec.clear();
        if (!targetEmpty) {
            SetError(error, "Destination folder is not empty: " + PathToUtf8(target));
            return false;
        }
    }

    const std::filesystem::path parent = target.parent_path();
    if (!parent.empty() && !std::filesystem::exists(parent, ec)) {
        ec.clear();
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            SetError(error, "Could not create the destination parent folder " +
                                PathToUtf8(parent) + ": " + ec.message());
            return false;
        }
    }

    std::filesystem::path staging = target;
    staging += ".staging";
    std::filesystem::remove_all(staging, ec);
    ec.clear();
    std::filesystem::create_directories(staging, ec);
    if (ec) {
        SetError(error, "Could not create the staging folder " + PathToUtf8(staging) + ": " +
                            ec.message());
        return false;
    }

    const auto failCopy = [&](const std::string& detail) {
        std::error_code ignored;
        std::filesystem::remove_all(staging, ignored);
        SetError(error, detail);
        return false;
    };

    // Manual stack walk so the root-level .egcache folder can be skipped
    // without iterator invalidation surprises.
    std::vector<std::pair<std::filesystem::path, std::filesystem::path>> pending;
    pending.emplace_back(source, staging);
    while (!pending.empty()) {
        const auto [directory, destinationDirectory] = pending.back();
        pending.pop_back();
        for (const std::filesystem::directory_entry& entry :
             std::filesystem::directory_iterator(directory, ec)) {
            if (ec) {
                return failCopy("Could not read project folder " + PathToUtf8(directory) +
                                ": " + ec.message());
            }
            const std::filesystem::path entryPath = entry.path();
            if (directory == source && entryPath.filename() == ".egcache")
                continue;
            const std::filesystem::path destination =
                destinationDirectory / entryPath.filename();
            if (entry.is_directory(ec)) {
                std::filesystem::create_directories(destination, ec);
                if (ec) {
                    return failCopy("Could not create folder " + PathToUtf8(destination) +
                                    ": " + ec.message());
                }
                pending.emplace_back(entryPath, destination);
            } else if (entry.is_regular_file(ec)) {
                std::filesystem::copy_file(entryPath, destination, ec);
                if (ec) {
                    return failCopy("Could not copy " + PathToUtf8(entryPath) + " to " +
                                    PathToUtf8(destination) + ": " + ec.message());
                }
            }
            ec.clear();
        }
        if (ec) {
            return failCopy("Could not read project folder " + PathToUtf8(directory) + ": " +
                            ec.message());
        }
    }

    if (targetExists) {
        std::filesystem::remove(target, ec);
        if (ec) {
            return failCopy("Could not clear the destination folder " + PathToUtf8(target) +
                            ": " + ec.message());
        }
    }
    std::filesystem::rename(staging, target, ec);
    if (ec) {
        return failCopy("Could not move the copied project into place at " +
                        PathToUtf8(target) + ": " + ec.message());
    }

    if (error != nullptr) error->clear();
    return true;
}

} // namespace eg
