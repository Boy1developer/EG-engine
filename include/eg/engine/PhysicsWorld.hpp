#pragma once

#include <eg/engine/Scene.hpp>

#include <memory>

namespace eg {

// A running Jolt simulation of a scene. Bodies are created from the scene once, in the
// constructor; Advance moves the dynamic ones and writes their transforms back.
class PhysicsWorld {
public:
    static constexpr float kFixedStep = 1.0F / 60.0F;

    explicit PhysicsWorld(const Scene& scene);
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    // Runs as many fixed steps as `deltaTime` seconds require (at most 6 per call).
    void Advance(Scene& scene, float deltaTime);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace eg
