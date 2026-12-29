#include <eg/engine/Scene.hpp>

#include <algorithm>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace eg {

std::string_view ObjectTypeName(const ObjectType type)
{
    constexpr std::string_view names[] = {"cube",   "capsule", "sphere", "plane",
                                          "cylinder", "model",   "directionallight"};
    const auto index = static_cast<std::size_t>(type);
    return index < std::size(names) ? names[index] : std::string_view{};
}

std::optional<ObjectType> ObjectTypeFromString(const std::string_view name)
{
    for (std::size_t index = 0; index < static_cast<std::size_t>(ObjectType::Count); ++index) {
        const auto type = static_cast<ObjectType>(index);
        if (ObjectTypeName(type) == name)
            return type;
    }
    return std::nullopt;
}

SceneObject& Scene::AddObject(const ObjectType type)
{
    SceneObject object;
    object.id = m_nextId++;
    object.type = type;
    object.transform = {}; // Every new object starts at the world origin.

    const std::string_view typeName = ObjectTypeName(type);
    if (typeName.empty()) {
        object.type = ObjectType::Cube;
    }
    const std::string_view safeTypeName = typeName.empty() ? ObjectTypeName(ObjectType::Cube) : typeName;
    auto& typeCount = m_objectTypeCounts[static_cast<std::size_t>(object.type)];
    do {
        std::string displayName(safeTypeName);
        displayName.front() = static_cast<char>(displayName.front() - ('a' - 'A'));
        object.name = displayName + " " + std::to_string(++typeCount);
    }
    while (std::any_of(m_objects.begin(), m_objects.end(), [&object](const SceneObject& existing) {
        return existing.name == object.name;
    }));

    m_objects.push_back(std::move(object));
    ++m_structureRevision;
    return m_objects.back();
}

std::size_t Scene::AppendRuntimeInstance(const SceneObject& source, const Vec3& position,
                                         const std::uint32_t sourceIndex)
{
    SceneObject instance = source;
    instance.id = m_nextId++;
    instance.templateId = 0; // a runtime copy is not a library instance
    instance.parentId = 0;
    instance.transform.position = position;
    instance.runtimeDead = false;
    instance.runtimeSource = sourceIndex;
    // Unique name so name-based expressions stay unambiguous; ids are unique.
    instance.name = source.name + " #" + std::to_string(instance.id);
    std::size_t index = 0;
    if (m_runtimeFreeHead != kNoObjectIndex) {
        // Reuse a deleted runtime slot: the object list never grows past its
        // peak and the generation bump keeps stale redirects away.
        index = m_runtimeFreeHead;
        m_runtimeFreeHead = m_objects[index].runtimeFreeNext;
        instance.runtimeGeneration = m_objects[index].runtimeGeneration + 1;
        m_objects[index] = std::move(instance);
    } else {
        instance.runtimeGeneration = 0; // a fresh slot starts its own identity
        m_objects.push_back(std::move(instance));
        index = m_objects.size() - 1;
        ++m_objectTypeCounts[static_cast<std::size_t>(m_objects[index].type)];
    }
    m_objects[index].runtimeFreeNext = kNoObjectIndex;
    // No structure revision bump: compiled rows keep their indices and the
    // new object is appended after all of them.
    return index;
}

bool Scene::IsRuntimeSlotDead(const std::size_t index) const
{
    // kNoObjectIndex is out of range, so a missing reference counts as dead.
    return index >= m_objects.size() || m_objects[index].runtimeDead;
}

bool Scene::MarkRuntimeSlotDead(const std::size_t index)
{
    if (index >= m_objects.size() || m_objects[index].runtimeDead)
        return false;
    SceneObject& object = m_objects[index];
    object.runtimeDead = true;
    // Only slots created at runtime are reused: a compiled row referencing an
    // edit object must never silently reach a different object.
    if (object.runtimeSource != kNoObjectIndex) {
        object.runtimeFreeNext = m_runtimeFreeHead;
        m_runtimeFreeHead = static_cast<std::uint32_t>(index);
    }
    return true;
}

std::uint64_t Scene::FindOrCreateTemplate(const ObjectType type)
{
    if (ObjectTypeName(type).empty()) return 0;
    SceneObject prototype;
    prototype.type = type;
    return FindOrCreateTemplate(prototype);
}

