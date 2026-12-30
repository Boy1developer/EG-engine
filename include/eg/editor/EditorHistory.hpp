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
    // Rough memory footprint, for the history byte budget.
    virtual std::size_t ApproximateBytes() const = 0;
};

struct TransformState {
    std::uint64_t objectId = 0;
    Transform transform{};
};

// Everything snapshot-based undo restores: the object list, the hemisphere
// lights (directional lights live on their objects already) and the event
// sheet.
struct SceneSnapshot {
    std::vector<SceneObject> objects;
    std::vector<HemisphereLight> hemisphereLights;
    EventSheet eventSheet;
};

class TransformCommand final : public EditorCommand {
public:
    TransformCommand(std::vector<TransformState> before, std::vector<TransformState> after);
    void Undo(Scene& scene) const override;
    void Redo(Scene& scene) const override;
    std::size_t ApproximateBytes() const override;

private:
    static void Apply(Scene& scene, const std::vector<TransformState>& states);
    std::vector<TransformState> m_before;
    std::vector<TransformState> m_after;
};

// Restores a whole event sheet (sheets are small, so storing both states is
// simpler and safer than per-row commands).
class EventSheetEditCommand final : public EditorCommand {
public:
    EventSheetEditCommand(EventSheet before, EventSheet after);
    void Undo(Scene& scene) const override;
    void Redo(Scene& scene) const override;
    std::size_t ApproximateBytes() const override;

private:
    static void Apply(Scene& scene, const EventSheet& sheet);
    EventSheet m_before;
    EventSheet m_after;
};

class EditorHistory {
public:
    explicit EditorHistory(std::size_t capacity = 128,
                           std::size_t maxBytes = 256 * 1024 * 1024)
        : m_capacity(capacity), m_maxBytes(maxBytes)
    {
    }
    void Push(std::vector<TransformState> before, std::vector<TransformState> after);
    void PushObjectEdit(SceneObject before, SceneObject after);
    void PushSceneSnapshot(SceneSnapshot before, SceneSnapshot after);
    void PushEventSheetEdit(EventSheet before, EventSheet after);
    void Clear();
    bool Undo(Scene& scene);
    bool Redo(Scene& scene);
    // Cheap state identifiers for caches that must notice history changes.
    std::size_t Cursor() const { return m_cursor; }
    std::size_t Size() const { return m_commands.size(); }
    std::uint64_t Generation() const { return m_generation; }

private:
    // Drops oldest commands until both the entry count and the byte budget
    // fit, but always keeps the newest command.
    void EvictOverBudget();

    std::vector<std::unique_ptr<EditorCommand>> m_commands;
    std::size_t m_cursor = 0;
    std::size_t m_capacity;
    std::size_t m_maxBytes;
    std::uint64_t m_generation = 0;
};

} // namespace eg::editor
