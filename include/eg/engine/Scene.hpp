#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eg {

enum class ObjectType : std::uint8_t {
    Cube,
    Capsule,
    Sphere,
    Plane,
    Cylinder,
    Model,
    Count,
};

// Stable lowercase names are shared by the scene model and scene file format.
std::string_view ObjectTypeName(ObjectType type);
std::optional<ObjectType> ObjectTypeFromString(std::string_view name);

struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    bool operator==(const Vec3&) const = default;
};

struct Transform {
    Vec3 position{};
    Vec3 rotation{};
    Vec3 scale{1.0F, 1.0F, 1.0F};
};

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
    bool operator==(const Material&) const = default;
};

enum class BodyType : std::uint8_t {
    None,    // No collision.
    Static,  // Collides and never moves.
    Dynamic, // Falls and reacts to collisions.
    Kinematic, // Moves at its set velocity and pushes dynamic bodies; ignores forces.
};

struct PhysicsProperties {
    BodyType body = BodyType::Static;
    float mass = 1.0F; // Kilograms; used by dynamic bodies.
    float friction = 0.5F;
    float restitution = 0.0F; // Bounciness, 0 to 1.
    float gravityScale = 1.0F; // Dynamic only; 0 floats, negative rises.
    float linearDamping = 0.05F;
    float angularDamping = 0.05F;
    Vec3 linearVelocity{};  // Initial velocity in metres per second.
    Vec3 angularVelocity{}; // Initial spin in degrees per second.
    bool operator==(const PhysicsProperties&) const = default;
};

struct SceneObject {
    std::uint64_t id = 0;
    std::uint64_t templateId = 0;
    ObjectType type = ObjectType::Cube;
    std::string name;
    std::uint64_t parentId = 0; // Hierarchy grouping; transform values remain world-space.
    Transform transform{};
    PhysicsProperties physics{};
    Material material{}; // used by primitives; models use materialSlots
    // --- Model objects (type == ObjectType::Model) ---
    std::string modelPath;    // project-relative .fbx path
    std::uint64_t modelHash = 0; // content hash: dedupe + stale-file detection
    std::vector<Material> materialSlots; // one per imported submesh slot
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
    // Model masters are unique by content hash; primitives by type.
    std::uint64_t FindOrCreateTemplate(const SceneObject& prototype);
    std::uint64_t Instantiate(std::uint64_t templateId);
    ObjectTemplate* FindTemplate(std::uint64_t templateId);
    const ObjectTemplate* FindTemplate(std::uint64_t templateId) const;
    bool ReplaceTemplates(std::vector<ObjectTemplate> templates);
    std::uint64_t DuplicateObject(std::uint64_t id);
    bool RemoveObject(std::uint64_t id);
    bool SetParent(std::uint64_t id, std::uint64_t parentId);
    bool ReplaceObjects(std::vector<SceneObject> objects);
    SceneObject* FindObject(std::uint64_t id);
    const SceneObject* FindObject(std::uint64_t id) const;

    std::vector<SceneObject>& Objects() { return m_objects; }
    const std::vector<SceneObject>& Objects() const { return m_objects; }
    std::vector<ObjectTemplate>& Templates() { return m_templates; }
    const std::vector<ObjectTemplate>& Templates() const { return m_templates; }

private:
    std::vector<SceneObject> m_objects;
    std::vector<ObjectTemplate> m_templates;
    std::uint64_t m_nextId = 1;
    std::uint64_t m_nextTemplateId = 1;
    std::uint32_t m_objectTypeCounts[static_cast<std::size_t>(ObjectType::Count)]{};
};

} // namespace eg
