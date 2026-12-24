#include <eg/engine/SceneSerializer.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#include "EventRowJson.hpp"
#include "JsonText.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace eg {
namespace {

// The JSON document parser and the generic JSON helpers live in JsonText.hpp
// so the event clipboard parses with the same implementation.
using json::Find;
using json::JsonParser;
using json::JsonValue;
using json::ReadId;
using json::ReadOptionalBool;
using json::ReadOptionalInt;
using json::ReadString;
using json::SetError;
using json::WriteEscaped;

// v19: adds the at-beginning-of-scene, scene-exists and game-just-resumed
//      condition kinds.
// v18: adds the compare-two-strings condition kind (string expressions).
// v17: adds the optional condition "secondValue" (compare two numbers) and
//      the trigger-once condition kind.
// v16: adds the optional condition "depth" (And/Or/Not condition trees).
// v15: adds the delete object action to event rows.
// v14: adds the create object action to event rows.
// v13: adds the directional light numbers and the light condition/action
//      kinds to event rows.
// v12: adds the optional event "depth" (sub-events).
// v11: adds the optional mouse fields to event sheet rows ("button").
// v10: adds the optional "eventSheet" key (per-scene visual logic).
// v9: stored asset paths are relative to the project root. The loader keeps
// reading v1-v8, whose paths stay relative to the scene file as before.
constexpr std::uint64_t kSceneFormatVersion = 20;
constexpr std::size_t kMaximumDocumentBytes = 64U * 1024U * 1024U;

bool WriteFloat(std::ostream& stream, const float value)
{
    if (!std::isfinite(value)) return false;
    stream << std::setprecision(std::numeric_limits<float>::max_digits10) << value;
    return static_cast<bool>(stream);
}

bool WriteVec3(std::ostream& stream, const Vec3& value)
{
    stream.put('[');
    if (!WriteFloat(stream, value.x)) return false;
    stream.put(',');
    if (!WriteFloat(stream, value.y)) return false;
    stream.put(',');
    if (!WriteFloat(stream, value.z)) return false;
    stream.put(']');
    return static_cast<bool>(stream);
}

bool ReadFloat(const JsonValue::Object& object, const std::string_view key, float& result,
               const float minimum, const float maximum)
{
    const JsonValue* value = Find(object, key);
    const auto* number = value == nullptr ? nullptr : std::get_if<double>(&value->value);
    if (number == nullptr || !std::isfinite(*number) || *number < minimum || *number > maximum ||
        *number < -std::numeric_limits<float>::max() ||
        *number > std::numeric_limits<float>::max())
        return false;
    result = static_cast<float>(*number);
    return std::isfinite(result);
}
bool ReadOptionalString(const JsonValue::Object& object, const std::string_view key,
                        std::string& result)
{
    if (Find(object, key) == nullptr) {
        result.clear();
        return true;
    }
    return ReadString(object, key, result);
}

bool ReadVec3(const JsonValue::Object& object, const std::string_view key, Vec3& result)
{
    const JsonValue* value = Find(object, key);
    if (value == nullptr) return false;
    const auto* array = std::get_if<JsonValue::Array>(&value->value);
    if (array == nullptr || array->size() != 3) return false;
    std::array<float, 3> components{};
    for (std::size_t i = 0; i < components.size(); ++i) {
        const auto* number = std::get_if<double>(&(*array)[i].value);
        if (number == nullptr || !std::isfinite(*number) ||
            *number < -std::numeric_limits<float>::max() ||
            *number > std::numeric_limits<float>::max()) return false;
        components[i] = static_cast<float>(*number);
        if (!std::isfinite(components[i])) return false;
    }
    result = {components[0], components[1], components[2]};
    return true;
}

// Optional variants for fields added in newer format versions: a missing
// key keeps the caller's default value (backward compatibility with files
// written before the field existed).
bool ReadOptionalFloat(const JsonValue::Object& object, const std::string_view key,
                       float& result, const float minimum, const float maximum)
{
    if (Find(object, key) == nullptr) return true;
    return ReadFloat(object, key, result, minimum, maximum);
}
bool ReadOptionalVec3(const JsonValue::Object& object, const std::string_view key,
                      Vec3& result)
{
    if (Find(object, key) == nullptr) return true;
    return ReadVec3(object, key, result);
}

bool ReadMaterialObject(const JsonValue::Object& material, Material& result,
                        const std::uint64_t formatVersion)
{
    if (formatVersion < 4) {
        if (!ReadVec3(material, "color", result.baseColor) ||
            !ReadFloat(material, "roughness", result.roughness, 0.0F, 1.0F))
            return false;
    } else if (!ReadVec3(material, "baseColor", result.baseColor) ||
               !ReadFloat(material, "metallic", result.metallic, 0.0F, 1.0F) ||
               !ReadFloat(material, "roughness", result.roughness, 0.0F, 1.0F) ||
               !ReadVec3(material, "emissive", result.emissive) ||
               !ReadFloat(material, "normalScale", result.normalScale, 0.0F,
                          std::numeric_limits<float>::max()) ||
               !ReadFloat(material, "occlusionStrength", result.occlusionStrength,
                          0.0F, 1.0F) ||
               !ReadString(material, "albedoMap", result.albedoMap) ||
               !ReadString(material, "normalMap", result.normalMap) ||
               !ReadString(material, "ormMap", result.ormMap) ||
               !ReadOptionalString(material, "roughnessMap", result.roughnessMap) ||
               !ReadOptionalString(material, "metallicMap", result.metallicMap) ||
               !ReadOptionalString(material, "aoMap", result.aoMap) ||
               !ReadString(material, "emissiveMap", result.emissiveMap) ||
               !ReadString(material, "sourceFile", result.sourceFile)) {
        return false;
    }
    if (formatVersion >= 7) {
        // Extended PBR fields (surface/workflow/UV/detail/advanced layers).
        // All optional so v7 files missing a key still load with defaults.
        int surfaceType = static_cast<int>(result.surfaceType);
        int renderFace = static_cast<int>(result.renderFace);
        int workflow = static_cast<int>(result.workflow);
        int smoothnessSource = static_cast<int>(result.smoothnessSource);
        int aoChannel = result.aoChannel;
        int roughnessChannel = result.roughnessChannel;
        int metallicChannel = result.metallicChannel;
        const float floatMax = std::numeric_limits<float>::max();
        if (!ReadOptionalFloat(material, "opacity", result.opacity, 0.0F, 1.0F) ||
            !ReadOptionalFloat(material, "alphaCutoff", result.alphaCutoff, 0.0F, 1.0F) ||
            !ReadOptionalInt(material, "surfaceType", surfaceType, 0, 3) ||
            !ReadOptionalInt(material, "renderFace", renderFace, 0, 2) ||
            !ReadOptionalBool(material, "castShadows", result.castShadows) ||
            !ReadOptionalBool(material, "receiveShadows", result.receiveShadows) ||
            !ReadOptionalFloat(material, "emissionIntensity", result.emissionIntensity,
                               0.0F, floatMax) ||
            !ReadOptionalBool(material, "emissionEnabled", result.emissionEnabled) ||
            !ReadOptionalVec3(material, "specularColor", result.specularColor) ||
            !ReadOptionalString(material, "specularMap", result.specularMap) ||
            !ReadOptionalFloat(material, "ior", result.ior, 1.0F, 4.0F) ||
            !ReadOptionalBool(material, "specularHighlights", result.specularHighlights) ||
            !ReadOptionalBool(material, "environmentReflections",
                              result.environmentReflections) ||
            !ReadOptionalInt(material, "workflow", workflow, 0, 1) ||
            !ReadOptionalInt(material, "smoothnessSource", smoothnessSource, 0, 2) ||
            !ReadOptionalBool(material, "invertSmoothness", result.invertSmoothness) ||
            !ReadOptionalInt(material, "aoChannel", aoChannel, -1, 2) ||
            !ReadOptionalInt(material, "roughnessChannel", roughnessChannel, -1, 2) ||
            !ReadOptionalInt(material, "metallicChannel", metallicChannel, -1, 2) ||
            !ReadOptionalString(material, "heightMap", result.heightMap) ||
            !ReadOptionalFloat(material, "heightScale", result.heightScale, 0.0F, 10.0F) ||
            !ReadOptionalFloat(material, "mainTilingU", result.mainTilingU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "mainTilingV", result.mainTilingV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "mainOffsetU", result.mainOffsetU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "mainOffsetV", result.mainOffsetV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "emissiveTilingU", result.emissiveTilingU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "emissiveTilingV", result.emissiveTilingV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "emissiveOffsetU", result.emissiveOffsetU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "emissiveOffsetV", result.emissiveOffsetV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "detailTilingU", result.detailTilingU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "detailTilingV", result.detailTilingV, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "detailOffsetU", result.detailOffsetU, -10000.0F, 10000.0F) ||
            !ReadOptionalFloat(material, "detailOffsetV", result.detailOffsetV, -10000.0F, 10000.0F) ||
            !ReadOptionalBool(material, "triplanar", result.triplanar) ||
            !ReadOptionalFloat(material, "triplanarSharpness", result.triplanarSharpness,
                               0.0F, 64.0F) ||
            !ReadOptionalString(material, "detailMaskMap", result.detailMaskMap) ||
            !ReadOptionalString(material, "detailAlbedoMap", result.detailAlbedoMap) ||
            !ReadOptionalString(material, "detailNormalMap", result.detailNormalMap) ||
            !ReadOptionalFloat(material, "detailNormalScale", result.detailNormalScale,
                               0.0F, floatMax) ||
            !ReadOptionalFloat(material, "clearCoat", result.clearCoat, 0.0F, 1.0F) ||
            !ReadOptionalFloat(material, "clearCoatSmoothness", result.clearCoatSmoothness,
                               0.0F, 1.0F) ||
            !ReadOptionalString(material, "clearCoatMaskMap", result.clearCoatMaskMap) ||
            !ReadOptionalString(material, "clearCoatRoughnessMap",
                                result.clearCoatRoughnessMap) ||
            !ReadOptionalFloat(material, "anisotropy", result.anisotropy, -1.0F, 1.0F) ||
            !ReadOptionalFloat(material, "anisotropyRotation", result.anisotropyRotation,
                               -3600.0F, 3600.0F) ||
            !ReadOptionalVec3(material, "sheenColor", result.sheenColor) ||
            !ReadOptionalFloat(material, "sheenRoughness", result.sheenRoughness, 0.0F, 1.0F) ||
            !ReadOptionalFloat(material, "transmission", result.transmission, 0.0F, 1.0F) ||
            !ReadOptionalFloat(material, "thickness", result.thickness, 0.0F, 1000.0F)) {
            return false;
        }
        result.surfaceType = static_cast<SurfaceType>(surfaceType);
        result.renderFace = static_cast<RenderFace>(renderFace);
        result.workflow = static_cast<MaterialWorkflow>(workflow);
        result.smoothnessSource = static_cast<SmoothnessSource>(smoothnessSource);
        result.aoChannel = static_cast<std::int8_t>(aoChannel);
        result.roughnessChannel = static_cast<std::int8_t>(roughnessChannel);
        result.metallicChannel = static_cast<std::int8_t>(metallicChannel);
    }
    return IsValidMaterialColor(result.baseColor) && IsValidMaterialEmissive(result.emissive);
}

bool ReadObject(const JsonValue& value, SceneObject& result, const std::uint64_t formatVersion)
{
    const auto* object = std::get_if<JsonValue::Object>(&value.value);
    if (object == nullptr) return false;
    std::string idText;
    std::string typeText;
    if (!ReadString(*object, "id", idText) || !ReadString(*object, "type", typeText) ||
        !ReadString(*object, "name", result.name)) return false;
    const auto [ptr, error] = std::from_chars(idText.data(), idText.data() + idText.size(), result.id);
    if (error != std::errc{} || ptr != idText.data() + idText.size() || result.id == 0) return false;
    if (formatVersion >= 5) {
        std::string templateIdText;
        if (!ReadString(*object, "templateId", templateIdText)) return false;
        const auto [templatePtr, templateError] = std::from_chars(
            templateIdText.data(), templateIdText.data() + templateIdText.size(), result.templateId);
        if (templateError != std::errc{} || templatePtr != templateIdText.data() + templateIdText.size())
            return false;
    }
    if (formatVersion >= 2) {
        std::string parentIdText;
        if (!ReadString(*object, "parentId", parentIdText)) return false;
        const auto [parentPtr, parentError] = std::from_chars(
            parentIdText.data(), parentIdText.data() + parentIdText.size(), result.parentId);
        if (parentError != std::errc{} || parentPtr != parentIdText.data() + parentIdText.size())
            return false;
    }
    const auto type = ObjectTypeFromString(typeText);
    if (!type) return false;
    result.type = *type;

    const JsonValue* transformValue = Find(*object, "transform");
    if (transformValue == nullptr) return false;
    const auto* transform = std::get_if<JsonValue::Object>(&transformValue->value);
    if (transform == nullptr || !ReadVec3(*transform, "position", result.transform.position) ||
        !ReadVec3(*transform, "rotation", result.transform.rotation) ||
        !ReadVec3(*transform, "scale", result.transform.scale)) return false;
    if (formatVersion >= 3) {
        const JsonValue* materialValue = Find(*object, "material");
        if (materialValue == nullptr) return false;
        const auto* material = std::get_if<JsonValue::Object>(&materialValue->value);
        if (material == nullptr || !ReadMaterialObject(*material, result.material, formatVersion))
            return false;
    }
    if (formatVersion >= 6) {
        if (!ReadString(*object, "modelPath", result.modelPath)) return false;
        std::string hashText;
        if (!ReadString(*object, "modelHash", hashText)) return false;
        const auto [hashPtr, hashError] = std::from_chars(
            hashText.data(), hashText.data() + hashText.size(), result.modelHash);
        if (hashError != std::errc{} || hashPtr != hashText.data() + hashText.size())
            return false;
        const JsonValue* slotsValue = Find(*object, "materialSlots");
        const auto* slots = slotsValue == nullptr ? nullptr
            : std::get_if<JsonValue::Array>(&slotsValue->value);
        if (slots == nullptr) return false;
        result.materialSlots.clear();
        result.materialSlots.reserve(slots->size());
        for (const JsonValue& slotValue : *slots) {
            const auto* slotObject = std::get_if<JsonValue::Object>(&slotValue.value);
            Material slot;
            if (slotObject == nullptr ||
                !ReadMaterialObject(*slotObject, slot, formatVersion))
                return false;
            result.materialSlots.push_back(std::move(slot));
        }
    }
    if (formatVersion >= 8) {
        // Per-object shadow flags and directional light settings (v8);
        // older files simply keep the defaults (flags on, default light).
        if (!ReadOptionalBool(*object, "castShadow", result.castShadow) ||
            !ReadOptionalBool(*object, "receiveShadow", result.receiveShadow))
            return false;
        if (result.type == ObjectType::DirectionalLight) {
            const JsonValue* lightValue = Find(*object, "directionalLight");
            if (lightValue != nullptr) {
                const auto* lightObject =
                    std::get_if<JsonValue::Object>(&lightValue->value);
                if (lightObject == nullptr) return false;
                DirectionalLight light = result.directionalLight;
                if (Find(*lightObject, "shadowQuality") != nullptr) {
                    std::string qualityName;
                    if (!ReadString(*lightObject, "shadowQuality", qualityName) ||
                        !ShadowQualityFromName(qualityName, light.shadowQuality))
                        return false;
                }
                if (!ReadOptionalBool(*lightObject, "enabled", light.enabled) ||
                    !ReadOptionalVec3(*lightObject, "color", light.color) ||
                    !ReadOptionalFloat(*lightObject, "intensity", light.intensity, 0.0F,
                                        16.0F) ||
                    !ReadOptionalBool(*lightObject, "shadowsEnabled",
                                       light.shadowsEnabled) ||
                    !ReadOptionalFloat(*lightObject, "shadowStrength",
                                        light.shadowStrength, 0.0F, 1.0F) ||
                    !ReadOptionalFloat(*lightObject, "shadowBias", light.shadowBias,
                                        0.0F, 0.1F) ||
                    !ReadOptionalBool(*lightObject, "showShadowVolume",
                                       light.showShadowVolume) ||
                    !IsValidMaterialColor(light.color))
                    return false;
                result.directionalLight = light;
            }
        }
    }
    return true;
}

bool ReadHemisphereLight(const JsonValue& value, HemisphereLight& result)
{
    const auto* object = std::get_if<JsonValue::Object>(&value.value);
    if (object == nullptr) return false;
    std::string idText;
    if (!ReadString(*object, "id", idText) || !ReadString(*object, "name", result.name))
        return false;
    const auto [ptr, error] = std::from_chars(idText.data(),
                                              idText.data() + idText.size(), result.id);
    if (error != std::errc{} || ptr != idText.data() + idText.size() || result.id == 0 ||
        result.id == std::numeric_limits<std::uint64_t>::max())
        return false;
    if (!ReadOptionalBool(*object, "enabled", result.enabled) ||
        !ReadOptionalVec3(*object, "skyColor", result.skyColor) ||
        !ReadOptionalVec3(*object, "groundColor", result.groundColor) ||
        !ReadOptionalVec3(*object, "up", result.up) ||
        !ReadOptionalFloat(*object, "intensity", result.intensity, 0.0F, 8.0F) ||
        !IsValidMaterialColor(result.skyColor) || !IsValidMaterialColor(result.groundColor) ||
        !std::isfinite(result.up.x) || !std::isfinite(result.up.y) ||
        !std::isfinite(result.up.z))
        return false;
    return true;
}


} // namespace

