#include <eg/engine/Project.hpp>
#include <eg/engine/ProjectPaths.hpp>

namespace eg {

std::string Project::DisplayName() const
{
    if (manifestPath.has_filename()) {
        const std::string stem = PathToUtf8(manifestPath.stem());
        if (!stem.empty())
            return stem;
    }
    if (!name.empty())
        return name;
    if (rootPath.has_filename()) {
        const std::string folder = PathToUtf8(rootPath.filename());
        if (!folder.empty())
            return folder;
    }
    return {};
}

} // namespace eg
