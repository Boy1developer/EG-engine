#include <eg/engine/MaterialKey.hpp>

#include <bit>
#include <string_view>

namespace eg {

namespace {

// Two independent FNV-style accumulators: different seeds and odd primes,
// so a collision needs both 64-bit values to collide.
constexpr std::uint64_t kSeedHigh = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kSeedLow = 0x84222325cbf29ce4ULL;
constexpr std::uint64_t kPrimeHigh = 0x100000001b3ULL;
constexpr std::uint64_t kPrimeLow = 0x9e3779b185ebca87ULL;

struct HashState {
    std::uint64_t high = kSeedHigh;
    std::uint64_t low = kSeedLow;

    void Mix(const std::uint64_t value)
    {
        high = (high ^ value) * kPrimeHigh;
        low = (low ^ value) * kPrimeLow;
    }

    // The length first, so "ab" + "c" and "a" + "bc" differ.
    void MixText(const std::string_view text)
    {
        Mix(text.size());
        for (const char c : text)
            Mix(static_cast<std::uint64_t>(static_cast<unsigned char>(c)));
    }
};

} // namespace

bool MaterialHasSeparateMaps(const Material& material)
{
    return !material.roughnessMap.empty() || !material.metallicMap.empty() ||
        !material.aoMap.empty();
}

MaterialBindingKey ComputeMaterialBindingKey(const Material& material,
                                             const int variantIndex)
{
    HashState state;
    const std::string_view paths[] = {material.sourceFile, material.albedoMap,
        material.normalMap, material.ormMap, material.roughnessMap,
        material.metallicMap, material.aoMap, material.emissiveMap,
        material.heightMap, material.specularMap, material.detailMaskMap,
        material.detailAlbedoMap, material.detailNormalMap,
        material.clearCoatMaskMap, material.clearCoatRoughnessMap};
    for (const std::string_view path : paths)
        state.MixText(path);
    state.Mix(static_cast<std::uint64_t>(static_cast<std::uint32_t>(variantIndex)));
    if (MaterialHasSeparateMaps(material)) {
        state.Mix(std::bit_cast<std::uint32_t>(material.roughness));
        state.Mix(std::bit_cast<std::uint32_t>(material.metallic));
    }
    return {state.high, state.low};
}

std::size_t MaterialBindingKeyHash::operator()(const MaterialBindingKey& key) const noexcept
{
    std::uint64_t mixed =
        key.high ^ (key.low + 0x9e3779b97f4a7c15ULL + (key.high << 6U) + (key.high >> 2U));
    mixed ^= mixed >> 33U;
    mixed *= 0xff51afd7ed558ccdULL;
    mixed ^= mixed >> 33U;
    return static_cast<std::size_t>(mixed);
}

} // namespace eg