namespace {

bool WriteMaterialObject(std::ostringstream& stream, const Material& material,
                         const char* materialError, std::string* error)
{
    if (!IsValidMaterial(material)) {
        SetError(error, materialError);
        return false;
    }
    stream << "{\"baseColor\": ";
    if (!WriteVec3(stream, material.baseColor)) {
        SetError(error, "Scene contains an invalid material color.");
        return false;
    }
    stream << ", \"metallic\": ";
    if (!WriteFloat(stream, material.metallic)) return false;
    stream << ", \"roughness\": ";
    if (!WriteFloat(stream, material.roughness)) return false;
    stream << ", \"emissive\": ";
    if (!WriteVec3(stream, material.emissive)) return false;
    stream << ", \"normalScale\": ";
    if (!WriteFloat(stream, material.normalScale)) return false;
    stream << ", \"occlusionStrength\": ";
    if (!WriteFloat(stream, material.occlusionStrength)) return false;
    stream << ", \"albedoMap\": ";
    WriteEscaped(stream, material.albedoMap);
    stream << ", \"normalMap\": ";
    WriteEscaped(stream, material.normalMap);
    stream << ", \"ormMap\": ";
    WriteEscaped(stream, material.ormMap);
    stream << ", \"roughnessMap\": ";
    WriteEscaped(stream, material.roughnessMap);
    stream << ", \"metallicMap\": ";
    WriteEscaped(stream, material.metallicMap);
    stream << ", \"aoMap\": ";
    WriteEscaped(stream, material.aoMap);
    stream << ", \"emissiveMap\": ";
    WriteEscaped(stream, material.emissiveMap);
    stream << ", \"sourceFile\": ";
    WriteEscaped(stream, material.sourceFile);
    // Extended PBR fields (scene format v7); readers for older versions use
    // the Material defaults above.
    const auto writeFloatField = [&stream](const char* key, const float value) {
        stream << ", \"" << key << "\": ";
        return WriteFloat(stream, value);
    };
    const auto writeBoolField = [&stream](const char* key, const bool value) {
        stream << ", \"" << key << "\": " << (value ? "true" : "false");
        return static_cast<bool>(stream);
    };
    const auto writeIntField = [&stream](const char* key, const int value) {
        stream << ", \"" << key << "\": " << value;
        return static_cast<bool>(stream);
    };
    const auto writeStringField = [&stream](const char* key, const std::string& value) {
        stream << ", \"" << key << "\": ";
        WriteEscaped(stream, value);
        return static_cast<bool>(stream);
    };
    const auto writeVec3Field = [&stream](const char* key, const Vec3& value) {
        stream << ", \"" << key << "\": ";
        return WriteVec3(stream, value);
    };
    if (!writeFloatField("opacity", material.opacity) ||
        !writeFloatField("alphaCutoff", material.alphaCutoff) ||
        !writeIntField("surfaceType", static_cast<int>(material.surfaceType)) ||
        !writeIntField("renderFace", static_cast<int>(material.renderFace)) ||
        !writeBoolField("castShadows", material.castShadows) ||
        !writeBoolField("receiveShadows", material.receiveShadows) ||
        !writeFloatField("emissionIntensity", material.emissionIntensity) ||
        !writeBoolField("emissionEnabled", material.emissionEnabled) ||
        !writeVec3Field("specularColor", material.specularColor) ||
        !writeStringField("specularMap", material.specularMap) ||
        !writeFloatField("ior", material.ior) ||
        !writeBoolField("specularHighlights", material.specularHighlights) ||
        !writeBoolField("environmentReflections", material.environmentReflections) ||
        !writeIntField("workflow", static_cast<int>(material.workflow)) ||
        !writeIntField("smoothnessSource", static_cast<int>(material.smoothnessSource)) ||
        !writeBoolField("invertSmoothness", material.invertSmoothness) ||
        !writeIntField("aoChannel", material.aoChannel) ||
        !writeIntField("roughnessChannel", material.roughnessChannel) ||
        !writeIntField("metallicChannel", material.metallicChannel) ||
        !writeStringField("heightMap", material.heightMap) ||
        !writeFloatField("heightScale", material.heightScale) ||
        !writeFloatField("mainTilingU", material.mainTilingU) ||
        !writeFloatField("mainTilingV", material.mainTilingV) ||
        !writeFloatField("mainOffsetU", material.mainOffsetU) ||
        !writeFloatField("mainOffsetV", material.mainOffsetV) ||
        !writeFloatField("emissiveTilingU", material.emissiveTilingU) ||
        !writeFloatField("emissiveTilingV", material.emissiveTilingV) ||
        !writeFloatField("emissiveOffsetU", material.emissiveOffsetU) ||
        !writeFloatField("emissiveOffsetV", material.emissiveOffsetV) ||
        !writeFloatField("detailTilingU", material.detailTilingU) ||
        !writeFloatField("detailTilingV", material.detailTilingV) ||
        !writeFloatField("detailOffsetU", material.detailOffsetU) ||
        !writeFloatField("detailOffsetV", material.detailOffsetV) ||
        !writeBoolField("triplanar", material.triplanar) ||
        !writeFloatField("triplanarSharpness", material.triplanarSharpness) ||
        !writeStringField("detailMaskMap", material.detailMaskMap) ||
        !writeStringField("detailAlbedoMap", material.detailAlbedoMap) ||
        !writeStringField("detailNormalMap", material.detailNormalMap) ||
        !writeFloatField("detailNormalScale", material.detailNormalScale) ||
        !writeFloatField("clearCoat", material.clearCoat) ||
        !writeFloatField("clearCoatSmoothness", material.clearCoatSmoothness) ||
        !writeStringField("clearCoatMaskMap", material.clearCoatMaskMap) ||
        !writeStringField("clearCoatRoughnessMap", material.clearCoatRoughnessMap) ||
        !writeFloatField("anisotropy", material.anisotropy) ||
        !writeFloatField("anisotropyRotation", material.anisotropyRotation) ||
        !writeVec3Field("sheenColor", material.sheenColor) ||
        !writeFloatField("sheenRoughness", material.sheenRoughness) ||
        !writeFloatField("transmission", material.transmission) ||
        !writeFloatField("thickness", material.thickness)) {
        SetError(error, "Scene contains an invalid extended PBR value.");
        return false;
    }
    stream.put('}');
    return static_cast<bool>(stream);
}

// Writes one object (or a library prototype with placeholder id/link values)
// in the current scene format. Shared so objects and prototypes cannot drift.
bool WriteSerializedObject(std::ostringstream& stream, const SceneObject& object,
                           const std::uint64_t id, const std::uint64_t templateId,
                           const char* materialError, std::string* error)
{
    const std::string_view typeName = ObjectTypeName(object.type);
    if (typeName.empty()) {
        SetError(error, "Scene contains an unsupported object type.");
        return false;
    }
    stream << "\n    {\"id\": \"" << id << "\", \"templateId\": \"" << templateId
           << "\", \"type\": \"" << typeName << "\", \"name\": ";
    WriteEscaped(stream, object.name);
    stream << ", \"parentId\": \"" << object.parentId
           << "\", \"transform\": {\"position\": ";
    if (!WriteVec3(stream, object.transform.position)) {
        SetError(error, "Scene contains a non-finite position value.");
        return false;
    }
    stream << ", \"rotation\": ";
    if (!WriteVec3(stream, object.transform.rotation)) {
        SetError(error, "Scene contains a non-finite rotation value.");
        return false;
    }
    stream << ", \"scale\": ";
    if (!WriteVec3(stream, object.transform.scale)) {
        SetError(error, "Scene contains a non-finite scale value.");
        return false;
    }
    stream << "}, \"material\": ";
    if (!WriteMaterialObject(stream, object.material, materialError, error)) return false;
    stream << ", \"modelPath\": ";
    WriteEscaped(stream, object.modelPath);
    stream << ", \"modelHash\": \"" << object.modelHash << "\", \"materialSlots\": [";
    bool firstSlot = true;
    for (const Material& slot : object.materialSlots) {
        if (!firstSlot) stream.put(',');
        firstSlot = false;
        if (!WriteMaterialObject(stream, slot, materialError, error)) return false;
    }
    stream << "], \"castShadow\": " << (object.castShadow ? "true" : "false")
           << ", \"receiveShadow\": " << (object.receiveShadow ? "true" : "false");
    if (object.type == ObjectType::DirectionalLight) {
        const DirectionalLight& light = object.directionalLight;
        const auto finiteInRange = [](const float value, const float minimum,
                                      const float maximum) {
            return std::isfinite(value) && value >= minimum && value <= maximum;
        };
        if (!IsValidMaterialColor(light.color) ||
            !finiteInRange(light.intensity, 0.0F, 16.0F) ||
            !finiteInRange(light.shadowStrength, 0.0F, 1.0F) ||
            !finiteInRange(light.shadowBias, 0.0F, 0.1F)) {
            SetError(error, "Scene contains invalid directional light values.");
            return false;
        }
        stream << ", \"directionalLight\": {\"enabled\": "
               << (light.enabled ? "true" : "false") << ", \"color\": ";
        if (!WriteVec3(stream, light.color)) {
            SetError(error, "Scene contains invalid directional light values.");
            return false;
        }
        stream << ", \"intensity\": ";
        if (!WriteFloat(stream, light.intensity)) return false;
        stream << ", \"shadowsEnabled\": " << (light.shadowsEnabled ? "true" : "false")
               << ", \"shadowQuality\": \"" << ShadowQualityName(light.shadowQuality)
               << "\", \"shadowStrength\": ";
        if (!WriteFloat(stream, light.shadowStrength)) return false;
        stream << ", \"shadowBias\": ";
        if (!WriteFloat(stream, light.shadowBias)) return false;
        stream << ", \"showShadowVolume\": "
               << (light.showShadowVolume ? "true" : "false") << "}";
    }
    stream << "}";
    return static_cast<bool>(stream);
}

} // namespace

