#include <eg/engine/assets/ImageData.hpp>

#define STBI_MAX_DIMENSIONS 16384
#define STBI_FAILURE_USERMSG
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace eg {
namespace {

constexpr std::uintmax_t kMaximumCompressedBytes = 256U * 1024U * 1024U;
constexpr std::uint64_t kMaximumPixels = 64U * 1024U * 1024U;

void SetError(std::string* error, std::string message)
{
    if (error != nullptr) *error = std::move(message);
}

} // namespace

bool LoadImage(const std::filesystem::path& path, ImageData& image, std::string* error)
{
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
    if (sizeError || fileSize == 0 || fileSize > kMaximumCompressedBytes ||
        fileSize > static_cast<std::uintmax_t>(std::numeric_limits<int>::max())) {
        SetError(error, sizeError ? "Could not read image file size: " + sizeError.message()
                                  : "Image file is empty or exceeds the 256 MiB input limit.");
        return false;
    }

    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        SetError(error, "Could not open image file.");
        return false;
    }
    std::vector<stbi_uc> encoded(static_cast<std::size_t>(fileSize));
    stream.read(reinterpret_cast<char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    if (stream.gcount() != static_cast<std::streamsize>(encoded.size()) || stream.bad()) {
        SetError(error, "Failed while reading image file.");
        return false;
    }

    int sourceWidth = 0;
    int sourceHeight = 0;
    int sourceChannels = 0;
    const int encodedSize = static_cast<int>(encoded.size());
    if (stbi_info_from_memory(encoded.data(), encodedSize, &sourceWidth, &sourceHeight,
                              &sourceChannels) == 0 || sourceWidth <= 0 || sourceHeight <= 0 ||
        sourceWidth > STBI_MAX_DIMENSIONS || sourceHeight > STBI_MAX_DIMENSIONS) {
        const char* reason = stbi_failure_reason();
        SetError(error, std::string("Invalid or unsupported image: ") +
            (reason == nullptr ? "decoder rejected the file." : reason));
        return false;
    }
    const std::uint64_t pixelCount = static_cast<std::uint64_t>(sourceWidth) *
        static_cast<std::uint64_t>(sourceHeight);
    if (pixelCount > kMaximumPixels || pixelCount >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max() / 4U)) {
        SetError(error, "Decoded image exceeds the 64-megapixel safety limit.");
        return false;
    }

    int decodedWidth = 0;
    int decodedHeight = 0;
    int decodedChannels = 0;
    using DecodedPixels = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;
    DecodedPixels decoded(stbi_load_from_memory(encoded.data(), encodedSize, &decodedWidth,
        &decodedHeight, &decodedChannels, STBI_rgb_alpha), &stbi_image_free);
    if (!decoded || decodedWidth != sourceWidth || decodedHeight != sourceHeight) {
        const char* reason = stbi_failure_reason();
        SetError(error, std::string("Could not decode image: ") +
            (reason == nullptr ? "decoder rejected the pixel data." : reason));
        return false;
    }

    ImageData result;
    result.width = static_cast<std::uint32_t>(decodedWidth);
    result.height = static_cast<std::uint32_t>(decodedHeight);
    result.rgba.resize(static_cast<std::size_t>(pixelCount * 4U));
    std::memcpy(result.rgba.data(), decoded.get(), result.rgba.size());
    image = std::move(result);
    if (error != nullptr) error->clear();
    return true;
}

bool GenerateMipChain(const ImageData& image, const bool srgb, std::vector<ImageMip>& mips)
{
    if (image.width == 0 || image.height == 0 ||
        static_cast<std::uint64_t>(image.width) * image.height > kMaximumPixels ||
        image.rgba.size() != static_cast<std::size_t>(image.width) * image.height * 4U)
        return false;

    std::vector<ImageMip> result;
    result.push_back({image.width, image.height, image.rgba});
    const auto toLinear = [](float value) {
        return value <= 0.04045F ? value / 12.92F
                                : std::pow((value + 0.055F) / 1.055F, 2.4F);
    };
    const auto toSrgb = [](float value) {
        value = std::clamp(value, 0.0F, 1.0F);
        return value <= 0.0031308F ? value * 12.92F
                                  : 1.055F * std::pow(value, 1.0F / 2.4F) - 0.055F;
    };
    while (result.back().width > 1 || result.back().height > 1) {
        const ImageMip& source = result.back();
        ImageMip next;
        next.width = std::max(1U, source.width / 2U);
        next.height = std::max(1U, source.height / 2U);
        next.rgba.resize(static_cast<std::size_t>(next.width) * next.height * 4U);
        for (std::uint32_t y = 0; y < next.height; ++y) {
            for (std::uint32_t x = 0; x < next.width; ++x) {
                float sum[4]{};
                std::uint32_t count = 0;
                for (std::uint32_t oy = 0; oy < 2; ++oy) {
                    const std::uint32_t sy = y * 2U + oy;
                    if (sy >= source.height) continue;
                    for (std::uint32_t ox = 0; ox < 2; ++ox) {
                        const std::uint32_t sx = x * 2U + ox;
                        if (sx >= source.width) continue;
                        const std::size_t offset =
                            (static_cast<std::size_t>(sy) * source.width + sx) * 4U;
                        for (std::size_t channel = 0; channel < 4; ++channel) {
                            float sample = static_cast<float>(source.rgba[offset + channel]) / 255.0F;
                            if (srgb && channel < 3) sample = toLinear(sample);
                            sum[channel] += sample;
                        }
                        ++count;
                    }
                }
                const std::size_t destination =
                    (static_cast<std::size_t>(y) * next.width + x) * 4U;
                for (std::size_t channel = 0; channel < 4; ++channel) {
                    float value = sum[channel] / static_cast<float>(count);
                    if (srgb && channel < 3) value = toSrgb(value);
                    next.rgba[destination + channel] = static_cast<std::uint8_t>(
                        std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
                }
            }
        }
        result.push_back(std::move(next));
    }
    mips = std::move(result);
    return true;
}

} // namespace eg
