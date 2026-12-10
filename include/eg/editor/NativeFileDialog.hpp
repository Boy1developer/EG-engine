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

} // namespace eg::editor
