#pragma once

#include <eg/engine/EventSheet.hpp>
#include <eg/engine/Light.hpp>
#include <eg/engine/Vec3.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <unordered_map>
#include <vector>

namespace eg {

// "No object": a missing reference, an empty slot and a stale redirect all
// share one sentinel.
inline constexpr std::uint32_t kNoObjectIndex = 0xffffffffU;

enum class ObjectType : std::uint8_t {
    Cube,
    Capsule,
    Sphere,
    Plane,
    Cylinder,
    Model,
    DirectionalLight,
    Count,
};

// Stable lowercase names are shared by the scene model and scene file format.
std::string_view ObjectTypeName(ObjectType type);
std::optional<ObjectType> ObjectTypeFromString(std::string_view name);

struct Transform {
    Vec3 position{};
    Vec3 rotation{};
    Vec3 scale{1.0F, 1.0F, 1.0F};
};

// PBR material modes. Numeric values are serialized, so their
// order must stay stable across format versions.
enum class SurfaceType : std::uint8_t { Opaque = 0, Cutout = 1, Fade = 2, Transparent = 3 };
enum class RenderFace : std::uint8_t { Front = 0, Back = 1, Both = 2 };
enum class MaterialWorkflow : std::uint8_t { Metallic = 0, Specular = 1 };
enum class SmoothnessSource : std::uint8_t { Roughness = 0, MetallicAlpha = 1, AlbedoAlpha = 2 };

struct Material {
    Vec3 baseColor{0.28F, 0.62F, 0.92F};
    float metallic = 0.0F;
    float roughness = 0.5F;
    Vec3 emissive{};
    float normalScale = 1.0F;
    float occlusionStrength = 1.0F;
    std::string albedoMap;
    std::string normalMap;
    std::string ormMap;
    std::string roughnessMap;
    std::string metallicMap;
    std::string aoMap;
    std::string emissiveMap;
    std::string sourceFile;
    // --- Extended PBR (defaults preserve the pre-extension look) ---
    float opacity = 1.0F;
    float alphaCutoff = 0.5F;
    SurfaceType surfaceType = SurfaceType::Opaque;
    RenderFace renderFace = RenderFace::Front;
    bool castShadows = true;
    bool receiveShadows = true;
    float emissionIntensity = 1.0F;
    bool emissionEnabled = true;
    Vec3 specularColor{0.5F, 0.5F, 0.5F}; // linear F0 in Specular workflow
    std::string specularMap;
    float ior = 1.5F;
    bool specularHighlights = true;
    bool environmentReflections = true;
    MaterialWorkflow workflow = MaterialWorkflow::Metallic;
    SmoothnessSource smoothnessSource = SmoothnessSource::Roughness;
    bool invertSmoothness = false;
    // ORM channel assignment (-1 = unused, 0=R, 1=G, 2=B); glTF packing default.
    std::int8_t aoChannel = 0;
    std::int8_t roughnessChannel = 1;
    std::int8_t metallicChannel = 2;
    std::string heightMap;
    float heightScale = 0.02F;
    float mainTilingU = 1.0F;
    float mainTilingV = 1.0F;
    float mainOffsetU = 0.0F;
    float mainOffsetV = 0.0F;
    float emissiveTilingU = 1.0F;
    float emissiveTilingV = 1.0F;
    float emissiveOffsetU = 0.0F;
    float emissiveOffsetV = 0.0F;
    float detailTilingU = 1.0F;
    float detailTilingV = 1.0F;
    float detailOffsetU = 0.0F;
    float detailOffsetV = 0.0F;
    bool triplanar = false;
    float triplanarSharpness = 4.0F;
    std::string detailMaskMap;
    std::string detailAlbedoMap;
    std::string detailNormalMap;
    float detailNormalScale = 1.0F;
    float clearCoat = 0.0F;
    float clearCoatSmoothness = 0.9F;
    std::string clearCoatMaskMap;
    std::string clearCoatRoughnessMap;
    float anisotropy = 0.0F;
    float anisotropyRotation = 0.0F;
    Vec3 sheenColor{};
    float sheenRoughness = 0.5F;
    float transmission = 0.0F;
    float thickness = 1.0F;
    bool operator==(const Material&) const = default;
};

struct SceneObject {
    std::uint64_t id = 0;
    std::uint64_t templateId = 0;
    ObjectType type = ObjectType::Cube;
    std::string name;
    std::uint64_t parentId = 0; // Hierarchy grouping; transform values remain world-space.
    Transform transform{};
    Material material{}; // used by primitives; models use materialSlots
    // --- Model objects (type == ObjectType::Model) ---
    std::string modelPath;    // project-relative .fbx path
    std::uint64_t modelHash = 0; // content hash: dedupe + stale-file detection
    std::vector<Material> materialSlots; // one per imported submesh slot
    // --- Lighting ---
    // Per-object shadow participation (the Material cast/receive fields are
    // kept for file compatibility but no longer drive rendering).
    bool castShadow = true;
    bool receiveShadow = true;
    // Valid only when type == ObjectType::DirectionalLight.
    DirectionalLight directionalLight{};
    // --- Runtime slot state (Play sessions only; never serialized) ---
    // A deleted instance keeps its slot so compiled event rows keep their
    // indices, but every Play-time consumer skips dead slots. Reusing a slot
    // bumps the generation so a stale redirect never reaches the new object.
    bool runtimeDead = false;
    std::uint32_t runtimeGeneration = 0;
    std::uint32_t runtimeFreeNext = kNoObjectIndex; // intrusive dead-slot list
    std::uint32_t runtimeSource = kNoObjectIndex;  // slot this instance came from
};

struct ObjectTemplate {
    std::uint64_t id = 0;
    std::string name;
    SceneObject prototype{};
};

class Scene {
public:
    SceneObject& AddObject(ObjectType type);
    std::uint64_t FindOrCreateTemplate(ObjectType type);
    // Masters are matched by type, model hash, material, slots, rotation,
    // and scale: changed settings create a distinct master.
    std::uint64_t FindOrCreateTemplate(const SceneObject& prototype);
    std::uint64_t Instantiate(std::uint64_t templateId);
    // Copy a linked instance's settings (material, slots, model fields,
    // rotation, scale -- not position or name) back into its master, and
    // apply them to every other instance of that master, so existing and
    // future copies match the edited original. The editor calls this only
    // on demand (Update Library Master); automatic edit commits sync
    // material only (see below). False when the object does not exist or
    // is not linked to a master.
    bool UpdateTemplateFromObject(std::uint64_t objectId);
    // Material-only version of the above: copies material, slots and model
    // fields (not rotation or scale) to the master and sibling copies. The
    // editor calls this automatically when an instance's material edits
    // commit; transforms stay per-instance unless explicitly published
    // with UpdateTemplateFromObject. False when unlinked.
    bool SyncTemplateMaterialFromObject(std::uint64_t objectId);
    ObjectTemplate* FindTemplate(std::uint64_t templateId);
    const ObjectTemplate* FindTemplate(std::uint64_t templateId) const;
    bool ReplaceTemplates(std::vector<ObjectTemplate> templates);
    std::uint64_t DuplicateObject(std::uint64_t id);
    bool RemoveObject(std::uint64_t id);
    // Event runtime only: appends a live copy of a source object (mesh/model
    // fields, materials, rotation, scale, shadow flags) with a fresh id at the
    // given position. Never bumps the structure revision - compiled event rows
    // keep their indices - so the runtime grows its own per-object tables.
    // A dead runtime slot is reused first (its generation is bumped); the
    // object list may reallocate. sourceIndex is the slot the copy came from
    // (mode 1 of the delete action targets every instance of a source).
    // Returns the index of the new object.
    std::size_t AppendRuntimeInstance(const SceneObject& source, const Vec3& position,
                                     std::uint32_t sourceIndex);
    // Runtime slots (Play only): a deleted object keeps its slot in place.
    // Only slots created at runtime are reused, so a compiled row that
    // references an edit object can never silently reach a new one.
    bool IsRuntimeSlotDead(std::size_t index) const;
    bool MarkRuntimeSlotDead(std::size_t index);
    bool SetParent(std::uint64_t id, std::uint64_t parentId);
    bool ReplaceObjects(std::vector<SceneObject> objects);
    SceneObject* FindObject(std::uint64_t id);
    const SceneObject* FindObject(std::uint64_t id) const;

