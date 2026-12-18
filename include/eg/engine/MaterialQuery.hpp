#pragma once

#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/Scene.hpp>

#include <algorithm>
#include <cmath>

namespace eg {

// Transparency queries shared by the event runtime and the editor. All of
// them are O(1) reads over the object's material (or its slots for models);
// nothing here involves the renderer or the derived bounds cache.

// Effective opacity at or below this reads as "fully invisible".
inline constexpr float kInvisibleOpacity = 0.001F;

inline float ClampOpacityValue(const float value)
{
    return SafeClamp(value, 0.0F, 1.0F);
}

// Registry entries backing the transparency queries, resolved once.
inline const MaterialPropertyInfo& MaterialOpacityProperty()
{
    static const MaterialPropertyInfo* info = FindMaterialProperty("opacity");
    return *info;
}

inline const MaterialPropertyInfo& MaterialAlphaCutoffProperty()
{
    static const MaterialPropertyInfo* info = FindMaterialProperty("alphaCutoff");
    return *info;
}

inline const MaterialPropertyInfo& MaterialTransmissionProperty()
{
    static const MaterialPropertyInfo* info = FindMaterialProperty("transmission");
    return *info;
}

// The alpha the shader outputs for one material: opaque and cutout surfaces
// always output 1 (cutout discards whole pixels instead), fade and
// transparent use the material opacity.
inline float EffectiveOpacity(const Material& material)
{
    if (material.surfaceType == SurfaceType::Fade ||
        material.surfaceType == SurfaceType::Transparent)
        return ClampOpacityValue(material.*MaterialOpacityProperty().number);
    return 1.0F;
}

inline bool MaterialBlends(const Material& material)
{
    return material.surfaceType == SurfaceType::Fade ||
        material.surfaceType == SurfaceType::Transparent;
}

// Whole-object opacity: primitives use their material, models their slots
// (minimum over slots, an empty slot list reads as opaque). Lights have no
// material and return false.
inline bool ObjectOpacity(const SceneObject& object, float& result)
{
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type == ObjectType::Model) {
        if (object.materialSlots.empty()) {
            result = 1.0F;
            return true;
        }
        float minimum = 1.0F;
        for (const Material& material : object.materialSlots)
            minimum = (std::min)(minimum, EffectiveOpacity(material));
        result = minimum;
        return true;
    }
    result = EffectiveOpacity(object.material);
    return true;
}

// True when any part of the object uses alpha blending (fade or transparent).
inline bool ObjectBlends(const SceneObject& object)
{
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type == ObjectType::Model) {
        return std::any_of(object.materialSlots.begin(), object.materialSlots.end(),
                           MaterialBlends);
    }
    return MaterialBlends(object.material);
}

inline bool ObjectFullyOpaque(const SceneObject& object)
{
    float opacity = 0.0F;
    return ObjectOpacity(object, opacity) && opacity >= 1.0F && !ObjectBlends(object);
}

// True when any slot (or the primitive material) has this surface type.
inline bool ObjectHasSurfaceType(const SceneObject& object, const SurfaceType type)
{
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type == ObjectType::Model) {
        return std::any_of(object.materialSlots.begin(), object.materialSlots.end(),
                           [type](const Material& material) {
                               return material.surfaceType == type;
                           });
    }
    return object.material.surfaceType == type;
}

// Aggregated alpha cutoff (minimum over slots) / transmission (maximum).
inline bool ObjectAlphaCutoff(const SceneObject& object, float& result)
{
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type == ObjectType::Model) {
        if (object.materialSlots.empty()) {
            result = 0.5F;
            return true;
        }
        float minimum = 1.0F;
        for (const Material& material : object.materialSlots)
            minimum = (std::min)(minimum, material.*MaterialAlphaCutoffProperty().number);
        result = minimum;
        return true;
    }
    result = object.material.*MaterialAlphaCutoffProperty().number;
    return true;
}

inline bool ObjectTransmission(const SceneObject& object, float& result)
{
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type == ObjectType::Model) {
        float maximum = 0.0F;
        for (const Material& material : object.materialSlots)
            maximum = (std::max)(maximum, material.*MaterialTransmissionProperty().number);
        result = maximum;
        return true;
    }
    result = object.material.*MaterialTransmissionProperty().number;
    return true;
}

// Transparency states: 0 fully opaque, 1 partially transparent, 2 fully
// invisible, 3 uses blending. valid is false for objects without a material.
inline bool ObjectTransparencyStateMatches(const SceneObject& object, const std::uint8_t mode,
                                           bool& valid)
{
    float opacity = 0.0F;
    if (!ObjectOpacity(object, opacity)) {
        valid = false;
        return false;
    }
    valid = true;
    switch (mode) {
    case 1: return opacity > kInvisibleOpacity && opacity < 1.0F;
    case 2: return opacity <= kInvisibleOpacity;
    case 3: return ObjectBlends(object);
    default: return opacity >= 1.0F && !ObjectBlends(object);
    }
}

// --- Registry-driven material reads ---------------------------------------
// slot 0 = all slots (a model aggregates its slots), slot k = slot k-1.
// Primitives and models without slots use SceneObject::material and accept
// only slot 0 or 1. Lights have no material. All reads are O(1) member
// reads: no allocation, no registry search (the entry is resolved at
// compile time by the caller).

