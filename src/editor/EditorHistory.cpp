#include <eg/editor/EditorHistory.hpp>

#include <algorithm>
#include <utility>

namespace eg::editor {
namespace {

class SnapshotCommand final : public EditorCommand {
public:
    SnapshotCommand(SceneSnapshot before, SceneSnapshot after)
        : m_before(std::move(before)), m_after(std::move(after))
    {
    }

    void Undo(Scene& scene) const override { scene.ReplaceObjects(m_before); }
    void Redo(Scene& scene) const override { scene.ReplaceObjects(m_after); }

private:
    SceneSnapshot m_before;
    SceneSnapshot m_after;
};

bool SameScene(const SceneSnapshot& left, const SceneSnapshot& right)
{
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        const SceneObject& a = left[i];
        const SceneObject& b = right[i];
        const Transform& ta = a.transform;
        const Transform& tb = b.transform;
        if (a.id != b.id || a.type != b.type || a.name != b.name ||
            ta.position.x != tb.position.x || ta.position.y != tb.position.y ||
            ta.position.z != tb.position.z || ta.rotation.x != tb.rotation.x ||
            ta.rotation.y != tb.rotation.y || ta.rotation.z != tb.rotation.z ||
            ta.scale.x != tb.scale.x || ta.scale.y != tb.scale.y || ta.scale.z != tb.scale.z)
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

void EditorHistory::PushSceneSnapshot(SceneSnapshot before, SceneSnapshot after)
{
    if (SameScene(before, after)) return;
    if (m_cursor < m_commands.size())
        m_commands.erase(m_commands.begin() + static_cast<std::ptrdiff_t>(m_cursor), m_commands.end());
    m_commands.push_back(std::make_unique<SnapshotCommand>(std::move(before), std::move(after)));
    if (m_commands.size() > m_capacity)
        m_commands.erase(m_commands.begin());
    m_cursor = m_commands.size();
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
}

bool EditorHistory::Undo(Scene& scene)
{
    if (m_cursor == 0)
        return false;
    m_commands[--m_cursor]->Undo(scene);
    return true;
}

bool EditorHistory::Redo(Scene& scene)
{
    if (m_cursor >= m_commands.size())
        return false;
    m_commands[m_cursor++]->Redo(scene);
    return true;
}

} // namespace eg::editor
