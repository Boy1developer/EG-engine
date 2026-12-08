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
    } else {
        object.name = "Capsule " + std::to_string(++m_capsuleCount);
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

void Scene::SetObjects(std::vector<SceneObject> objects)
{
    m_objects = std::move(objects);
    for (const SceneObject& object : m_objects)
        m_nextId = (std::max)(m_nextId, object.id + 1);
}

void Scene::Load(std::vector<SceneObject> objects, const std::uint64_t nextId,
                 const std::uint32_t cubeCount, const std::uint32_t capsuleCount)
{
    m_nextId = (std::max)(nextId, std::uint64_t{1});
    m_cubeCount = cubeCount;
    m_capsuleCount = capsuleCount;
    SetObjects(std::move(objects));
}

} // namespace eg