    // Directional lights are ordinary scene objects (their transform is
    // the light position/orientation); any number may exist. A new one
    // starts at (6, 6, 6) aimed at the world origin.
    std::uint64_t AddDirectionalLight();
    // Hemisphere lights have no transform and live in their own list.
    // IDs come from a monotonic counter and are never reused.
    std::uint64_t AddHemisphereLight();
    bool RemoveHemisphereLight(std::uint64_t id);
    HemisphereLight* FindHemisphereLight(std::uint64_t id);
    const HemisphereLight* FindHemisphereLight(std::uint64_t id) const;
    bool ReplaceHemisphereLights(std::vector<HemisphereLight> lights);
    std::vector<HemisphereLight>& HemisphereLights() { return m_hemisphereLights; }
    const std::vector<HemisphereLight>& HemisphereLights() const
    {
        return m_hemisphereLights;
    }

    std::vector<SceneObject>& Objects() { return m_objects; }
    const std::vector<SceneObject>& Objects() const { return m_objects; }
    std::vector<ObjectTemplate>& Templates() { return m_templates; }
    const std::vector<ObjectTemplate>& Templates() const { return m_templates; }

    // Per-scene event sheet. Copying a Scene copies its sheet, so a runtime
    // scene copy and the edit scene stay independent.
    EventSheet& Events() { return m_eventSheet; }
    const EventSheet& Events() const { return m_eventSheet; }
    void SetEventSheet(EventSheet sheet) { m_eventSheet = std::move(sheet); }