template <typename Read>
inline bool ReadMaterialAggregate(const SceneObject& object, const std::uint8_t slot,
                                  const MaterialAggregate aggregate, Read read,
                                  float& result)
{
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type != ObjectType::Model || object.materialSlots.empty()) {
        if (slot > 1)
            return false;
        result = read(object.material);
        return true;
    }
    if (slot != 0) {
        if (slot - 1 >= object.materialSlots.size())
            return false;
        result = read(object.materialSlots[slot - 1]);
        return true;
    }
    if (aggregate == MaterialAggregate::First) {
        result = read(object.materialSlots.front());
        return true;
    }
    for (std::size_t index = 0; index < object.materialSlots.size(); ++index) {
        const float current = read(object.materialSlots[index]);
        // A non-finite slot wins so the caller reports the read as invalid
        // instead of hiding NaN behind the aggregate.
        if (!std::isfinite(current)) {
            result = current;
            return true;
        }
        result = index == 0 ? current : (std::min)(result, current);
    }
    return true;
}

inline bool ReadMaterialNumber(const MaterialPropertyInfo& property,
                               const SceneObject& object, const std::uint8_t slot,
                               float& result)
{
    if (property.target == MaterialTarget::Object) {
        result = object.*property.objectBoolean ? 1.0F : 0.0F;
        return true;
    }
    if (property.number == nullptr)
        return false;
    return ReadMaterialAggregate(object, slot, property.aggregate,
                                 [&property](const Material& material) {
                                     return material.*property.number;
                                 },
                                 result);
}

inline bool ReadMaterialColorChannel(const MaterialPropertyInfo& property,
                                     const SceneObject& object, const std::uint8_t slot,
                                     const std::uint8_t axis, float& result)
{
    if (property.target != MaterialTarget::Material || property.color == nullptr)
        return false;
    return ReadMaterialAggregate(object, slot, property.aggregate,
                                 [&property, axis](const Material& material) {
                                     const Vec3 color = material.*property.color;
                                     return axis == 1 ? color.y : axis == 2 ? color.z : color.x;
                                 },
                                 result);
}

inline float MaterialChoiceValueOf(const MaterialPropertyInfo& property,
                                   const Material& material)
{
    if (property.type == MaterialPropertyType::Bool)
        return material.*property.boolean ? 1.0F : 0.0F;
    return static_cast<float>(property.intGetter(material));
}

inline bool ReadMaterialChoice(const MaterialPropertyInfo& property, const SceneObject& object,
                               const std::uint8_t slot, int& result)
{
    if (property.target == MaterialTarget::Object) {
        result = object.*property.objectBoolean ? 1 : 0;
        return true;
    }
    float value = 0.0F;
    if (!ReadMaterialAggregate(object, slot, property.aggregate,
                               [&property](const Material& material) {
                                   return MaterialChoiceValueOf(property, material);
                               },
                               value) ||
        !std::isfinite(value))
        return false;
    result = static_cast<int>(value);
    return true;
}

inline bool ReadMaterialTexture(const MaterialPropertyInfo& property,
                                const SceneObject& object, const std::uint8_t slot,
                                std::string_view& result)
{
    if (property.target != MaterialTarget::Material || property.texture == nullptr)
        return false;
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type != ObjectType::Model || object.materialSlots.empty()) {
        if (slot > 1)
            return false;
        result = object.material.*property.texture;
        return true;
    }
    if (slot == 0) {
        result = object.materialSlots.front().*property.texture;
        return true;
    }
    if (slot - 1 >= object.materialSlots.size())
        return false;
    result = object.materialSlots[slot - 1].*property.texture;
    return true;
}

// The single slot a First-aggregate read uses (slot 0 = the first slot).
inline bool FirstTargetSlot(const SceneObject& object, const std::uint8_t slot,
                            std::uint8_t& actualSlot)
{
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type != ObjectType::Model || object.materialSlots.empty()) {
        if (slot > 1)
            return false;
        actualSlot = 0;
        return true;
    }
    if (slot == 0) {
        actualSlot = 1;
        return true;
    }
    if (slot - 1 >= object.materialSlots.size())
        return false;
    actualSlot = slot;
    return true;
}

// Calls visit(actualSlot) for every slot a row targets: 0 is the single
// material of a primitive or slot-less model, k is model slot k-1.
template <typename Visit>
inline bool ForEachTargetSlot(const SceneObject& object, const std::uint8_t slot, Visit visit)
{
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type != ObjectType::Model || object.materialSlots.empty()) {
        if (slot > 1)
            return false;
        visit(std::uint8_t{0});
        return true;
    }
    if (slot == 0) {
        for (std::size_t index = 0; index < object.materialSlots.size(); ++index)
            visit(static_cast<std::uint8_t>(index + 1));
        return true;
    }
    if (slot - 1 >= object.materialSlots.size())
        return false;
    visit(slot);
    return true;
}

inline Material* MaterialForSlot(SceneObject& object, const std::uint8_t actualSlot)
{
    if (object.type != ObjectType::Model || object.materialSlots.empty())
        return actualSlot == 0 ? &object.material : nullptr;
    return actualSlot >= 1 && actualSlot - 1 < object.materialSlots.size()
        ? &object.materialSlots[actualSlot - 1]
        : nullptr;
}

inline const Material* MaterialForSlot(const SceneObject& object, const std::uint8_t actualSlot)
{
    if (object.type != ObjectType::Model || object.materialSlots.empty())
        return actualSlot == 0 ? &object.material : nullptr;
    return actualSlot >= 1 && actualSlot - 1 < object.materialSlots.size()
        ? &object.materialSlots[actualSlot - 1]
        : nullptr;
}

// Applies write(material, actualSlot) to every targeted slot independently.
template <typename Write>
inline bool ForEachMaterialSlot(SceneObject& object, const std::uint8_t slot, Write write)
{
    return ForEachTargetSlot(object, slot, [&object, &write](const std::uint8_t actualSlot) {
        if (Material* material = MaterialForSlot(object, actualSlot))
            write(*material, actualSlot);
    });
}

} // namespace eg
