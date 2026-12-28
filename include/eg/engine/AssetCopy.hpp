#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

namespace eg {

// Copies `source` into `directory` without ever overwriting an existing file.
// When the plain file name is taken by different bytes, numbered names are
// tried ("name 2.ext", "name 3.ext", ... up to 9999), and an existing
// byte-identical file is reused instead (including `source` itself already
// sitting at the destination). The directory is created when missing.
// Returns the path actually used, or std::nullopt with `error` set when
// non-null.
std::optional<std::filesystem::path> CopyAssetKeepExisting(
    const std::filesystem::path& source, const std::filesystem::path& directory, std::string* error);

// The same guarantee for in-memory bytes written under `name` in `directory`.
std::optional<std::filesystem::path> WriteAssetKeepExisting(
    const void* data, std::size_t size, const std::filesystem::path& directory,
    const std::filesystem::path& name, std::string* error);

} // namespace eg