bool SerializeScene(const Scene& scene, std::string& output, std::string* error)
{
    Scene validatedScene;
    if (!validatedScene.ReplaceObjects(scene.Objects()) ||
        !validatedScene.ReplaceTemplates(scene.Templates()) ||
        !validatedScene.ReplaceHemisphereLights(scene.HemisphereLights())) {
        SetError(error, "Scene contains an invalid hierarchy or library template.");
        return false;
    }
    if (!ValidateEventSheet(scene.Events(), error))
        return false;
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    for (const SceneObject& object : scene.Objects()) {
        if (object.templateId != 0 && scene.FindTemplate(object.templateId) == nullptr) {
            SetError(error, "Scene object references a missing library template.");
            return false;
        }
    }
    stream << "{\n  \"format\": \"eg-engine-scene\",\n  \"version\": "
           << kSceneFormatVersion << ",\n  \"objects\": [";
    bool first = true;
    for (const SceneObject& object : scene.Objects()) {
        if (object.id == 0 || object.id == std::numeric_limits<std::uint64_t>::max()) {
            SetError(error, "Scene contains an invalid object ID.");
            return false;
        }
        if (!first) stream.put(',');
        first = false;
        if (!WriteSerializedObject(stream, object, object.id, object.templateId,
                                   "Scene contains invalid material values.", error))
            return false;
    }
    stream << "\n  ],\n  \"templates\": [";
    first = true;
    for (const ObjectTemplate& objectTemplate : scene.Templates()) {
        const SceneObject& prototype = objectTemplate.prototype;
        if (objectTemplate.id == 0 || objectTemplate.id == std::numeric_limits<std::uint64_t>::max() ||
            objectTemplate.name.empty() || ObjectTypeName(prototype.type).empty()) {
            SetError(error, "Scene contains an invalid library template.");
            return false;
        }
        if (!first) stream.put(',');
        first = false;
        stream << "\n    {\"id\": \"" << objectTemplate.id << "\", \"name\": ";
        WriteEscaped(stream, objectTemplate.name);
        // Prototypes are stored with placeholder id/link/parent values (see reader).
        SceneObject storedPrototype = prototype;
        storedPrototype.parentId = 0;
        stream << ", \"prototype\": ";
        if (!WriteSerializedObject(stream, storedPrototype, 1, 0,
                                   "Scene contains invalid library template material values.",
                                   error))
            return false;
        stream.put('}');
    }
    stream << "\n  ],\n  \"hemisphereLights\": [";
    first = true;
    for (const HemisphereLight& light : scene.HemisphereLights()) {
        const auto finiteInRange = [](const float value, const float minimum,
                                      const float maximum) {
            return std::isfinite(value) && value >= minimum && value <= maximum;
        };
        if (light.id == 0 || light.id == std::numeric_limits<std::uint64_t>::max() ||
            !IsValidMaterialColor(light.skyColor) || !IsValidMaterialColor(light.groundColor) ||
            !std::isfinite(light.up.x) || !std::isfinite(light.up.y) ||
            !std::isfinite(light.up.z) ||
            !finiteInRange(light.intensity, 0.0F, 8.0F)) {
            SetError(error, "Scene contains an invalid hemisphere light.");
            return false;
        }
        if (!first) stream.put(',');
        first = false;
        stream << "\n    {\"id\": \"" << light.id << "\", \"name\": ";
        WriteEscaped(stream, light.name);
        stream << ", \"enabled\": " << (light.enabled ? "true" : "false")
               << ", \"skyColor\": ";
        if (!WriteVec3(stream, light.skyColor)) {
            SetError(error, "Scene contains an invalid hemisphere light.");
            return false;
        }
        stream << ", \"groundColor\": ";
        if (!WriteVec3(stream, light.groundColor)) {
            SetError(error, "Scene contains an invalid hemisphere light.");
            return false;
        }
        stream << ", \"intensity\": ";
        if (!WriteFloat(stream, light.intensity)) return false;
        stream << ", \"up\": ";
        if (!WriteVec3(stream, light.up)) {
            SetError(error, "Scene contains an invalid hemisphere light.");
            return false;
        }
        stream.put('}');
    }
    stream << "\n  ]";
    stream << ",\n  \"nextIds\": {\"object\": " << scene.NextObjectId()
           << ", \"template\": " << scene.NextTemplateId()
           << ", \"light\": " << scene.NextLightId() << "}";
    if (!scene.Events().events.empty()) {
        stream << ",\n  \"eventSheet\": ";
        if (!eventjson::WriteEventSheet(stream, scene.Events(), error))
            return false;
    }
    stream << "\n}\n";
    if (!stream) {
        SetError(error, "Failed while creating the scene document.");
        return false;
    }
    output = std::move(stream).str();
    if (output.size() > kMaximumDocumentBytes) {
        SetError(error, "Scene document exceeds the 64 MiB size limit.");
        output.clear();
        return false;
    }
    if (error != nullptr) error->clear();
    return true;
}

