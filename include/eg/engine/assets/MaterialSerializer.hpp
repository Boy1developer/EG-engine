#pragma once

#include <eg/engine/Scene.hpp>
#include <eg/engine/assets/ImageData.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace eg {

struct MaterialDocument {
    std::string name = "Material";
    Material material{};
    std::string roughnessMap;
    std::string metallicMap;
    std::string aoMap;
};

// .egmat paths are stored relative to the material file by convention.
bool SerializeMaterial(const MaterialDocument& material, std::string& output,
                       std::string* error = nullptr);
bool DeserializeMaterial(std::string_view input, MaterialDocument& material,
                         std::string* error = nullptr);
bool SaveMaterial(const MaterialDocument& material, const std::filesystem::path& path,
                  std::string* error = nullptr);
bool LoadMaterial(const std::filesystem::path& path, MaterialDocument& material,
                  std::string* error = nullptr);

// Packs grayscale source maps into ORM: R=AO, G=roughness, B=metallic.
// Missing channels use the scalar material defaults. Supplied maps must match
// dimensions; on failure, output is left untouched.
bool PackOrmImage(const ImageData* ao, const ImageData* roughness,
                  const ImageData* metallic, float defaultAo,
                  float defaultRoughness, float defaultMetallic, ImageData& output);

} // namespace eg
