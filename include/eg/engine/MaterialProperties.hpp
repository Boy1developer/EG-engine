#pragma once

#include <eg/engine/Scene.hpp>

#include <cstdint>
#include <span>
#include <string_view>

namespace eg {

// PBR material property registry: the single source of truth for the stable
// ids, ranges, editor contents and accessors of every material value that
// events can read or write. Adding a property later is one table row.
//
// Ids are the Material field names (camelCase) and are the file contract:
// they are never renamed, only appended.

enum class MaterialPropertyType : std::uint8_t {
    Number,
    Color,
    Choice,
    Bool,
    Channel,
    Texture,
};

// Downstream cost of a write (MATERIAL_CONTROL_PLAN section 6): shader
// constant only, pipeline variant, texture binding, or shadow-map key.
enum class MaterialCost : std::uint8_t { Constant, PipelineVariant, Binding, ShadowKey };

// How a read aggregates a model's slots (a single slot is its own value).
enum class MaterialAggregate : std::uint8_t { First, Min };

// Object-target properties live on SceneObject (castShadow, receiveShadow).
enum class MaterialTarget : std::uint8_t { Material, Object };

// Accessors for enum/bool/channel properties, stored as one integer.
using MaterialIntGetter = int (*)(const Material&);
using MaterialIntSetter = void (*)(Material&, int);

struct MaterialPropertyInfo {
    std::string_view id;
    std::string_view label;
    std::string_view category;
    MaterialPropertyType type = MaterialPropertyType::Number;
    MaterialCost cost = MaterialCost::Constant;
    MaterialAggregate aggregate = MaterialAggregate::First;
    MaterialTarget target = MaterialTarget::Material;
    // Hard range for numbers and colors; the value range for choices,
    // bools and channels (stored as int).
    float minimum = 0.0F;
    float maximum = 0.0F;
    float Material::* number = nullptr;
    Vec3 Material::* color = nullptr;
    bool Material::* boolean = nullptr;
    std::string Material::* texture = nullptr;
    MaterialIntGetter intGetter = nullptr;
    MaterialIntSetter intSetter = nullptr;
    bool SceneObject::* objectBoolean = nullptr;
    // Display names for Choice/Bool/Channel values, indexed from minimum.
    std::span<const std::string_view> choices;
};

// Material fields that are deliberately not controllable, with the reason.
struct MaterialPropertyExclusion {
    std::string_view id;
    std::string_view reason;
};

std::span<const MaterialPropertyInfo> MaterialProperties();
const MaterialPropertyInfo* FindMaterialProperty(std::string_view id);
std::span<const MaterialPropertyExclusion> ExcludedMaterialProperties();

// Event rows address a property by its 1-based table index so a default row
// (0) does not depend on the table order; files always store the stable id.
// MaterialPropertyIndex returns 0 for an unknown id.
std::uint16_t MaterialPropertyIndex(std::string_view id);
const MaterialPropertyInfo* MaterialPropertyAt(std::uint16_t index);

// The mode stored in a Condition/Action for a Choice, Bool or Channel
// property: the plain value, except channels, which store value + 1 so the
// mode is never negative (0 = unused channel).
std::uint8_t MaterialChoiceMode(const MaterialPropertyInfo& property, int value);
int MaterialChoiceValue(const MaterialPropertyInfo& property, std::uint8_t mode);
// A Choice, Bool or Channel property holds a discrete value, and mode is one
// of its stored values.
bool MaterialChoiceProperty(const MaterialPropertyInfo& property);
bool MaterialChoiceModeValid(const MaterialPropertyInfo& property, std::uint8_t mode);

// Pipeline variant of a material: blend index * 3 + cull index. Blend:
// opaque/cutout 0, fade 1, transparent 2; cull: front 0, back 1, both 2.
inline constexpr std::size_t kMaterialVariantCount = 9;
int MaterialVariantIndex(const Material& material);

// Texture paths written by events must stay inside the project: relative,
// forward slashes only, no drive letters, empty, "." or ".." segments, and an
// extension LoadImage supports (png, jpg, jpeg, tga).
inline constexpr std::size_t kMaxMaterialTexturePathLength = 1024;
bool IsValidMaterialTexturePath(std::string_view path);

// Stable 64-bit hash of a texture path (FNV-1a): texture state compares by
// hash in Tick instead of by string compare.
inline constexpr std::uint64_t kMaterialTextureHashOffset = 14695981039346656037ULL;
inline constexpr std::uint64_t kMaterialTextureHashPrime = 1099511628211ULL;
inline std::uint64_t MaterialTextureHash(const std::string_view path)
{
    std::uint64_t hash = kMaterialTextureHashOffset;
    for (const char c : path) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(c));
        hash *= kMaterialTextureHashPrime;
    }
    return hash;
}

// The material validity rule shared by the scene/material serializers and
// the event runtime writes: a write must never produce a material the
// editor could not save and load again.
bool IsValidMaterial(const Material& material);
bool IsValidMaterialColor(const Vec3& color);
bool IsValidMaterialEmissive(const Vec3& emissive);

} // namespace eg