bool DeserializeScene(const std::string_view input, Scene& scene, std::string* error)
{
    if (input.size() > kMaximumDocumentBytes) {
        SetError(error, "Scene document exceeds the 64 MiB size limit.");
        return false;
    }
    JsonValue root;
    std::string parseError;
    if (!JsonParser(input).Parse(root, parseError)) {
        SetError(error, std::move(parseError));
        return false;
    }
    const auto* object = std::get_if<JsonValue::Object>(&root.value);
    if (object == nullptr) {
        SetError(error, "Scene document root must be a JSON object.");
        return false;
    }
    std::string format;
    if (!ReadString(*object, "format", format) || format != "eg-engine-scene") {
        SetError(error, "File is not an EG Engine scene document.");
        return false;
    }
    const JsonValue* versionValue = Find(*object, "version");
    const auto* version = versionValue == nullptr ? nullptr : std::get_if<double>(&versionValue->value);
    if (version == nullptr || !std::isfinite(*version) || *version < 1.0 ||
        *version > static_cast<double>(kSceneFormatVersion) ||
        *version != std::floor(*version)) {
        SetError(error, "Unsupported or missing EG Engine scene format version.");
        return false;
    }
    const JsonValue* objectsValue = Find(*object, "objects");
    const auto* objects = objectsValue == nullptr ? nullptr : std::get_if<JsonValue::Array>(&objectsValue->value);
    if (objects == nullptr) {
        SetError(error, "Scene document is missing its objects array.");
        return false;
    }
    std::vector<SceneObject> loaded;
    loaded.reserve(objects->size());
    for (const JsonValue& value : *objects) {
        SceneObject item;
        if (!ReadObject(value, item, static_cast<std::uint64_t>(*version))) {
            SetError(error, "Scene object has an invalid ID, type, name, or transform.");
            return false;
        }
        loaded.push_back(std::move(item));
    }
    std::vector<ObjectTemplate> templates;
    if (*version >= 5.0) {
        const JsonValue* templatesValue = Find(*object, "templates");
        const auto* templateArray = templatesValue == nullptr ? nullptr :
            std::get_if<JsonValue::Array>(&templatesValue->value);
        if (templateArray == nullptr) {
            SetError(error, "Scene document is missing its templates array.");
            return false;
        }
        templates.reserve(templateArray->size());
        for (const JsonValue& value : *templateArray) {
            const auto* entry = std::get_if<JsonValue::Object>(&value.value);
            if (entry == nullptr) {
                SetError(error, "Scene library template is invalid.");
                return false;
            }
            ObjectTemplate item;
            std::string idText;
            const JsonValue* prototypeValue = Find(*entry, "prototype");
            if (!ReadString(*entry, "id", idText) || !ReadString(*entry, "name", item.name) ||
                prototypeValue == nullptr) {
                SetError(error, "Scene library template is invalid.");
                return false;
            }
            const auto [idPtr, idError] = std::from_chars(
                idText.data(), idText.data() + idText.size(), item.id);
            if (idError != std::errc{} || idPtr != idText.data() + idText.size() ||
                !ReadObject(*prototypeValue, item.prototype,
                            static_cast<std::uint64_t>(*version))) {
                SetError(error, "Scene library template is invalid.");
                return false;
            }
            item.prototype.templateId = 0;
            item.prototype.id = 0;
            item.prototype.parentId = 0;
            // Directional lights are never library templates; skip any
            // stored prototype of that type instead of rejecting the file
            // (objects referencing it then fail the missing-template check
            // below, which is the correct outcome for such a file).
            if (item.prototype.type == ObjectType::DirectionalLight)
                continue;
            templates.push_back(std::move(item));
        }
        for (const SceneObject& item : loaded) {
            if (item.templateId != 0 && std::none_of(templates.begin(), templates.end(),
                    [&item](const ObjectTemplate& objectTemplate) {
                        return objectTemplate.id == item.templateId;
                    })) {
                SetError(error, "Scene object references a missing library template.");
                return false;
            }
        }
    }
    std::vector<HemisphereLight> hemisphereLights;
    if (*version >= 8.0) {
        if (const JsonValue* lightsValue = Find(*object, "hemisphereLights")) {
            const auto* lightArray =
                std::get_if<JsonValue::Array>(&lightsValue->value);
            if (lightArray == nullptr) {
                SetError(error, "Scene hemisphereLights must be an array.");
                return false;
            }
            hemisphereLights.reserve(lightArray->size());
            for (const JsonValue& value : *lightArray) {
                HemisphereLight light;
                if (!ReadHemisphereLight(value, light)) {
                    SetError(error, "Scene hemisphere light is invalid.");
                    return false;
                }
                hemisphereLights.push_back(std::move(light));
            }
        }
    }
    // Validate on a scratch scene first so a rejected document leaves the
    // target untouched, then apply through the target's Replace* methods so
    // its monotonic ID/template-ID allocators are preserved across loads.
    EventSheet eventSheet;
    if (*version >= 10.0) {
        if (const JsonValue* sheetValue = Find(*object, "eventSheet")) {
            if (!eventjson::ReadEventSheet(*sheetValue, eventSheet, error))
                return false;
        }
    }
    std::uint64_t nextObjectId = 0;
    std::uint64_t nextTemplateId = 0;
    std::uint64_t nextLightId = 0;
    if (*version >= 10.0) {
        // Optional: documents written before the counters existed fall back
        // to max(existing id) + 1, which can reuse a deleted top id.
        if (const JsonValue* nextIdsValue = Find(*object, "nextIds")) {
            const auto* nextIds = std::get_if<JsonValue::Object>(&nextIdsValue->value);
            if (nextIds == nullptr ||
                !ReadId(*nextIds, "object", nextObjectId, false) ||
                !ReadId(*nextIds, "template", nextTemplateId, false) ||
                !ReadId(*nextIds, "light", nextLightId, false)) {
                SetError(error, "Scene nextIds is invalid.");
                return false;
            }
        }
    }
    Scene validated;
    if (!validated.ReplaceObjects(loaded) || !validated.ReplaceTemplates(templates) ||
        !validated.ReplaceHemisphereLights(hemisphereLights)) {
        SetError(error, "Scene document contains duplicate IDs or an invalid hierarchy.");
        return false;
    }
    if (!scene.ReplaceObjects(std::move(loaded)) ||
        !scene.ReplaceTemplates(std::move(templates)) ||
        !scene.ReplaceHemisphereLights(std::move(hemisphereLights))) {
        SetError(error, "Scene document contains duplicate IDs or an invalid hierarchy.");
        return false;
    }
    scene.SetEventSheet(std::move(eventSheet));
    scene.ReserveObjectIds(nextObjectId);
    scene.ReserveTemplateIds(nextTemplateId);
    scene.ReserveLightIds(nextLightId);
    if (error != nullptr) error->clear();
    return true;
}

