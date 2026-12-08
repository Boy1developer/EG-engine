#include <eg/engine/Scene.hpp>

#include <algorithm>
#include <utility>

namespace eg {

SceneObject& Scene::AddObject(const ObjectType type)
{
    SceneObject object;
    object.id = m_nextId++;
    object.type = type;
    object.transform = {}; // Every new object starts at the world origin.

    if (type == ObjectType::Cube) {
        object.name = "Cube " + std::to_string(++m_cubeCount);
    } else if (type == ObjectType::Capsule) {
        object.name = "Capsule " + std::to_string(++m_capsuleCount);
    } else {
        object.name = "Sphere " + std::to_string(++m_sphereCount);
    }

    m_objects.push_back(std::move(object));
    return m_objects.back();
}

bool Scene::RemoveObject(const std::uint64_t id)
{
    const auto it = std::find_if(m_objects.begin(), m_objects.end(),
                                 [id](const SceneObject& object) { return object.id == id; });
    if (it == m_objects.end())
        return false;

    m_objects.erase(it);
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
