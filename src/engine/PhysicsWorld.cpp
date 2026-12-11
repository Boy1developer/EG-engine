#include <eg/engine/PhysicsWorld.hpp>
#include <eg/engine/MeshGeometry.hpp>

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
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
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
constexpr float kMinimumHalfExtent = 0.01F;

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

float HalfExtent(const float size)
{
    return (std::max)(std::abs(size) * 0.5F, kMinimumHalfExtent);
}

JPH::ShapeRefC MakeBox(const float x, const float y, const float z)
{
    const JPH::Vec3 half(x, y, z);
    return new JPH::BoxShape(half, (std::min)(0.05F, half.ReduceMin() * 0.5F));
}

// Sizes match the renderer's unit meshes. Round shapes cannot be scaled unevenly,
// so they use the largest radial scale.
JPH::ShapeRefC MakeShape(const SceneObject& object, const PhysicsWorld::BoundsProvider& modelBounds)
{
    const Vec3& scale = object.transform.scale;
    const float radial = (std::max)(HalfExtent(scale.x), HalfExtent(scale.z));
    switch (object.type) {
    case ObjectType::Sphere:
        return new JPH::SphereShape((std::max)(radial, HalfExtent(scale.y)));
    case ObjectType::Capsule: {
        const float halfCylinder = std::abs(scale.y) - radial;
        if (halfCylinder < kMinimumHalfExtent)
            return new JPH::SphereShape(radial);
        return new JPH::CapsuleShape(halfCylinder, radial);
    }
    case ObjectType::Cylinder: {
        const float halfHeight = HalfExtent(scale.y);
        return new JPH::CylinderShape(halfHeight, radial,
                                      (std::min)(0.05F, (std::min)(halfHeight, radial) * 0.5F));
    }
    case ObjectType::Plane:
        return MakeBox(HalfExtent(scale.x), kMinimumHalfExtent, HalfExtent(scale.z));
    case ObjectType::Cone:
    case ObjectType::Torus:
    case ObjectType::Pyramid:
        return MakeBox(HalfExtent(scale.x * object.shape.dimensions.x),
                       HalfExtent(scale.y * object.shape.dimensions.y),
                       HalfExtent(scale.z * object.shape.dimensions.z));
    case ObjectType::Mesh: {
        Vec3 low{};
        Vec3 high{};
        if (MeshLocalBounds(object.mesh, low, high)) {
            const JPH::ShapeRefC box = MakeBox(HalfExtent((high.x - low.x) * scale.x),
                                               HalfExtent((high.y - low.y) * scale.y),
                                               HalfExtent((high.z - low.z) * scale.z));
            const JPH::Vec3 centre((low.x + high.x) * 0.5F * scale.x,
                                   (low.y + high.y) * 0.5F * scale.y,
                                   (low.z + high.z) * 0.5F * scale.z);
            return new JPH::RotatedTranslatedShape(
                centre, JPH::Quat::sIdentity(), box.GetPtr());
        }
        break;
    }
    case ObjectType::Model: {
        Vec3 low{};
        Vec3 high{};
        if (modelBounds && modelBounds(object, low, high)) {
            // Box around the model; its centre may not be at the object's origin.
            const JPH::ShapeRefC box = MakeBox(HalfExtent((high.x - low.x) * scale.x),
                                               HalfExtent((high.y - low.y) * scale.y),
                                               HalfExtent((high.z - low.z) * scale.z));
            const JPH::Vec3 centre((low.x + high.x) * 0.5F * scale.x,
                                   (low.y + high.y) * 0.5F * scale.y,
                                   (low.z + high.z) * 0.5F * scale.z);
            return new JPH::RotatedTranslatedShape(
                centre, JPH::Quat::sIdentity(), box.GetPtr());
        }
        break;
    }
    default:
        break;
    }
    return MakeBox(HalfExtent(scale.x), HalfExtent(scale.y), HalfExtent(scale.z));
}

// The editor uses XMMatrixRotationRollPitchYaw: Z first, then X, then Y.
JPH::Quat ToQuat(const Vec3& degrees)
{
    return JPH::Quat::sRotation(JPH::Vec3::sAxisY(), degrees.y * kDegreesToRadians) *
        JPH::Quat::sRotation(JPH::Vec3::sAxisX(), degrees.x * kDegreesToRadians) *
        JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), degrees.z * kDegreesToRadians);
}

