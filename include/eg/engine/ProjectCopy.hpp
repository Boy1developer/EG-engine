#pragma once

#include <filesystem>
#include <string>

namespace eg {

// Copies a project folder to a new location (the engine half of Save As).
// The copy goes to a staging sibling folder first and is renamed into
// place, so a failure never leaves a half-copied project behind and the
// source is untouched. The generated ".egcache" folder is not copied;
// unknown folders and files are. The destination must not exist, must be
// an empty folder, and must not be the source folder or inside it.
bool CopyProjectFolder(const std::filesystem::path& sourceFolder,
                       const std::filesystem::path& targetFolder,
                       std::string* error = nullptr);

} // namespace eg
