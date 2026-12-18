#include <eg/engine/MaterialProperties.hpp>

#include <array>
#include <cmath>
#include <limits>

namespace eg {

namespace {

int GetSurfaceType(const Material& material)
{
    return static_cast<int>(material.surfaceType);
}

void SetSurfaceType(Material& material, const int value)
{
    material.surfaceType = static_cast<SurfaceType>(value);
}

int GetRenderFace(const Material& material)
{
    return static_cast<int>(material.renderFace);
}

void SetRenderFace(Material& material, const int value)
{
    material.renderFace = static_cast<RenderFace>(value);
}

int GetWorkflow(const Material& material)
{
    return static_cast<int>(material.workflow);
}

void SetWorkflow(Material& material, const int value)
{
    material.workflow = static_cast<MaterialWorkflow>(value);
}

int GetSmoothnessSource(const Material& material)
{
    return static_cast<int>(material.smoothnessSource);
}

void SetSmoothnessSource(Material& material, const int value)
{
    material.smoothnessSource = static_cast<SmoothnessSource>(value);
}

int GetAoChannel(const Material& material)
{
    return material.aoChannel;
}

void SetAoChannel(Material& material, const int value)
{
    material.aoChannel = static_cast<std::int8_t>(value);
}

int GetRoughnessChannel(const Material& material)
{
    return material.roughnessChannel;
}

void SetRoughnessChannel(Material& material, const int value)
{
    material.roughnessChannel = static_cast<std::int8_t>(value);
}

int GetMetallicChannel(const Material& material)
{
    return material.metallicChannel;
}

void SetMetallicChannel(Material& material, const int value)
{
    material.metallicChannel = static_cast<std::int8_t>(value);
}

constexpr float kFloatMax = (std::numeric_limits<float>::max)();

constexpr MaterialPropertyInfo kProperties[] = {
    // --- Base ---
    {.id = "baseColor", .label = "Base color", .category = "Base",
     .type = MaterialPropertyType::Color, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .color = &Material::baseColor},
    {.id = "metallic", .label = "Metallic", .category = "Base",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .number = &Material::metallic},
    {.id = "roughness", .label = "Roughness", .category = "Base",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .number = &Material::roughness},
    // --- Normal ---
    {.id = "normalScale", .label = "Normal scale", .category = "Normal",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = kFloatMax, .number = &Material::normalScale},
    // --- Occlusion ---
    {.id = "occlusionStrength", .label = "Occlusion strength", .category = "Occlusion",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .number = &Material::occlusionStrength},
    // --- Surface ---
    {.id = "opacity", .label = "Opacity", .category = "Surface",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::Min, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .number = &Material::opacity},
    {.id = "alphaCutoff", .label = "Alpha cutoff", .category = "Surface",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .number = &Material::alphaCutoff},
    {.id = "surfaceType", .label = "Surface type", .category = "Surface",
     .type = MaterialPropertyType::Choice, .cost = MaterialCost::PipelineVariant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 3.0F, .intGetter = &GetSurfaceType,
     .intSetter = &SetSurfaceType},
    {.id = "renderFace", .label = "Render face", .category = "Surface",
     .type = MaterialPropertyType::Choice, .cost = MaterialCost::PipelineVariant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 2.0F, .intGetter = &GetRenderFace,
     .intSetter = &SetRenderFace},
    // --- Emission ---
    {.id = "emissive", .label = "Emissive color", .category = "Emission",
     .type = MaterialPropertyType::Color, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = kFloatMax, .color = &Material::emissive},
    {.id = "emissionIntensity", .label = "Emission intensity", .category = "Emission",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = kFloatMax, .number = &Material::emissionIntensity},
    {.id = "emissionEnabled", .label = "Emission enabled", .category = "Emission",
     .type = MaterialPropertyType::Bool, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .boolean = &Material::emissionEnabled},
    // --- Specular ---
    {.id = "specularColor", .label = "Specular color", .category = "Specular",
     .type = MaterialPropertyType::Color, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .color = &Material::specularColor},
    {.id = "ior", .label = "Index of refraction", .category = "Specular",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 1.0F, .maximum = 4.0F, .number = &Material::ior},
    {.id = "specularHighlights", .label = "Specular highlights", .category = "Specular",
     .type = MaterialPropertyType::Bool, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .boolean = &Material::specularHighlights},
    {.id = "environmentReflections", .label = "Environment reflections",
     .category = "Specular", .type = MaterialPropertyType::Bool,
     .cost = MaterialCost::Constant, .aggregate = MaterialAggregate::First,
     .target = MaterialTarget::Material, .minimum = 0.0F, .maximum = 1.0F,
     .boolean = &Material::environmentReflections},
    {.id = "workflow", .label = "Workflow", .category = "Specular",
     .type = MaterialPropertyType::Choice, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .intGetter = &GetWorkflow,
     .intSetter = &SetWorkflow},
    // --- Smoothness ---
    {.id = "smoothnessSource", .label = "Smoothness source", .category = "Smoothness",
     .type = MaterialPropertyType::Choice, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 2.0F, .intGetter = &GetSmoothnessSource,
     .intSetter = &SetSmoothnessSource},
    {.id = "invertSmoothness", .label = "Invert smoothness", .category = "Smoothness",
     .type = MaterialPropertyType::Bool, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .boolean = &Material::invertSmoothness},
    // --- Channels ---
    {.id = "aoChannel", .label = "AO channel", .category = "Channels",
     .type = MaterialPropertyType::Channel, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -1.0F, .maximum = 2.0F, .intGetter = &GetAoChannel,
     .intSetter = &SetAoChannel},
    {.id = "roughnessChannel", .label = "Roughness channel", .category = "Channels",
     .type = MaterialPropertyType::Channel, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -1.0F, .maximum = 2.0F, .intGetter = &GetRoughnessChannel,
     .intSetter = &SetRoughnessChannel},
    {.id = "metallicChannel", .label = "Metallic channel", .category = "Channels",
     .type = MaterialPropertyType::Channel, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -1.0F, .maximum = 2.0F, .intGetter = &GetMetallicChannel,
     .intSetter = &SetMetallicChannel},
    // --- Height ---
    {.id = "heightScale", .label = "Height scale", .category = "Height",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 10.0F, .number = &Material::heightScale},
    // --- UV ---
    {.id = "mainTilingU", .label = "Main tiling U", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::mainTilingU},
    {.id = "mainTilingV", .label = "Main tiling V", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::mainTilingV},
    {.id = "mainOffsetU", .label = "Main offset U", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::mainOffsetU},
    {.id = "mainOffsetV", .label = "Main offset V", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::mainOffsetV},
    {.id = "emissiveTilingU", .label = "Emissive tiling U", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::emissiveTilingU},
    {.id = "emissiveTilingV", .label = "Emissive tiling V", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::emissiveTilingV},
    {.id = "emissiveOffsetU", .label = "Emissive offset U", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::emissiveOffsetU},
    {.id = "emissiveOffsetV", .label = "Emissive offset V", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::emissiveOffsetV},
    {.id = "detailTilingU", .label = "Detail tiling U", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::detailTilingU},
    {.id = "detailTilingV", .label = "Detail tiling V", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::detailTilingV},
    {.id = "detailOffsetU", .label = "Detail offset U", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::detailOffsetU},
    {.id = "detailOffsetV", .label = "Detail offset V", .category = "UV",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -10000.0F, .maximum = 10000.0F, .number = &Material::detailOffsetV},
    // --- Triplanar ---
    {.id = "triplanar", .label = "Triplanar", .category = "Triplanar",
     .type = MaterialPropertyType::Bool, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .boolean = &Material::triplanar},
    {.id = "triplanarSharpness", .label = "Triplanar sharpness", .category = "Triplanar",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 64.0F, .number = &Material::triplanarSharpness},
    // --- Detail ---
    {.id = "detailNormalScale", .label = "Detail normal scale", .category = "Detail",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = kFloatMax, .number = &Material::detailNormalScale},
    // --- Clear coat ---
    {.id = "clearCoat", .label = "Clear coat", .category = "Clear coat",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .number = &Material::clearCoat},
    {.id = "clearCoatSmoothness", .label = "Clear coat smoothness",
     .category = "Clear coat", .type = MaterialPropertyType::Number,
     .cost = MaterialCost::Constant, .aggregate = MaterialAggregate::First,
     .target = MaterialTarget::Material, .minimum = 0.0F, .maximum = 1.0F,
     .number = &Material::clearCoatSmoothness},
    // --- Anisotropy ---
    {.id = "anisotropy", .label = "Anisotropy", .category = "Anisotropy",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -1.0F, .maximum = 1.0F, .number = &Material::anisotropy},
    {.id = "anisotropyRotation", .label = "Anisotropy rotation", .category = "Anisotropy",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = -3600.0F, .maximum = 3600.0F, .number = &Material::anisotropyRotation},
    // --- Sheen ---
    {.id = "sheenColor", .label = "Sheen color", .category = "Sheen",
     .type = MaterialPropertyType::Color, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .color = &Material::sheenColor},
    {.id = "sheenRoughness", .label = "Sheen roughness", .category = "Sheen",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .number = &Material::sheenRoughness},
    // --- Transmission ---
    {.id = "transmission", .label = "Transmission", .category = "Transmission",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1.0F, .number = &Material::transmission},
    {.id = "thickness", .label = "Thickness", .category = "Transmission",
     .type = MaterialPropertyType::Number, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .minimum = 0.0F, .maximum = 1000.0F, .number = &Material::thickness},
    // --- Textures ---
    {.id = "albedoMap", .label = "Albedo map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::albedoMap},
    {.id = "normalMap", .label = "Normal map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::normalMap},
    {.id = "ormMap", .label = "ORM map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::ormMap},
    {.id = "roughnessMap", .label = "Roughness map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::roughnessMap},
    {.id = "metallicMap", .label = "Metallic map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::metallicMap},
    {.id = "aoMap", .label = "AO map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::aoMap},
    {.id = "emissiveMap", .label = "Emissive map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::emissiveMap},
    {.id = "specularMap", .label = "Specular map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::specularMap},
    {.id = "heightMap", .label = "Height map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::heightMap},
    {.id = "detailMaskMap", .label = "Detail mask map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::detailMaskMap},
    {.id = "detailAlbedoMap", .label = "Detail albedo map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::detailAlbedoMap},
    {.id = "detailNormalMap", .label = "Detail normal map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::detailNormalMap},
    {.id = "clearCoatMaskMap", .label = "Clear coat mask map", .category = "Textures",
     .type = MaterialPropertyType::Texture, .cost = MaterialCost::Binding,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Material,
     .texture = &Material::clearCoatMaskMap},
    {.id = "clearCoatRoughnessMap", .label = "Clear coat roughness map",
     .category = "Textures", .type = MaterialPropertyType::Texture,
     .cost = MaterialCost::Binding, .aggregate = MaterialAggregate::First,
     .target = MaterialTarget::Material, .texture = &Material::clearCoatRoughnessMap},
    // --- Object shadows (SceneObject fields) ---
    {.id = "castShadow", .label = "Cast shadow", .category = "Object shadows",
     .type = MaterialPropertyType::Bool, .cost = MaterialCost::ShadowKey,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Object,
     .minimum = 0.0F, .maximum = 1.0F, .objectBoolean = &SceneObject::castShadow},
    {.id = "receiveShadow", .label = "Receive shadow", .category = "Object shadows",
     .type = MaterialPropertyType::Bool, .cost = MaterialCost::Constant,
     .aggregate = MaterialAggregate::First, .target = MaterialTarget::Object,
     .minimum = 0.0F, .maximum = 1.0F, .objectBoolean = &SceneObject::receiveShadow},
};

constexpr MaterialPropertyExclusion kExclusions[] = {
    {"sourceFile", "Identity of the imported material, not a look."},
    {"castShadows", "Legacy Material field; the object-level castShadow drives rendering."},
    {"receiveShadows", "Legacy Material field; the object-level receiveShadow drives rendering."},
};

bool InRange(const float value, const float minimum, const float maximum)
{
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

} // namespace

std::span<const MaterialPropertyInfo> MaterialProperties()
{
    return kProperties;
}

const MaterialPropertyInfo* FindMaterialProperty(const std::string_view id)
{
    for (const MaterialPropertyInfo& property : kProperties) {
        if (property.id == id)
            return &property;
    }
    return nullptr;
}

std::span<const MaterialPropertyExclusion> ExcludedMaterialProperties()
{
    return kExclusions;
}

bool IsValidMaterial(const Material& material)
{
    for (const MaterialPropertyInfo& property : kProperties) {
        if (property.target != MaterialTarget::Material)
            continue;
        switch (property.type) {
        case MaterialPropertyType::Number:
            if (!InRange(material.*property.number, property.minimum, property.maximum))
                return false;
            break;
        case MaterialPropertyType::Color: {
            const Vec3 value = material.*property.color;
            if (!InRange(value.x, property.minimum, property.maximum) ||
                !InRange(value.y, property.minimum, property.maximum) ||
                !InRange(value.z, property.minimum, property.maximum))
                return false;
            break;
        }
        case MaterialPropertyType::Choice:
        case MaterialPropertyType::Channel: {
            const int value = property.intGetter(material);
            if (static_cast<float>(value) < property.minimum ||
                static_cast<float>(value) > property.maximum)
                return false;
            break;
        }
        case MaterialPropertyType::Bool:
            // A bool field can only hold true or false.
            break;
        case MaterialPropertyType::Texture:
            // Texture paths are validated where they are loaded or written
            // by events; the material itself has no range for them.
            break;
        }
    }
    return true;
}

bool IsValidMaterialColor(const Vec3& color)
{
    return std::isfinite(color.x) && std::isfinite(color.y) && std::isfinite(color.z) &&
        color.x >= 0.0F && color.x <= 1.0F && color.y >= 0.0F && color.y <= 1.0F &&
        color.z >= 0.0F && color.z <= 1.0F;
}

bool IsValidMaterialEmissive(const Vec3& emissive)
{
    return std::isfinite(emissive.x) && std::isfinite(emissive.y) &&
        std::isfinite(emissive.z) && emissive.x >= 0.0F && emissive.y >= 0.0F &&
        emissive.z >= 0.0F;
}

} // namespace eg