bool SerializeMaterial(const MaterialDocument& document, std::string& output,
                       std::string* error)
{
    const Material& material = document.material;
    if (document.name.empty() || !IsValidMaterial(material)) {
        SetError(error, "Material document contains an invalid name or PBR value.");
        return false;
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << "{\n  \"format\": \"eg-engine-material\",\n  \"version\": 2,\n  \"name\": ";
    WriteEscaped(stream, document.name);
    stream << ",\n  \"baseColor\": ";
    if (!WriteVec3(stream, material.baseColor)) return false;
    stream << ",\n  \"metallic\": ";
    if (!WriteFloat(stream, material.metallic)) return false;
    stream << ",\n  \"roughness\": ";
    if (!WriteFloat(stream, material.roughness)) return false;
    stream << ",\n  \"emissive\": ";
    if (!WriteVec3(stream, material.emissive)) return false;
    stream << ",\n  \"normalScale\": ";
    if (!WriteFloat(stream, material.normalScale)) return false;
    stream << ",\n  \"occlusionStrength\": ";
    if (!WriteFloat(stream, material.occlusionStrength)) return false;
    stream << ",\n  \"textures\": {\n    \"albedo\": ";
    WriteEscaped(stream, material.albedoMap);
    stream << ",\n    \"normal\": ";
    WriteEscaped(stream, material.normalMap);
    stream << ",\n    \"orm\": ";
    WriteEscaped(stream, material.ormMap);
    stream << ",\n    \"roughness\": ";
    WriteEscaped(stream, document.roughnessMap.empty()
        ? material.roughnessMap : document.roughnessMap);
    stream << ",\n    \"metallic\": ";
    WriteEscaped(stream, document.metallicMap.empty()
        ? material.metallicMap : document.metallicMap);
    stream << ",\n    \"ao\": ";
    WriteEscaped(stream, document.aoMap.empty() ? material.aoMap : document.aoMap);
    stream << ",\n    \"emissive\": ";
    WriteEscaped(stream, material.emissiveMap);
    stream << ",\n    \"height\": ";
    WriteEscaped(stream, material.heightMap);
    stream << ",\n    \"specular\": ";
    WriteEscaped(stream, material.specularMap);
    stream << ",\n    \"detailMask\": ";
    WriteEscaped(stream, material.detailMaskMap);
    stream << ",\n    \"detailAlbedo\": ";
    WriteEscaped(stream, material.detailAlbedoMap);
    stream << ",\n    \"detailNormal\": ";
    WriteEscaped(stream, material.detailNormalMap);
    stream << ",\n    \"clearCoatMask\": ";
    WriteEscaped(stream, material.clearCoatMaskMap);
    stream << ",\n    \"clearCoatRoughness\": ";
    WriteEscaped(stream, material.clearCoatRoughnessMap);
    stream << "\n  },\n  \"extended\": {";
    bool firstExtended = true;
    const auto writeFloatField = [&](const char* key, const float value) {
        stream << (firstExtended ? "\n    \"" : ",\n    \"") << key << "\": ";
        firstExtended = false;
        return WriteFloat(stream, value);
    };
    const auto writeBoolField = [&](const char* key, const bool value) {
        stream << (firstExtended ? "\n    \"" : ",\n    \"") << key << "\": "
               << (value ? "true" : "false");
        firstExtended = false;
        return static_cast<bool>(stream);
    };
    const auto writeIntField = [&](const char* key, const int value) {
        stream << (firstExtended ? "\n    \"" : ",\n    \"") << key << "\": " << value;
        firstExtended = false;
        return static_cast<bool>(stream);
    };
    const auto writeVec3Field = [&](const char* key, const Vec3& value) {
        stream << (firstExtended ? "\n    \"" : ",\n    \"") << key << "\": ";
        firstExtended = false;
        return WriteVec3(stream, value);
    };
    if (!writeFloatField("opacity", material.opacity) ||
        !writeFloatField("alphaCutoff", material.alphaCutoff) ||
        !writeIntField("surfaceType", static_cast<int>(material.surfaceType)) ||
        !writeIntField("renderFace", static_cast<int>(material.renderFace)) ||
        !writeBoolField("castShadows", material.castShadows) ||
        !writeBoolField("receiveShadows", material.receiveShadows) ||
        !writeFloatField("emissionIntensity", material.emissionIntensity) ||
        !writeBoolField("emissionEnabled", material.emissionEnabled) ||
        !writeVec3Field("specularColor", material.specularColor) ||
        !writeFloatField("ior", material.ior) ||
        !writeBoolField("specularHighlights", material.specularHighlights) ||
        !writeBoolField("environmentReflections", material.environmentReflections) ||
        !writeIntField("workflow", static_cast<int>(material.workflow)) ||
        !writeIntField("smoothnessSource", static_cast<int>(material.smoothnessSource)) ||
        !writeBoolField("invertSmoothness", material.invertSmoothness) ||
        !writeIntField("aoChannel", material.aoChannel) ||
        !writeIntField("roughnessChannel", material.roughnessChannel) ||
        !writeIntField("metallicChannel", material.metallicChannel) ||
        !writeFloatField("heightScale", material.heightScale) ||
        !writeFloatField("mainTilingU", material.mainTilingU) ||
        !writeFloatField("mainTilingV", material.mainTilingV) ||
        !writeFloatField("mainOffsetU", material.mainOffsetU) ||
        !writeFloatField("mainOffsetV", material.mainOffsetV) ||
        !writeFloatField("emissiveTilingU", material.emissiveTilingU) ||
        !writeFloatField("emissiveTilingV", material.emissiveTilingV) ||
        !writeFloatField("emissiveOffsetU", material.emissiveOffsetU) ||
        !writeFloatField("emissiveOffsetV", material.emissiveOffsetV) ||
        !writeFloatField("detailTilingU", material.detailTilingU) ||
        !writeFloatField("detailTilingV", material.detailTilingV) ||
        !writeFloatField("detailOffsetU", material.detailOffsetU) ||
        !writeFloatField("detailOffsetV", material.detailOffsetV) ||
        !writeBoolField("triplanar", material.triplanar) ||
        !writeFloatField("triplanarSharpness", material.triplanarSharpness) ||
        !writeFloatField("detailNormalScale", material.detailNormalScale) ||
        !writeFloatField("clearCoat", material.clearCoat) ||
        !writeFloatField("clearCoatSmoothness", material.clearCoatSmoothness) ||
        !writeFloatField("anisotropy", material.anisotropy) ||
        !writeFloatField("anisotropyRotation", material.anisotropyRotation) ||
        !writeVec3Field("sheenColor", material.sheenColor) ||
        !writeFloatField("sheenRoughness", material.sheenRoughness) ||
        !writeFloatField("transmission", material.transmission) ||
        !writeFloatField("thickness", material.thickness)) {
        SetError(error, "Material document contains an invalid extended PBR value.");
        return false;
    }
    stream << "\n  }\n}\n";
    if (!stream || stream.str().size() > kMaximumDocumentBytes) {
        SetError(error, "Material document exceeds the 64 MiB size limit.");
        return false;
    }
    output = std::move(stream).str();
    if (error != nullptr) error->clear();
    return true;
}

bool DeserializeMaterial(const std::string_view input, MaterialDocument& document,
                         std::string* error)
{
    if (input.size() > kMaximumDocumentBytes) {
        SetError(error, "Material document exceeds the 64 MiB size limit.");
        return false;
    }
    JsonValue root;
    std::string parseError;
    if (!JsonParser(input).Parse(root, parseError)) {
        SetError(error, "Invalid material JSON: " + parseError);
        return false;
    }
    const auto* object = std::get_if<JsonValue::Object>(&root.value);
    if (object == nullptr) {
        SetError(error, "Material document root must be an object.");
        return false;
    }
    std::string format;
    std::string name;
    if (!ReadString(*object, "format", format) || format != "eg-engine-material" ||
        !ReadString(*object, "name", name) || name.empty()) {
        SetError(error, "Material document has an unsupported format or missing name.");
        return false;
    }
    const JsonValue* versionValue = Find(*object, "version");
    const auto* version = versionValue == nullptr ? nullptr : std::get_if<double>(&versionValue->value);
    if (version == nullptr || (*version != 1.0 && *version != 2.0)) {
        SetError(error, "Unsupported material document version.");
        return false;
    }
    MaterialDocument result;
    result.name = std::move(name);
    if (!ReadVec3(*object, "baseColor", result.material.baseColor) ||
        !ReadFloat(*object, "metallic", result.material.metallic, 0.0F, 1.0F) ||
        !ReadFloat(*object, "roughness", result.material.roughness, 0.0F, 1.0F) ||
        !ReadVec3(*object, "emissive", result.material.emissive) ||
        !ReadFloat(*object, "normalScale", result.material.normalScale, 0.0F,
                   std::numeric_limits<float>::max()) ||
        !ReadFloat(*object, "occlusionStrength", result.material.occlusionStrength, 0.0F, 1.0F) ||
        !IsValidMaterialColor(result.material.baseColor) || !IsValidMaterialEmissive(result.material.emissive)) {
        SetError(error, "Material document contains invalid PBR values.");
        return false;
    }
    const JsonValue* texturesValue = Find(*object, "textures");
    const auto* textures = texturesValue == nullptr
        ? nullptr : std::get_if<JsonValue::Object>(&texturesValue->value);
    if (textures == nullptr ||
        !ReadString(*textures, "albedo", result.material.albedoMap) ||
        !ReadString(*textures, "normal", result.material.normalMap) ||
        !ReadString(*textures, "orm", result.material.ormMap) ||
        !ReadString(*textures, "roughness", result.roughnessMap) ||
        !ReadString(*textures, "metallic", result.metallicMap) ||
        !ReadString(*textures, "ao", result.aoMap) ||
        !ReadString(*textures, "emissive", result.material.emissiveMap)) {
        SetError(error, "Material document is missing one or more texture paths.");
        return false;
    }
    result.material.roughnessMap = result.roughnessMap;
    result.material.metallicMap = result.metallicMap;
    result.material.aoMap = result.aoMap;
    // Extended fields (v2): all optional so v1 documents load with defaults.
    if (!ReadOptionalString(*textures, "height", result.material.heightMap) ||
        !ReadOptionalString(*textures, "specular", result.material.specularMap) ||
        !ReadOptionalString(*textures, "detailMask", result.material.detailMaskMap) ||
        !ReadOptionalString(*textures, "detailAlbedo", result.material.detailAlbedoMap) ||
        !ReadOptionalString(*textures, "detailNormal", result.material.detailNormalMap) ||
        !ReadOptionalString(*textures, "clearCoatMask", result.material.clearCoatMaskMap) ||
        !ReadOptionalString(*textures, "clearCoatRoughness",
                            result.material.clearCoatRoughnessMap)) {
        SetError(error, "Material document contains an invalid extended texture path.");
        return false;
    }
    const JsonValue* extendedValue = Find(*object, "extended");
    if (extendedValue != nullptr) {
        const auto* extended = std::get_if<JsonValue::Object>(&extendedValue->value);
        int surfaceType = static_cast<int>(result.material.surfaceType);
        int renderFace = static_cast<int>(result.material.renderFace);
        int workflow = static_cast<int>(result.material.workflow);
        int smoothnessSource = static_cast<int>(result.material.smoothnessSource);
        int aoChannel = result.material.aoChannel;
        int roughnessChannel = result.material.roughnessChannel;
        int metallicChannel = result.material.metallicChannel;
        const float floatMax = std::numeric_limits<float>::max();
        bool extendedOk = extended != nullptr &&
            ReadOptionalFloat(*extended, "opacity", result.material.opacity, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "alphaCutoff", result.material.alphaCutoff, 0.0F, 1.0F) &&
            ReadOptionalInt(*extended, "surfaceType", surfaceType, 0, 3) &&
            ReadOptionalInt(*extended, "renderFace", renderFace, 0, 2) &&
            ReadOptionalBool(*extended, "castShadows", result.material.castShadows) &&
            ReadOptionalBool(*extended, "receiveShadows", result.material.receiveShadows) &&
            ReadOptionalFloat(*extended, "emissionIntensity",
                              result.material.emissionIntensity, 0.0F, floatMax) &&
            ReadOptionalBool(*extended, "emissionEnabled", result.material.emissionEnabled) &&
            ReadOptionalVec3(*extended, "specularColor", result.material.specularColor) &&
            ReadOptionalFloat(*extended, "ior", result.material.ior, 1.0F, 4.0F) &&
            ReadOptionalBool(*extended, "specularHighlights",
                             result.material.specularHighlights) &&
            ReadOptionalBool(*extended, "environmentReflections",
                             result.material.environmentReflections) &&
            ReadOptionalInt(*extended, "workflow", workflow, 0, 1) &&
            ReadOptionalInt(*extended, "smoothnessSource", smoothnessSource, 0, 2) &&
            ReadOptionalBool(*extended, "invertSmoothness", result.material.invertSmoothness) &&
            ReadOptionalInt(*extended, "aoChannel", aoChannel, -1, 2) &&
            ReadOptionalInt(*extended, "roughnessChannel", roughnessChannel, -1, 2) &&
            ReadOptionalInt(*extended, "metallicChannel", metallicChannel, -1, 2) &&
            ReadOptionalFloat(*extended, "heightScale", result.material.heightScale, 0.0F, 10.0F) &&
            ReadOptionalFloat(*extended, "mainTilingU", result.material.mainTilingU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "mainTilingV", result.material.mainTilingV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "mainOffsetU", result.material.mainOffsetU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "mainOffsetV", result.material.mainOffsetV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "emissiveTilingU", result.material.emissiveTilingU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "emissiveTilingV", result.material.emissiveTilingV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "emissiveOffsetU", result.material.emissiveOffsetU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "emissiveOffsetV", result.material.emissiveOffsetV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "detailTilingU", result.material.detailTilingU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "detailTilingV", result.material.detailTilingV, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "detailOffsetU", result.material.detailOffsetU, -10000.0F, 10000.0F) &&
            ReadOptionalFloat(*extended, "detailOffsetV", result.material.detailOffsetV, -10000.0F, 10000.0F) &&
            ReadOptionalBool(*extended, "triplanar", result.material.triplanar) &&
            ReadOptionalFloat(*extended, "triplanarSharpness",
                              result.material.triplanarSharpness, 0.0F, 64.0F) &&
            ReadOptionalFloat(*extended, "detailNormalScale",
                              result.material.detailNormalScale, 0.0F, floatMax) &&
            ReadOptionalFloat(*extended, "clearCoat", result.material.clearCoat, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "clearCoatSmoothness",
                              result.material.clearCoatSmoothness, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "anisotropy", result.material.anisotropy, -1.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "anisotropyRotation",
                              result.material.anisotropyRotation, -3600.0F, 3600.0F) &&
            ReadOptionalVec3(*extended, "sheenColor", result.material.sheenColor) &&
            ReadOptionalFloat(*extended, "sheenRoughness", result.material.sheenRoughness, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "transmission", result.material.transmission, 0.0F, 1.0F) &&
            ReadOptionalFloat(*extended, "thickness", result.material.thickness, 0.0F, 1000.0F);
        if (!extendedOk || !IsValidMaterial(result.material)) {
            SetError(error, "Material document contains invalid extended PBR values.");
            return false;
        }
        result.material.surfaceType = static_cast<SurfaceType>(surfaceType);
        result.material.renderFace = static_cast<RenderFace>(renderFace);
        result.material.workflow = static_cast<MaterialWorkflow>(workflow);
        result.material.smoothnessSource = static_cast<SmoothnessSource>(smoothnessSource);
        result.material.aoChannel = static_cast<std::int8_t>(aoChannel);
        result.material.roughnessChannel = static_cast<std::int8_t>(roughnessChannel);
        result.material.metallicChannel = static_cast<std::int8_t>(metallicChannel);
    }
    document = std::move(result);
    if (error != nullptr) error->clear();
    return true;
}

bool SaveMaterial(const MaterialDocument& material, const std::filesystem::path& path,
                  std::string* error)
{
    std::string contents;
    if (!SerializeMaterial(material, contents, error)) return false;
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        SetError(error, "Could not open material file for writing: " + PathToUtf8(path));
        return false;
    }
    stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    stream.flush();
    if (!stream) {
        SetError(error, "Failed while writing material file: " + PathToUtf8(path));
        return false;
    }
    if (error != nullptr) error->clear();
    return true;
}

