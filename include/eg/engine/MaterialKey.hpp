#pragma once

#include <eg/engine/Scene.hpp>

#include <cstddef>
#include <cstdint>

namespace eg {

// Allocation-free identity of one renderer material binding: the material's
// texture paths (and source file), the pipeline variant, and the scalars the
// renderer bakes into a packed texture. Two independent 64-bit hashes make
// collisions negligible, so the renderer can key its binding cache by value
// instead of building a std::string per draw.

struct MaterialBindingKey {
    std::uint64_t high = 0;
    std::uint64_t low = 0;
    bool operator==(const MaterialBindingKey&) const = default;
};

struct MaterialBindingKeyHash {
    std::size_t operator()(const MaterialBindingKey& key) const noexcept;
};

// True when the separate channel maps are set: the renderer packs them with
// the roughness/metallic scalars, so those scalars become part of the key.
bool MaterialHasSeparateMaps(const Material& material);

// Hash of everything a binding depends on: every texture path, sourceFile,
// the variant index, and roughness/metallic only with separate maps
// (occlusionStrength is never baked into the packed texture).
MaterialBindingKey ComputeMaterialBindingKey(const Material& material, int variantIndex);

} // namespace eg
