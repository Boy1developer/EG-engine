#pragma once

#include <eg/engine/Scene.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace eg::editor {

class EditorCommand {
public:
    virtual ~EditorCommand() = default;
    virtual void Undo(Scene& scene) const = 0;
    virtual void Redo(Scene& scene) const = 0;
};

struct TransformState {
    std::uint64_t objectId = 0;
    Transform transform{};
};

// Everything snapshot-based undo restores: the object list plus the
// hemisphere lights (directional lights live on their objects already).
struct SceneSnapshot {
    std::vector<SceneObject> objects;
    std::vector<HemisphereLight> hemisphereLights;
};

class TransformCommand final : public EditorCommand {
public:
    TransformCommand(std::vector<TransformState> before, std::vector<TransformState> after);
    void Undo(Scene& scene) const override;
    void Redo(Scene& scene) const override;

private:
    static void Apply(Scene& scene, const std::vector<TransformState>& states);
    std::vector<TransformState> m_before;
    std::vector<TransformState> m_after;
};

class EditorHistory {
public:
    explicit EditorHistory(std::size_t capacity = 128) : m_capacity(capacity) {}
    void Push(std::vector<TransformState> before, std::vector<TransformState> after);
    void PushObjectEdit(SceneObject before, SceneObject after);
    void PushSceneSnapshot(SceneSnapshot before, SceneSnapshot after);
    void Clear();
    bool Undo(Scene& scene);
    bool Redo(Scene& scene);

private:
    std::vector<std::unique_ptr<EditorCommand>> m_commands;
    std::size_t m_cursor = 0;
    std::size_t m_capacity;
};

} // namespace eg::editor
