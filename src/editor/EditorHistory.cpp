#include <eg/editor/EditorHistory.hpp>

#include <algorithm>
#include <utility>

namespace eg::editor {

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
