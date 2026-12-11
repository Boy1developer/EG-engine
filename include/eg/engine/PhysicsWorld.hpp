#pragma once

#include <eg/engine/Scene.hpp>

#include <functional>
#include <memory>

namespace eg {

// Jolt simulation of a runtime scene. Create it when Play starts, destroy it on Stop.
class PhysicsWorld {
public:
    // Supplies local-space bounds for Model objects; return false when unknown.
    using BoundsProvider = std::function<bool(const SceneObject&, Vec3&, Vec3&)>;

    explicit PhysicsWorld(const Scene& scene, const BoundsProvider& modelBounds = {});
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    // One fixed step; writes dynamic body transforms back into the scene.
    void Step(Scene& scene, float stepSeconds);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace eg
