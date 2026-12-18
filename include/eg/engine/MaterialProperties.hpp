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
};

// Material fields that are deliberately not controllable, with the reason.
struct MaterialPropertyExclusion {
    std::string_view id;
    std::string_view reason;
};

std::span<const MaterialPropertyInfo> MaterialProperties();
const MaterialPropertyInfo* FindMaterialProperty(std::string_view id);
std::span<const MaterialPropertyExclusion> ExcludedMaterialProperties();

// The material validity rule shared by the scene/material serializers and
// the event runtime writes: a write must never produce a material the
// editor could not save and load again.
bool IsValidMaterial(const Material& material);
bool IsValidMaterialColor(const Vec3& color);
bool IsValidMaterialEmissive(const Vec3& emissive);

} // namespace eg
