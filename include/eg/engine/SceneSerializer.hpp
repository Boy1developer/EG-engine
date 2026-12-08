#pragma once

#include <eg/engine/Scene.hpp>

#include <filesystem>
#include <string>

namespace eg {

// Scene files are versioned JSON. On failure both functions return false and describe
// the problem in `error`; LoadScene leaves the scene untouched in that case.
bool SaveScene(const Scene& scene, const std::filesystem::path& path, std::string& error);
bool LoadScene(Scene& scene, const std::filesystem::path& path, std::string& error);

} // namespace eg