std::uint64_t Scene::FindOrCreateTemplate(const SceneObject& prototype)
{
    // Directional lights are scene places, not reusable masters: they must
    // never enter the Library, or Instantiate could mint extra lights with
    // their own transforms instead of going through AddDirectionalLight.
    if (prototype.type == ObjectType::DirectionalLight) return 0;
    if (ObjectTypeName(prototype.type).empty()) return 0;
    const bool isModel = prototype.type == ObjectType::Model;
    const auto found = std::find_if(m_templates.begin(), m_templates.end(),
        [&prototype, isModel](const ObjectTemplate& item) {
            if (item.prototype.type != prototype.type) return false;
            if (isModel && prototype.modelHash != 0 &&
                item.prototype.modelHash != prototype.modelHash)
                return false;
            // A master is identified by its settings, not just its type:
            // same type/hash with different material, slots, rotation or
            // scale is a different master. (Previously the material check
            // compared against a default Material, so any customized
            // prototype silently reused the first default master and its
            // instances lost the custom material.)
            return item.prototype.material == prototype.material &&
                item.prototype.materialSlots == prototype.materialSlots &&
                item.prototype.transform.rotation == prototype.transform.rotation &&
                item.prototype.transform.scale == prototype.transform.scale;
        });
    if (found != m_templates.end()) return found->id;

    ObjectTemplate objectTemplate;
    objectTemplate.id = m_nextTemplateId++;
    objectTemplate.name = prototype.name;
    if (objectTemplate.name.empty()) {
        objectTemplate.name.assign(ObjectTypeName(prototype.type));
        if (!objectTemplate.name.empty())
            objectTemplate.name.front() =
                static_cast<char>(objectTemplate.name.front() - ('a' - 'A'));
    }
    objectTemplate.prototype = prototype;
    objectTemplate.prototype.id = 0;
    objectTemplate.prototype.templateId = 0;
    objectTemplate.prototype.parentId = 0;
    objectTemplate.prototype.name = objectTemplate.name;
    m_templates.push_back(std::move(objectTemplate));
    return m_templates.back().id;
}

std::uint64_t Scene::Instantiate(const std::uint64_t templateId)
{
    const ObjectTemplate* source = FindTemplate(templateId);
    if (source == nullptr) return 0;
    if (source->prototype.type == ObjectType::DirectionalLight) return 0;
    const SceneObject prototype = source->prototype;
    SceneObject& added = AddObject(prototype.type);
    const std::uint64_t id = added.id;
    SceneObject instance = prototype;
    instance.id = id;
    instance.templateId = templateId;
    instance.name = added.name;
    instance.parentId = 0;
    // Spawn at the origin, but keep the master's rotation and scale:
    // copies must carry the original's settings (previously the whole
    // transform was reset, so library instances lost size/rotation).
    instance.transform.position = {};
    *FindObject(id) = std::move(instance);
    ++m_structureRevision;
    return id;
}

std::uint64_t Scene::AddDirectionalLight()
{
    SceneObject& added = AddObject(ObjectType::DirectionalLight);
    const std::uint64_t id = added.id;
    SceneObject* object = FindObject(id);
    if (object == nullptr)
        return 0;
    object->transform.position = {6.0F, 6.0F, 6.0F};
    object->transform.rotation = EulerDegreesFromDirection(
        NormalizeOr({-object->transform.position.x, -object->transform.position.y,
                     -object->transform.position.z},
                    {-1.0F, -1.0F, -1.0F}));
    object->transform.scale = {1.0F, 1.0F, 1.0F};
    object->directionalLight = DirectionalLight{};
    // AddObject produced "Directionallight N"; spell it as two words while
    // keeping the uniquified number, so the Objects list reads clearly.
    constexpr std::string_view prefix = "Directionallight";
    if (object->name.starts_with(prefix))
        object->name = "Directional Light" + object->name.substr(prefix.size());
    ++m_structureRevision;
    return id;
}

std::uint64_t Scene::AddHemisphereLight()
{
    HemisphereLight light;
    light.id = m_nextLightId++;
    // First free name in the "Hemisphere Light", "Hemisphere Light 2", ...
    // sequence (AddObject-style uniquification without renumbering after
    // removals).
    light.name = "Hemisphere Light";
    std::uint32_t suffix = 2;
    while (std::any_of(m_hemisphereLights.begin(), m_hemisphereLights.end(),
                       [&light](const HemisphereLight& existing) {
                           return existing.name == light.name;
                       })) {
        light.name = "Hemisphere Light " + std::to_string(suffix++);
    }
    const std::uint64_t id = light.id;
    m_hemisphereLights.push_back(std::move(light));
    return id;
}

