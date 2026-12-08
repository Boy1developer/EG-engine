#include <eg/editor/EditorHistory.hpp>

namespace eg::editor {

void EditorHistory::Reset(const Scene& scene)
{
    m_states.clear();
    m_states.push_back(scene.Objects());
    m_cursor = 0;
}

bool EditorHistory::Commit(const Scene& scene)
{
    if (m_states.empty()) {
        Reset(scene);
        return false;
    }
    if (m_states[m_cursor] == scene.Objects())
        return false;

    m_states.resize(m_cursor + 1);
    m_states.push_back(scene.Objects());
    if (m_states.size() > m_capacity + 1)
        m_states.pop_front();
    m_cursor = m_states.size() - 1;
    return true;
}

bool EditorHistory::Undo(Scene& scene)
{
    Commit(scene); // Do not lose an edit that has not been recorded yet.
    if (m_cursor == 0)
        return false;
    scene.SetObjects(m_states[--m_cursor]);
    return true;
}

bool EditorHistory::Redo(Scene& scene)
{
    Commit(scene); // A new edit discards the redo branch.
    if (m_cursor + 1 >= m_states.size())
        return false;
    scene.SetObjects(m_states[++m_cursor]);
    return true;
}

} // namespace eg::editor
