#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace eg {

enum class ObjectType : std::uint8_t {
    Cube,
    Capsule,
};

struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;

    friend bool operator==(const Vec3&, const Vec3&) = default;
};

struct Transform {
    Vec3 position{};
    Vec3 rotation{};
    Vec3 scale{1.0F, 1.0F, 1.0F};

    friend bool operator==(const Transform&, const Transform&) = default;
};

enum class BodyType : std::uint8_t {
    None,    // No collision.
    Static,  // Collides and never moves.
    Dynamic, // Falls and reacts to collisions.
};

struct PhysicsProperties {
    BodyType body = BodyType::Static;
    float mass = 1.0F; // Kilograms; used by dynamic bodies.
    float friction = 0.5F;
    float restitution = 0.0F; // Bounciness, 0 to 1.

    friend bool operator==(const PhysicsProperties&, const PhysicsProperties&) = default;
};

struct SceneObject {
    std::uint64_t id = 0;
    ObjectType type = ObjectType::Cube;
    std::string name;
    Transform transform{};
    PhysicsProperties physics{};

    friend bool operator==(const SceneObject&, const SceneObject&) = default;
};

class Scene {
public:
    SceneObject& AddObject(ObjectType type);
    bool RemoveObject(std::uint64_t id);
    SceneObject* FindObject(std::uint64_t id);
    const SceneObject* FindObject(std::uint64_t id) const;

    std::vector<SceneObject>& Objects() { return m_objects; }
    const std::vector<SceneObject>& Objects() const { return m_objects; }

    // Replaces the object list (undo/redo). IDs already handed out are never reused.
    void SetObjects(std::vector<SceneObject> objects);
    // Replaces the whole scene, including the ID and name counters (scene loading).
    void Load(std::vector<SceneObject> objects, std::uint64_t nextId,
              std::uint32_t cubeCount, std::uint32_t capsuleCount);
    std::uint64_t NextId() const { return m_nextId; }
    std::uint32_t CubeCount() const { return m_cubeCount; }
    std::uint32_t CapsuleCount() const { return m_capsuleCount; }

private:
    std::vector<SceneObject> m_objects;
    std::uint64_t m_nextId = 1;
    std::uint32_t m_cubeCount = 0;
    std::uint32_t m_capsuleCount = 0;
};

} // namespace eg