    // Bumped whenever the object list changes shape or order. The event
    // runtime compiles against object indices and recompiles when this
    // differs from the revision it compiled at.
    std::uint64_t StructureRevision() const { return m_structureRevision; }

    // Monotonic id counters. Saved with the document so ids are never
    // reused after a deletion + reload (an old event would otherwise adopt
    // a new object). Reserve* only ever moves a counter forward.
    std::uint64_t NextObjectId() const { return m_nextId; }
    std::uint64_t NextTemplateId() const { return m_nextTemplateId; }
    std::uint64_t NextLightId() const { return m_nextLightId; }
    void ReserveObjectIds(std::uint64_t nextId)
    {
        m_nextId = (std::max)(m_nextId, nextId);
    }
    void ReserveTemplateIds(std::uint64_t nextId)
    {
        m_nextTemplateId = (std::max)(m_nextTemplateId, nextId);
    }
    void ReserveLightIds(std::uint64_t nextId)
    {
        m_nextLightId = (std::max)(m_nextLightId, nextId);
    }

private:
    std::vector<SceneObject> m_objects;
    // Last known index per object id (see FindObject); validated on every
    // use, so direct mutation of Objects() cannot stale it into a wrong hit.
    mutable std::unordered_map<std::uint64_t, std::size_t> m_indexCache;
    std::vector<ObjectTemplate> m_templates;
    std::vector<HemisphereLight> m_hemisphereLights;
    EventSheet m_eventSheet;
    std::uint64_t m_nextId = 1;
    std::uint64_t m_nextTemplateId = 1;
    std::uint64_t m_nextLightId = 1;
    std::uint64_t m_structureRevision = 0;
    std::uint32_t m_objectTypeCounts[static_cast<std::size_t>(ObjectType::Count)]{};
    // Head of the dead-slot free list (runtime only).
    std::uint32_t m_runtimeFreeHead = kNoObjectIndex;
};

} // namespace eg
