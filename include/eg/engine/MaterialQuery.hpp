#pragma once

#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/Scene.hpp>

#include <algorithm>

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

// The alpha the shader outputs for one material: opaque and cutout surfaces
// always output 1 (cutout discards whole pixels instead), fade and
// transparent use the material opacity.
inline float EffectiveOpacity(const Material& material)
{
    if (material.surfaceType == SurfaceType::Fade ||
        material.surfaceType == SurfaceType::Transparent)
        return ClampOpacityValue(material.opacity);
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
            minimum = (std::min)(minimum, material.alphaCutoff);
        result = minimum;
        return true;
    }
    result = object.material.alphaCutoff;
    return true;
}

inline bool ObjectTransmission(const SceneObject& object, float& result)
{
    if (object.type == ObjectType::DirectionalLight)
        return false;
    if (object.type == ObjectType::Model) {
        float maximum = 0.0F;
        for (const Material& material : object.materialSlots)
            maximum = (std::max)(maximum, material.transmission);
        result = maximum;
        return true;
    }
    result = object.material.transmission;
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

} // namespace eg
