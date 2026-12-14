#pragma once

#include <eg/engine/Scene.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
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

// Reads only the declared format version of a scene document (or file),
// without validating the rest. Returns std::nullopt for unparseable input.
// Lets project-aware callers tell scene-relative (v1-v8) references from
// project-relative (v9) ones before deciding how to resolve paths.
std::optional<std::uint64_t> PeekSceneFormatVersion(std::string_view input);
std::optional<std::uint64_t> ReadSceneFormatVersion(const std::filesystem::path& path);

} // namespace eg
