#pragma once

#include <eg/engine/Scene.hpp>

#include <cstddef>
#include <deque>
#include <vector>

namespace eg::editor {

struct TransformState {
    std::uint64_t objectId = 0;
    Transform transform{};
};

// Snapshot-based undo/redo. Call Commit after an edit has finished; every kind of
// change (create, delete, duplicate, rename, properties, gizmo) is covered the same way.
class EditorHistory {
public:
    explicit EditorHistory(std::size_t capacity = 128) : m_capacity(capacity) {}

    // Forgets all history and starts from the current scene.
    void Reset(const Scene& scene);
    // Records an undo step if the scene differs from the last recorded state.
    bool Commit(const Scene& scene);
    bool Undo(Scene& scene);
    bool Redo(Scene& scene);

private:
    std::deque<std::vector<SceneObject>> m_states;
    std::size_t m_cursor = 0;
    std::size_t m_capacity;
};

} // namespace eg::editor
