#include <eg/engine/Scene.hpp>

#include <algorithm>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace eg {

SceneObject& Scene::AddObject(const ObjectType type)
{
    SceneObject object;
    object.id = m_nextId++;
    object.type = type;
    object.transform = {}; // Every new object starts at the world origin.

    const char* typeName = "Cube";
    std::uint32_t* typeCount = &m_cubeCount;
    switch (type) {
    case ObjectType::Cube: break;
    case ObjectType::Capsule: typeName = "Capsule"; typeCount = &m_capsuleCount; break;
    case ObjectType::Sphere: typeName = "Sphere"; typeCount = &m_sphereCount; break;
    case ObjectType::Plane: typeName = "Plane"; typeCount = &m_planeCount; break;
    case ObjectType::Cylinder: typeName = "Cylinder"; typeCount = &m_cylinderCount; break;
    }
    do { object.name = std::string(typeName) + " " + std::to_string(++(*typeCount)); }
    while (std::any_of(m_objects.begin(), m_objects.end(), [&object](const SceneObject& existing) {
        return existing.name == object.name;
    }));

    m_objects.push_back(std::move(object));
    return m_objects.back();
}

bool Scene::ReplaceObjects(std::vector<SceneObject> objects)
{
    std::unordered_set<std::uint64_t> ids;
    std::uint64_t largestId = 0;
    std::uint32_t cubes = 0;
    std::uint32_t capsules = 0;
    std::uint32_t spheres = 0;
    std::uint32_t planes = 0;
    std::uint32_t cylinders = 0;
    for (const SceneObject& object : objects) {
        if (object.id == 0 || !ids.insert(object.id).second ||
            object.id == std::numeric_limits<std::uint64_t>::max())
            return false;
        largestId = (std::max)(largestId, object.id);
        switch (object.type) {
        case ObjectType::Cube: ++cubes; break;
        case ObjectType::Capsule: ++capsules; break;
        case ObjectType::Sphere: ++spheres; break;
        case ObjectType::Plane: ++planes; break;
        case ObjectType::Cylinder: ++cylinders; break;
        default: return false;
        }
    }

    for (const SceneObject& object : objects) {
        if (object.parentId != 0 && !ids.contains(object.parentId))
            return false;
        std::unordered_set<std::uint64_t> ancestry;
        std::uint64_t parentId = object.parentId;
        while (parentId != 0) {
            if (parentId == object.id || !ancestry.insert(parentId).second)
                return false;
            const auto parent = std::find_if(objects.begin(), objects.end(),
                [parentId](const SceneObject& candidate) { return candidate.id == parentId; });
            if (parent == objects.end()) return false;
            parentId = parent->parentId;
        }
    }

    m_objects = std::move(objects);
    m_nextId = (std::max)(m_nextId, largestId + 1);
    m_cubeCount = (std::max)(m_cubeCount, cubes);
    m_capsuleCount = (std::max)(m_capsuleCount, capsules);
    m_sphereCount = (std::max)(m_sphereCount, spheres);
    m_planeCount = (std::max)(m_planeCount, planes);
    m_cylinderCount = (std::max)(m_cylinderCount, cylinders);
    return true;
}

bool Scene::RemoveObject(const std::uint64_t id)
{
    const auto it = std::find_if(m_objects.begin(), m_objects.end(),
                                 [id](const SceneObject& object) { return object.id == id; });
    if (it == m_objects.end())
        return false;

    m_objects.erase(it);
    for (SceneObject& child : m_objects) {
        if (child.parentId == id) child.parentId = 0;
    }
    return true;
}

bool Scene::SetParent(const std::uint64_t id, const std::uint64_t parentId)
{
    SceneObject* object = FindObject(id);
    if (object == nullptr || id == parentId ||
        (parentId != 0 && FindObject(parentId) == nullptr))
        return false;
    std::uint64_t ancestorId = parentId;
    while (ancestorId != 0) {
        if (ancestorId == id) return false;
        const SceneObject* ancestor = FindObject(ancestorId);
        if (ancestor == nullptr) return false;
        ancestorId = ancestor->parentId;
    }
    object->parentId = parentId;
    return true;
}

SceneObject* Scene::FindObject(const std::uint64_t id)
{
    const auto it = std::find_if(m_objects.begin(), m_objects.end(),
                                 [id](const SceneObject& object) { return object.id == id; });
    return it == m_objects.end() ? nullptr : &*it;
}

const SceneObject* Scene::FindObject(const std::uint64_t id) const
{
    const auto it = std::find_if(m_objects.begin(), m_objects.end(),
                                 [id](const SceneObject& object) { return object.id == id; });
    return it == m_objects.end() ? nullptr : &*it;
}

} // namespace eg