Vec3 ToEuler(const JPH::Quat& rotation)
{
    const JPH::Mat44 m = JPH::Mat44::sRotation(rotation.Normalized());
    const float sinX = std::clamp(-m(1, 2), -1.0F, 1.0F);
    const float x = std::asin(sinX);
    float y = 0.0F;
    float z = 0.0F;
    if (std::abs(sinX) < 0.9999F) {
        y = std::atan2(m(0, 2), m(2, 2));
        z = std::atan2(m(1, 0), m(1, 1));
    } else {
        y = std::atan2(-m(2, 0), m(0, 0));
    }
    return {x / kDegreesToRadians, y / kDegreesToRadians, z / kDegreesToRadians};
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
    std::vector<Link> movingBodies; // Dynamic and kinematic.
};

PhysicsWorld::PhysicsWorld(const Scene& scene, const BoundsProvider& modelBounds)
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

    const auto capacity = static_cast<JPH::uint>(
        (std::max)(std::size_t{1024}, scene.Objects().size()));
    world.system.Init(capacity, 0, capacity * 4, capacity * 4, world.broadPhaseLayers,
                      *world.broadPhaseFilter, world.layerPairs);

    JPH::BodyInterface& bodies = world.system.GetBodyInterface();
    for (const SceneObject& object : scene.Objects()) {
        if (object.physics.body == BodyType::None)
            continue;
        const bool dynamic = object.physics.body == BodyType::Dynamic;
        const bool kinematic = object.physics.body == BodyType::Kinematic;
        const bool moving = dynamic || kinematic;
        const Vec3& position = object.transform.position;
        JPH::BodyCreationSettings settings(
            MakeShape(object, modelBounds).GetPtr(),
            JPH::RVec3(position.x, position.y, position.z),
            ToQuat(object.transform.rotation),
            dynamic ? JPH::EMotionType::Dynamic
                    : kinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Static,
            moving ? kMovingLayer : kStaticLayer);
        settings.mFriction = (std::max)(object.physics.friction, 0.0F);
        settings.mRestitution = std::clamp(object.physics.restitution, 0.0F, 1.0F);
        if (dynamic) {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = (std::max)(object.physics.mass, 0.001F);
        }
        if (moving) {
            const Vec3& linear = object.physics.linearVelocity;
            const Vec3& angular = object.physics.angularVelocity;
            settings.mLinearVelocity = JPH::Vec3(linear.x, linear.y, linear.z);
            settings.mAngularVelocity =
                JPH::Vec3(angular.x, angular.y, angular.z) * kDegreesToRadians;
        }
        if (dynamic) {
            settings.mGravityFactor = object.physics.gravityScale;
            settings.mLinearDamping = (std::max)(object.physics.linearDamping, 0.0F);
            settings.mAngularDamping = (std::max)(object.physics.angularDamping, 0.0F);
        }
        if (kinematic)
            settings.mAllowSleeping = false;
        const JPH::BodyID body = bodies.CreateAndAddBody(
            settings, moving ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
        if (moving && !body.IsInvalid())
            world.movingBodies.push_back({object.id, body});
    }
    world.system.OptimizeBroadPhase();
}

PhysicsWorld::~PhysicsWorld() = default; // The system owns and frees its bodies.

void PhysicsWorld::Step(Scene& scene, const float stepSeconds)
{
    Impl& world = *m_impl;
    world.system.Update(stepSeconds, 1, &world.allocator, &world.jobs);

    const JPH::BodyInterface& bodies = world.system.GetBodyInterface();
    for (const Impl::Link& link : world.movingBodies) {
        SceneObject* object = scene.FindObject(link.objectId);
        if (object == nullptr)
            continue;
        JPH::RVec3 position;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(link.body, position, rotation);
        object->transform.position = {static_cast<float>(position.GetX()),
                                      static_cast<float>(position.GetY()),
                                      static_cast<float>(position.GetZ())};
        object->transform.rotation = ToEuler(rotation);
    }
}

} // namespace eg
