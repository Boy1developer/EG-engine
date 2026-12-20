#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

namespace eg::editor {

// All strings are UTF-8; each platform implementation converts internally
// (Win32 to UTF-16, GTK takes UTF-8 directly).
struct FileDialogFilter {
    std::string_view label;
    std::string_view pattern;
};

std::optional<std::filesystem::path> OpenFileDialog(
    std::uintptr_t ownerWindow, std::string_view title,
    std::span<const FileDialogFilter> filters);

// Picks an existing folder (the user may create a new one from the dialog).
std::optional<std::filesystem::path> PickFolderDialog(std::uintptr_t ownerWindow,
                                                      std::string_view title);

// Save-as dialog prefilled with defaultFileName; the returned path may not
// exist yet. Asks before overwriting existing files.
std::optional<std::filesystem::path> SaveFileDialog(std::uintptr_t ownerWindow,
                                                    std::string_view title,
                                                    std::span<const FileDialogFilter> filters,
                                                    std::string_view defaultFileName);

} // namespace eg::editor
