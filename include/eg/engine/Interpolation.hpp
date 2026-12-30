#pragma once

#include <eg/engine/AngleMath.hpp>
#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/Scene.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace eg {

// Interpolates between the transforms before and after a fixed tick for
// rendering: positions and scales lerp, rotations take the shortest arc per
// axis (degrees). A position jump over 5 units is a teleport and snaps to
// the current transform instead of sweeping across the scene.
inline Transform InterpolateTransform(const Transform& previous, const Transform& current,
                                      const float alpha)
{
    const float t = SafeClamp(alpha, 0.0F, 1.0F);
    const float dx = current.position.x - previous.position.x;
    const float dy = current.position.y - previous.position.y;
    const float dz = current.position.z - previous.position.z;
    if (dx * dx + dy * dy + dz * dz > 25.0F)
        return current;
    const auto lerp = [t](const float from, const float to) {
        return from + (to - from) * t;
    };
    const auto angle = [t](const float from, const float to) {
        return from + ShortestAngleDelta(from, to) * t;
    };
    Transform result;
    result.position = {lerp(previous.position.x, current.position.x),
                       lerp(previous.position.y, current.position.y),
                       lerp(previous.position.z, current.position.z)};
    result.rotation = {angle(previous.rotation.x, current.rotation.x),
                       angle(previous.rotation.y, current.rotation.y),
                       angle(previous.rotation.z, current.rotation.z)};
    result.scale = {lerp(previous.scale.x, current.scale.x),
                    lerp(previous.scale.y, current.scale.y),
                    lerp(previous.scale.z, current.scale.z)};
    return result;
}

// Remembers the pre-tick transform of every object in a scene so the
// renderer can draw between two fixed ticks (smoother motion above the
// 60 Hz tick rate) without the simulation ever seeing interpolated values:
// Capture before each tick, Apply only around rendering, Restore right
// after. Objects created after the capture keep their real transform, and
// runtimeDead objects are never touched. Entries live in reused vectors
// (sorted by id for binary search), so nothing allocates once warm.
class TransformInterpolator {
public:
    void Capture(const Scene& scene)
    {
        m_scene = &scene;
        m_previous.clear();
        m_original.clear();
        m_previous.reserve(scene.Objects().size());
        for (const SceneObject& object : scene.Objects())
            m_previous.push_back(Entry{object.id, object.transform});
        SortById(m_previous);
    }

    // Overwrites transforms with their interpolated values, stashing the
    // real ones for Restore. No-op for a different scene than captured.
    void Apply(Scene& scene, const float alpha)
    {
        if (&scene != m_scene)
            return;
        m_original.clear();
        m_original.reserve(scene.Objects().size());
        for (SceneObject& object : scene.Objects()) {
            if (object.runtimeDead)
                continue;
            const Entry* previous = Find(m_previous, object.id);
            if (previous == nullptr)
                continue; // Created after the capture: keep the real transform.
            m_original.push_back(Entry{object.id, object.transform});
            object.transform =
                InterpolateTransform(previous->transform, object.transform, alpha);
        }
        SortById(m_original);
    }

    // Puts back the exact transforms Apply overwrote.
    void Restore(Scene& scene)
    {
        if (&scene != m_scene)
            return;
        for (SceneObject& object : scene.Objects()) {
            if (object.runtimeDead)
                continue;
            const Entry* original = Find(m_original, object.id);
            if (original == nullptr)
                continue;
            object.transform = original->transform;
        }
        m_original.clear();
    }

    void Clear()
    {
        m_scene = nullptr;
        m_previous.clear();
        m_original.clear();
    }

private:
    struct Entry {
        std::uint64_t id = 0;
        Transform transform{};
    };

    static void SortById(std::vector<Entry>& entries)
    {
        std::sort(entries.begin(), entries.end(),
                  [](const Entry& a, const Entry& b) { return a.id < b.id; });
    }

    static const Entry* Find(const std::vector<Entry>& entries, const std::uint64_t id)
    {
        const auto it = std::lower_bound(
            entries.begin(), entries.end(), id,
            [](const Entry& entry, const std::uint64_t value) { return entry.id < value; });
        return (it != entries.end() && it->id == id) ? &*it : nullptr;
    }

    const Scene* m_scene = nullptr;
    std::vector<Entry> m_previous;
    std::vector<Entry> m_original;
};

} // namespace eg
