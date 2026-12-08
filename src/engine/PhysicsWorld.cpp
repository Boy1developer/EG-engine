#include <eg/engine/PhysicsWorld.hpp>

// Jolt.h must come before the other Jolt headers.
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace eg {
namespace {

constexpr JPH::ObjectLayer kStaticLayer = 0;
constexpr JPH::ObjectLayer kMovingLayer = 1;
constexpr unsigned kLayerCount = 2;
constexpr float kDegreesToRadians = 3.14159265358979323846F / 180.0F;

// Jolt's process-wide setup, done once before the first world.
struct JoltRuntime {
    JoltRuntime()
    {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }
    ~JoltRuntime()
    {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
};

// Collider sizes match the rendered meshes: a unit cube, and a capsule of radius 0.5
// and total height 2.
JPH::ShapeRefC MakeShape(const SceneObject& object)
{
    const Vec3& scale = object.transform.scale;
    const auto half = [](const float value) { return (std::max)(std::abs(value) * 0.5F, 0.001F); };
    if (object.type == ObjectType::Cube) {
        const JPH::Vec3 extent(half(scale.x), half(scale.y), half(scale.z));
        return new JPH::BoxShape(extent, (std::min)(0.05F, extent.ReduceMin()));
    }
    const float radius = (std::max)(half(scale.x), half(scale.z));
    const float halfCylinder = std::abs(scale.y) - radius;
    if (halfCylinder < 0.001F)
        return new JPH::SphereShape(radius);
    return new JPH::CapsuleShape(halfCylinder, radius);
}

} // namespace

struct PhysicsWorld::Impl {
    JPH::BroadPhaseLayerInterfaceTable broadPhaseLayers{kLayerCount, kLayerCount};
    JPH::ObjectLayerPairFilterTable layerPairs{kLayerCount};
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> broadPhaseFilter;
    JPH::TempAllocatorMalloc allocator;
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    JPH::PhysicsSystem system;

    struct Link {
        std::uint64_t objectId;
        JPH::BodyID body;
    };
    std::vector<Link> dynamicBodies;
    float accumulator = 0.0F;
};

PhysicsWorld::PhysicsWorld(const Scene& scene)
{
    static JoltRuntime runtime;
    m_impl = std::make_unique<Impl>();
    Impl& world = *m_impl;

    world.broadPhaseLayers.MapObjectToBroadPhaseLayer(kStaticLayer, JPH::BroadPhaseLayer(0));
    world.broadPhaseLayers.MapObjectToBroadPhaseLayer(kMovingLayer, JPH::BroadPhaseLayer(1));
    world.layerPairs.EnableCollision(kMovingLayer, kStaticLayer);
    world.layerPairs.EnableCollision(kMovingLayer, kMovingLayer);
    world.broadPhaseFilter = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(
        world.broadPhaseLayers, kLayerCount, world.layerPairs, kLayerCount);

    const auto capacity = static_cast<JPH::uint>((std::max<std::size_t>)(1024, scene.Objects().size()));
    world.system.Init(capacity, 0, capacity * 4, capacity * 4, world.broadPhaseLayers,
                      *world.broadPhaseFilter, world.layerPairs);

    JPH::BodyInterface& bodies = world.system.GetBodyInterface();
    for (const SceneObject& object : scene.Objects()) {
        if (object.physics.body == BodyType::None)
            continue;
        const bool dynamic = object.physics.body == BodyType::Dynamic;
        const Transform& transform = object.transform;
        JPH::BodyCreationSettings settings(
            MakeShape(object),
            JPH::RVec3(transform.position.x, transform.position.y, transform.position.z),
            JPH::Quat::sEulerAngles(JPH::Vec3(transform.rotation.x, transform.rotation.y,
                                              transform.rotation.z) * kDegreesToRadians),
            dynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Static,
            dynamic ? kMovingLayer : kStaticLayer);
        settings.mFriction = (std::max)(object.physics.friction, 0.0F);
        settings.mRestitution = std::clamp(object.physics.restitution, 0.0F, 1.0F);
        if (dynamic) {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = (std::max)(object.physics.mass, 0.001F);
        }
        const JPH::BodyID body = bodies.CreateAndAddBody(
            settings, dynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
        if (dynamic && !body.IsInvalid())
            world.dynamicBodies.push_back({object.id, body});
    }
    world.system.OptimizeBroadPhase();
}

PhysicsWorld::~PhysicsWorld() = default; // The system owns and frees its bodies.

void PhysicsWorld::Advance(Scene& scene, const float deltaTime)
{
    Impl& world = *m_impl;
    // Cap the backlog so a stall does not turn into a long burst of steps.
    world.accumulator = (std::min)(world.accumulator + (std::max)(deltaTime, 0.0F), 6.0F * kFixedStep);
    bool stepped = false;
    while (world.accumulator >= kFixedStep) {
        world.system.Update(kFixedStep, 1, &world.allocator, &world.jobs);
        world.accumulator -= kFixedStep;
        stepped = true;
    }
    if (!stepped)
        return;

    const JPH::BodyInterface& bodies = world.system.GetBodyInterface();
    for (const Impl::Link& link : world.dynamicBodies) {
        SceneObject* object = scene.FindObject(link.objectId);
        if (object == nullptr)
            continue;
        JPH::RVec3 position;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(link.body, position, rotation);
        const JPH::Vec3 angles = rotation.GetEulerAngles() / kDegreesToRadians;
        object->transform.position = {static_cast<float>(position.GetX()),
                                      static_cast<float>(position.GetY()),
                                      static_cast<float>(position.GetZ())};
        object->transform.rotation = {angles.GetX(), angles.GetY(), angles.GetZ()};
    }
}

} // namespace eg
