#include <eg/editor/EditorHistory.hpp>

#include <algorithm>
#include <utility>

namespace eg::editor {
namespace {

class ObjectEditCommand final : public EditorCommand {
public:
    ObjectEditCommand(SceneObject before, SceneObject after)
        : m_before(std::move(before)), m_after(std::move(after))
    {
    }

    void Undo(Scene& scene) const override { Apply(scene, m_before); }
    void Redo(Scene& scene) const override { Apply(scene, m_after); }

private:
    static void Apply(Scene& scene, const SceneObject& state)
    {
        if (SceneObject* object = scene.FindObject(state.id))
            *object = state;
    }

    SceneObject m_before;
    SceneObject m_after;
};

class SnapshotCommand final : public EditorCommand {
public:
    SnapshotCommand(SceneSnapshot before, SceneSnapshot after)
        : m_before(std::move(before)), m_after(std::move(after))
    {
    }

    void Undo(Scene& scene) const override { Apply(scene, m_before); }
    void Redo(Scene& scene) const override { Apply(scene, m_after); }

private:
    static void Apply(Scene& scene, const SceneSnapshot& state)
    {
        scene.ReplaceObjects(state.objects);
        scene.ReplaceHemisphereLights(state.hemisphereLights);
        scene.SetEventSheet(state.eventSheet);
    }

private:
    SceneSnapshot m_before;
    SceneSnapshot m_after;
};

bool SameObject(const SceneObject& a, const SceneObject& b)
{
    const Transform& ta = a.transform;
    const Transform& tb = b.transform;
    return a.id == b.id && a.type == b.type && a.name == b.name &&
        a.parentId == b.parentId && a.templateId == b.templateId &&
        a.modelPath == b.modelPath && a.modelHash == b.modelHash &&
        a.materialSlots == b.materialSlots && a.material == b.material &&
        a.castShadow == b.castShadow && a.receiveShadow == b.receiveShadow &&
        a.directionalLight == b.directionalLight &&
        ta.position.x == tb.position.x && ta.position.y == tb.position.y &&
        ta.position.z == tb.position.z && ta.rotation.x == tb.rotation.x &&
        ta.rotation.y == tb.rotation.y && ta.rotation.z == tb.rotation.z &&
        ta.scale.x == tb.scale.x && ta.scale.y == tb.scale.y && ta.scale.z == tb.scale.z;
}

bool SameScene(const SceneSnapshot& left, const SceneSnapshot& right)
{
    if (left.objects.size() != right.objects.size() ||
        !(left.hemisphereLights == right.hemisphereLights) ||
        !(left.eventSheet == right.eventSheet))
        return false;
    for (std::size_t i = 0; i < left.objects.size(); ++i) {
        if (!SameObject(left.objects[i], right.objects[i]))
            return false;
    }
    return true;
}

} // namespace

TransformCommand::TransformCommand(std::vector<TransformState> before,
                                   std::vector<TransformState> after)
    : m_before(std::move(before)), m_after(std::move(after))
{
}

void TransformCommand::Apply(Scene& scene, const std::vector<TransformState>& states)
{
    for (const TransformState& state : states) {
        if (SceneObject* object = scene.FindObject(state.objectId))
            object->transform = state.transform;
    }
}

void TransformCommand::Undo(Scene& scene) const
{
    Apply(scene, m_before);
}

void TransformCommand::Redo(Scene& scene) const
{
    Apply(scene, m_after);
}

EventSheetEditCommand::EventSheetEditCommand(EventSheet before, EventSheet after)
    : m_before(std::move(before)), m_after(std::move(after))
{
}

void EventSheetEditCommand::Apply(Scene& scene, const EventSheet& sheet)
{
    scene.SetEventSheet(sheet);
}

void EventSheetEditCommand::Undo(Scene& scene) const
{
    Apply(scene, m_before);
}

void EventSheetEditCommand::Redo(Scene& scene) const
{
    Apply(scene, m_after);
}

void EditorHistory::PushObjectEdit(SceneObject before, SceneObject after)
{
    if (SameObject(before, after)) return;
    if (m_cursor < m_commands.size())
        m_commands.erase(m_commands.begin() + static_cast<std::ptrdiff_t>(m_cursor), m_commands.end());
    m_commands.push_back(std::make_unique<ObjectEditCommand>(std::move(before), std::move(after)));
    if (m_commands.size() > m_capacity)
        m_commands.erase(m_commands.begin());
    m_cursor = m_commands.size();
    ++m_generation;
}

void EditorHistory::PushSceneSnapshot(SceneSnapshot before, SceneSnapshot after)
{
    if (SameScene(before, after)) return;
    if (m_cursor < m_commands.size())
        m_commands.erase(m_commands.begin() + static_cast<std::ptrdiff_t>(m_cursor), m_commands.end());
    m_commands.push_back(std::make_unique<SnapshotCommand>(std::move(before), std::move(after)));
    if (m_commands.size() > m_capacity)
        m_commands.erase(m_commands.begin());
    m_cursor = m_commands.size();
    ++m_generation;
}

void EditorHistory::Push(std::vector<TransformState> before, std::vector<TransformState> after)
{
    if (before.empty() || before.size() != after.size())
        return;
    if (m_cursor < m_commands.size())
        m_commands.erase(m_commands.begin() + static_cast<std::ptrdiff_t>(m_cursor), m_commands.end());
    m_commands.push_back(std::make_unique<TransformCommand>(std::move(before), std::move(after)));
    if (m_commands.size() > m_capacity)
        m_commands.erase(m_commands.begin());
    m_cursor = m_commands.size();
    ++m_generation;
}

void EditorHistory::PushEventSheetEdit(EventSheet before, EventSheet after)
{
    if (before == after)
        return;
    if (m_cursor < m_commands.size())
        m_commands.erase(m_commands.begin() + static_cast<std::ptrdiff_t>(m_cursor), m_commands.end());
    m_commands.push_back(std::make_unique<EventSheetEditCommand>(std::move(before), std::move(after)));
    if (m_commands.size() > m_capacity)
        m_commands.erase(m_commands.begin());
    m_cursor = m_commands.size();
    ++m_generation;
}

void EditorHistory::Clear()
{
    m_commands.clear();
    m_cursor = 0;
    ++m_generation;
}

bool EditorHistory::Undo(Scene& scene)
{
    if (m_cursor == 0)
        return false;
    m_commands[--m_cursor]->Undo(scene);
    ++m_generation;
    return true;
}

bool EditorHistory::Redo(Scene& scene)
{
    if (m_cursor >= m_commands.size())
        return false;
    m_commands[m_cursor++]->Redo(scene);
    ++m_generation;
    return true;
}

} // namespace eg::editor
