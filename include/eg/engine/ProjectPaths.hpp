#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// Path layer for projects. Every path stored inside a project file is
// relative to the project root, uses forward slashes, and is UTF-8.
// These helpers are the single place that enforces that, so the editor
// and future phases never store absolute or OS-specific paths.

namespace eg {

// Converts a filesystem path to a UTF-8 string using generic ('/') separators.
std::string PathToUtf8(const std::filesystem::path& path);

// Builds a filesystem path from a UTF-8 string. Inverse of PathToUtf8.
std::filesystem::path Utf8Path(std::string_view utf8Path);

// Normalizes a project-relative path: forward slashes, "." segments removed,
// ".." resolved lexically. Returns std::nullopt when the path is empty,
// absolute (leading separator or drive prefix), escapes above the project
// root, or contains a segment that is not a valid file-system name.
std::optional<std::string> NormalizeProjectRelativePath(std::string_view path);

// Resolves a project-relative path against the project root using the
// normalized form. Returns std::nullopt for invalid relative paths.
std::optional<std::filesystem::path> ResolveProjectPath(const std::filesystem::path& projectRoot,
                                                        std::string_view projectRelativePath);

// Converts an absolute path inside the project to normalized project-relative
// form. Returns std::nullopt when the path is the root itself or outside it.
std::optional<std::string> MakeProjectRelativePath(const std::filesystem::path& projectRoot,
                                                   const std::filesystem::path& absolutePath);

// True when candidate is the directory itself or a path below it. The
// comparison is lexical and case-insensitive, matching Windows semantics.
bool IsPathInsideDirectory(const std::filesystem::path& directory,
                           const std::filesystem::path& candidate);

// True when name is a single safe file/folder name: no separators, no
// Windows-invalid characters, no trailing dot/space, and not a reserved
// device name (CON, COM1, ...). Non-ASCII names are accepted.
bool IsSafeProjectFileName(std::string_view name);

} // namespace eg
