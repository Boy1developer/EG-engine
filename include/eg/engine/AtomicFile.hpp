#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace eg {

// Writes `contents` to `target` durably and atomically. The bytes first go
// to "<target>.tmp" and are flushed to disk; when `keepBackup` is set and a
// target already exists, its current bytes are copied to "<target>.bak.tmp",
// flushed and renamed over "<target>.bak"; finally the new file replaces the
// target in a single rename, so the target exists at every moment. Temporary
// files are removed on failure. Returns false with `error` set when non-null.
bool WriteFileDurably(const std::filesystem::path& target, std::string_view contents,
                      bool keepBackup, std::string* error);

} // namespace eg