bool Scene::RemoveHemisphereLight(const std::uint64_t id)
{
    const auto found = std::find_if(m_hemisphereLights.begin(), m_hemisphereLights.end(),
                                     [id](const HemisphereLight& light) {
                                         return light.id == id;
                                     });
    if (found == m_hemisphereLights.end())
        return false;
    m_hemisphereLights.erase(found);
    return true;
}

HemisphereLight* Scene::FindHemisphereLight(const std::uint64_t id)
{
    const auto found = std::find_if(m_hemisphereLights.begin(), m_hemisphereLights.end(),
                                     [id](const HemisphereLight& light) {
                                         return light.id == id;
                                     });
    return found == m_hemisphereLights.end() ? nullptr : &*found;
}

const HemisphereLight* Scene::FindHemisphereLight(const std::uint64_t id) const
{
    const auto found = std::find_if(m_hemisphereLights.begin(), m_hemisphereLights.end(),
                                     [id](const HemisphereLight& light) {
                                         return light.id == id;
                                     });
    return found == m_hemisphereLights.end() ? nullptr : &*found;
}

bool Scene::ReplaceHemisphereLights(std::vector<HemisphereLight> lights)
{
    std::unordered_set<std::uint64_t> ids;
    std::uint64_t largestId = 0;
    for (const HemisphereLight& light : lights) {
        if (light.id == 0 || light.id == std::numeric_limits<std::uint64_t>::max() ||
            !ids.insert(light.id).second)
            return false;
        largestId = (std::max)(largestId, light.id);
    }
    m_hemisphereLights = std::move(lights);
    if (largestId != 0)
        m_nextLightId = (std::max)(m_nextLightId, largestId + 1);
    return true;
}

bool Scene::UpdateTemplateFromObject(const std::uint64_t objectId)
{
    const SceneObject* object = FindObject(objectId);
    if (object == nullptr || object->templateId == 0) return false;
    ObjectTemplate* master = FindTemplate(object->templateId);
    if (master == nullptr) return false;
    // Settings only: position (instances spawn at the origin), name, and
    // ids stay as they are on the master.
    master->prototype.type = object->type;
    master->prototype.material = object->material;
    master->prototype.materialSlots = object->materialSlots;
    master->prototype.modelPath = object->modelPath;
    master->prototype.modelHash = object->modelHash;
    master->prototype.transform.rotation = object->transform.rotation;
    master->prototype.transform.scale = object->transform.scale;
    // Apply the same settings to every other instance of this master, so
    // existing copies match the original too -- not just future ones.
    // Each copy keeps its own position and name.
    for (SceneObject& sibling : m_objects) {
        if (sibling.id == objectId || sibling.templateId != master->id)
            continue;
        sibling.type = master->prototype.type;
        sibling.material = master->prototype.material;
        sibling.materialSlots = master->prototype.materialSlots;
        sibling.modelPath = master->prototype.modelPath;
        sibling.modelHash = master->prototype.modelHash;
        sibling.transform.rotation = master->prototype.transform.rotation;
        sibling.transform.scale = master->prototype.transform.scale;
    }
    return true;
}

bool Scene::SyncTemplateMaterialFromObject(const std::uint64_t objectId)
{
    const SceneObject* object = FindObject(objectId);
    if (object == nullptr || object->templateId == 0) return false;
    ObjectTemplate* master = FindTemplate(object->templateId);
    if (master == nullptr) return false;
    // Material settings only: rotation and scale stay per-instance (the
    // master prototype keeps its own rotation/scale for new instances).
    master->prototype.type = object->type;
    master->prototype.material = object->material;
    master->prototype.materialSlots = object->materialSlots;
    master->prototype.modelPath = object->modelPath;
    master->prototype.modelHash = object->modelHash;
    for (SceneObject& sibling : m_objects) {
        if (sibling.id == objectId || sibling.templateId != master->id)
            continue;
        sibling.type = master->prototype.type;
        sibling.material = master->prototype.material;
        sibling.materialSlots = master->prototype.materialSlots;
        sibling.modelPath = master->prototype.modelPath;
        sibling.modelHash = master->prototype.modelHash;
    }
    return true;
}

ObjectTemplate* Scene::FindTemplate(const std::uint64_t templateId)
{
    const auto found = std::find_if(m_templates.begin(), m_templates.end(),
        [templateId](const ObjectTemplate& item) { return item.id == templateId; });
    return found == m_templates.end() ? nullptr : &*found;
}

const ObjectTemplate* Scene::FindTemplate(const std::uint64_t templateId) const
{
    const auto found = std::find_if(m_templates.begin(), m_templates.end(),
        [templateId](const ObjectTemplate& item) { return item.id == templateId; });
    return found == m_templates.end() ? nullptr : &*found;
}

