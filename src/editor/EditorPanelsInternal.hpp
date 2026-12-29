#pragma once

#include <filesystem>
#include <string>

// Helpers shared by the EditorPanels translation units, moved out of the
// anonymous namespace in EditorPanels.cpp so the split files can use them.
namespace eg::editor::detail {

std::string PathToUtf8(const std::filesystem::path& path);
std::filesystem::path Utf8Path(const std::string& value);
std::filesystem::path UserConfigDirectory();
std::filesystem::path RecentProjectsStoragePath();

} // namespace eg::editor::detail
