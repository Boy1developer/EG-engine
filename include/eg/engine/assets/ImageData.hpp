#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace eg {

struct ImageData {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
};

struct ImageMip {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
};

// Loads PNG, JPEG or TGA input as bounded, four-channel RGBA8 CPU data.
bool LoadImage(const std::filesystem::path& path, ImageData& image,
               std::string* error = nullptr);

// Builds a complete box-filtered mip chain. RGB samples are averaged in
// linear light when the source is sRGB; alpha and linear data stay linear.
bool GenerateMipChain(const ImageData& image, bool srgb, std::vector<ImageMip>& mips);

} // namespace eg