bool Scene::ReplaceTemplates(std::vector<ObjectTemplate> templates)
{
    std::unordered_set<std::uint64_t> ids;
    std::uint64_t largestId = 0;
    for (const ObjectTemplate& objectTemplate : templates) {
        if (objectTemplate.id == 0 ||
            objectTemplate.id == std::numeric_limits<std::uint64_t>::max() ||
            !ids.insert(objectTemplate.id).second || objectTemplate.name.empty() ||
            objectTemplate.prototype.type == ObjectType::DirectionalLight ||
            ObjectTypeName(objectTemplate.prototype.type).empty())
            return false;
        largestId = (std::max)(largestId, objectTemplate.id);
    }
    m_templates = std::move(templates);
    m_nextTemplateId = (std::max)(m_nextTemplateId, largestId + 1);
    return true;
}

std::uint64_t Scene::DuplicateObject(const std::uint64_t id)
{
    const SceneObject* source = FindObject(id);
    if (source == nullptr)
        return 0;
    SceneObject duplicate = *source;
    const std::string sourceName = source->name;
    const ObjectType type = source->type;
    const Vec3 position = source->transform.position;

    SceneObject& added = AddObject(type);
    const std::uint64_t duplicateId = added.id;
    std::string duplicateName = sourceName + " Copy";
    std::uint32_t suffix = 2;
    while (std::any_of(m_objects.begin(), m_objects.end(), [&duplicateName](const SceneObject& item) {
        return item.name == duplicateName;
    })) {
        duplicateName = sourceName + " Copy " + std::to_string(suffix++);
    }

    duplicate.id = duplicateId;
    duplicate.name = std::move(duplicateName);
    duplicate.transform.position = {position.x + 1.0F, position.y, position.z};
    *FindObject(duplicateId) = std::move(duplicate);
    ++m_structureRevision;
    return duplicateId;
}

bool Scene::ReplaceObjects(std::vector<SceneObject> objects)
{
    std::unordered_set<std::uint64_t> ids;
    std::uint64_t largestId = 0;
    std::uint32_t typeCounts[static_cast<std::size_t>(ObjectType::Count)]{};
    for (const SceneObject& object : objects) {
        if (object.id == 0 || !ids.insert(object.id).second ||
            object.id == std::numeric_limits<std::uint64_t>::max())
            return false;
        largestId = (std::max)(largestId, object.id);
        if (ObjectTypeName(object.type).empty()) return false;
        ++typeCounts[static_cast<std::size_t>(object.type)];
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
    m_runtimeFreeHead = kNoObjectIndex; // a replaced list has no dead slots
    for (std::size_t index = 0; index < std::size(typeCounts); ++index)
        m_objectTypeCounts[index] = (std::max)(m_objectTypeCounts[index], typeCounts[index]);
    ++m_structureRevision;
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
    // Erasing shifts every later index: rebuild the runtime dead-slot list.
    m_runtimeFreeHead = kNoObjectIndex;
    for (std::size_t index = m_objects.size(); index > 0; --index) {
        SceneObject& object = m_objects[index - 1];
        if (!object.runtimeDead)
            continue;
        object.runtimeFreeNext = m_runtimeFreeHead;
        m_runtimeFreeHead = static_cast<std::uint32_t>(index - 1);
    }
    ++m_structureRevision;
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
    ++m_structureRevision;
    return true;
}

SceneObject* Scene::FindObject(const std::uint64_t id)
{
    return const_cast<SceneObject*>(static_cast<const Scene&>(*this).FindObject(id));
}

const SceneObject* Scene::FindObject(const std::uint64_t id) const
{
    // The cache is only a hint: callers mutate Objects() directly, so a
    // cached index is trusted only when it is in range and still holds the
    // same live object. Anything else falls back to the linear search.
    const auto cached = m_indexCache.find(id);
    if (cached != m_indexCache.end() && cached->second < m_objects.size()) {
        const SceneObject& candidate = m_objects[cached->second];
        if (candidate.id == id && !candidate.runtimeDead)
            return &candidate;
    }
    // A dead runtime slot is gone for every consumer; its id is never found.
    for (std::size_t index = 0; index < m_objects.size(); ++index) {
        const SceneObject& object = m_objects[index];
        if (object.id == id && !object.runtimeDead) {
            m_indexCache[id] = index;
            return &object;
        }
    }
    return nullptr;
}

} // namespace eg