bool LoadMaterial(const std::filesystem::path& path, MaterialDocument& material,
                  std::string* error)
{
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
    if (sizeError || fileSize == 0 || fileSize > kMaximumDocumentBytes) {
        SetError(error, sizeError ? "Could not read material file size: " + sizeError.message()
                                  : "Material file is empty or exceeds the 64 MiB limit.");
        return false;
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        SetError(error, "Could not open material file: " + PathToUtf8(path));
        return false;
    }
    std::string contents((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad()) {
        SetError(error, "Failed while reading material file: " + PathToUtf8(path));
        return false;
    }
    return DeserializeMaterial(contents, material, error);
}

bool PackOrmImage(const ImageData* ao, const ImageData* roughness, const ImageData* metallic,
                  const float defaultAo, const float defaultRoughness,
                  const float defaultMetallic, ImageData& output)
{
    const auto validDefault = [](const float value) {
        return std::isfinite(value) && value >= 0.0F && value <= 1.0F;
    };
    if (!validDefault(defaultAo) || !validDefault(defaultRoughness) ||
        !validDefault(defaultMetallic)) return false;
    const ImageData* sources[] = {ao, roughness, metallic};
    const ImageData* dimensions = nullptr;
    for (const ImageData* source : sources) {
        if (source == nullptr) continue;
        if (source->width == 0 || source->height == 0 ||
            static_cast<std::uint64_t>(source->width) * source->height > 64U * 1024U * 1024U ||
            source->rgba.size() != static_cast<std::size_t>(source->width) * source->height * 4U)
            return false;
        if (dimensions != nullptr && (source->width != dimensions->width ||
                                      source->height != dimensions->height)) return false;
        dimensions = source;
    }
    if (dimensions == nullptr) return false;
    ImageData packed;
    packed.width = dimensions->width;
    packed.height = dimensions->height;
    const std::size_t pixelCount = static_cast<std::size_t>(packed.width) * packed.height;
    packed.rgba.resize(pixelCount * 4U);
    const std::uint8_t defaults[] = {
        static_cast<std::uint8_t>(std::lround(defaultAo * 255.0F)),
        static_cast<std::uint8_t>(std::lround(defaultRoughness * 255.0F)),
        static_cast<std::uint8_t>(std::lround(defaultMetallic * 255.0F))};
    for (std::size_t pixel = 0; pixel < pixelCount; ++pixel) {
        for (std::size_t channel = 0; channel < 3; ++channel)
            packed.rgba[pixel * 4U + channel] = sources[channel] == nullptr
                ? defaults[channel] : sources[channel]->rgba[pixel * 4U];
        packed.rgba[pixel * 4U + 3U] = 255;
    }
    output = std::move(packed);
    return true;
}

std::optional<std::uint64_t> PeekSceneFormatVersion(const std::string_view input)
{
    JsonValue root;
    std::string parseError;
    if (!JsonParser(input).Parse(root, parseError))
        return std::nullopt;
    const auto* object = std::get_if<JsonValue::Object>(&root.value);
    if (object == nullptr)
        return std::nullopt;
    const JsonValue* versionValue = Find(*object, "version");
    if (versionValue == nullptr)
        return std::nullopt;
    const auto* version = std::get_if<double>(&versionValue->value);
    if (version == nullptr || !std::isfinite(*version) || std::floor(*version) != *version ||
        *version < 0.0)
        return std::nullopt;
    return static_cast<std::uint64_t>(*version);
}

std::optional<std::uint64_t> ReadSceneFormatVersion(const std::filesystem::path& path)
{
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
    if (sizeError || fileSize > kMaximumDocumentBytes)
        return std::nullopt;
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return std::nullopt;
    std::string document((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad())
        return std::nullopt;
    return PeekSceneFormatVersion(document);
}

bool SaveScene(const Scene& scene, const std::filesystem::path& path, std::string* error)
{
    std::string document;
    if (!SerializeScene(scene, document, error)) return false;
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            SetError(error, "Could not open temporary scene file for writing: " + PathToUtf8(temporary));
            return false;
        }
        stream.write(document.data(), static_cast<std::streamsize>(document.size()));
        stream.flush();
        if (!stream) {
            stream.close();
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            SetError(error, "Failed to write the scene file: " + PathToUtf8(temporary));
            return false;
        }
    }
#ifdef _WIN32
    if (MoveFileExW(temporary.c_str(), path.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0) {
        const DWORD code = GetLastError();
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        SetError(error, "Could not replace the scene file (Windows error " +
                            std::to_string(code) + ").");
        return false;
    }
#else
    std::error_code renameError;
    std::filesystem::rename(temporary, path, renameError);
    if (renameError) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        SetError(error, "Could not replace the scene file: " + renameError.message());
        return false;
    }
#endif
    if (error != nullptr) error->clear();
    return true;
}

bool LoadScene(const std::filesystem::path& path, Scene& scene, std::string* error)
{
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
    if (sizeError) {
        SetError(error, "Could not read scene file size: " + sizeError.message());
        return false;
    }
    if (fileSize > kMaximumDocumentBytes) {
        SetError(error, "Scene file exceeds the 64 MiB size limit.");
        return false;
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        SetError(error, "Could not open scene file: " + PathToUtf8(path));
        return false;
    }
    std::string document((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad()) {
        SetError(error, "Failed while reading the scene file: " + PathToUtf8(path));
        return false;
    }
    return DeserializeScene(document, scene, error);
}

} // namespace eg
