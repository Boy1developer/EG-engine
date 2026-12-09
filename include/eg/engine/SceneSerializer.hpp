#pragma once

#include <eg/engine/Scene.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace eg {

// Scene documents use a small, versioned JSON format owned by EG Engine.
bool SerializeScene(const Scene& scene, std::string& output, std::string* error = nullptr);
bool DeserializeScene(std::string_view input, Scene& scene, std::string* error = nullptr);
bool SaveScene(const Scene& scene, const std::filesystem::path& path,
               std::string* error = nullptr);
bool LoadScene(const std::filesystem::path& path, Scene& scene,
               std::string* error = nullptr);

} // namespace eg
