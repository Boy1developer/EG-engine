#include <eg/engine/assets/ImageData.hpp>

#define STBI_MAX_DIMENSIONS 16384
#define STBI_FAILURE_USERMSG
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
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

} // namespace eg
