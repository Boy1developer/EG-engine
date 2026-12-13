#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

namespace eg::editor {

struct FileDialogFilter {
    std::wstring_view label;
    std::wstring_view pattern;
};

std::optional<std::filesystem::path> OpenFileDialog(
    std::uintptr_t ownerWindow, std::wstring_view title,
    std::span<const FileDialogFilter> filters);

// Picks an existing folder (the user may create a new one from the dialog).
std::optional<std::filesystem::path> PickFolderDialog(std::uintptr_t ownerWindow,
                                                      std::wstring_view title);

// Save-as dialog prefilled with defaultFileName; the returned path may not
// exist yet. Asks before overwriting existing files.
std::optional<std::filesystem::path> SaveFileDialog(std::uintptr_t ownerWindow,
                                                    std::wstring_view title,
                                                    std::span<const FileDialogFilter> filters,
                                                    std::wstring_view defaultFileName);

} // namespace eg::editor
