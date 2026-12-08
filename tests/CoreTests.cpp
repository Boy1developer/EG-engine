#include <eg/editor/EditorHistory.hpp>
#ifndef EG_NO_LEGACY_PHYSICS
#include <eg/engine/PhysicsWorld.hpp>
#endif
#include <eg/engine/SceneSerializer.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

namespace {
int failures = 0;
}

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition); \
            ++failures; \
        } \
    } while (false)

int main()
{
    using eg::ObjectType;

    eg::Scene scene;
    eg::editor::EditorHistory history;
    history.Reset(scene);
    CHECK(!history.Undo(scene));

    const auto cube = scene.AddObject(ObjectType::Cube).id;
    history.Commit(scene);
    const auto capsule = scene.AddObject(ObjectType::Capsule).id;
    history.Commit(scene);
    scene.FindObject(cube)->name = "Floor";
    scene.FindObject(cube)->transform.scale.x = 10.0F;
    history.Commit(scene);
    scene.RemoveObject(capsule);
    history.Commit(scene);

    CHECK(history.Undo(scene) && scene.FindObject(capsule) != nullptr);
    CHECK(history.Undo(scene) && scene.FindObject(cube)->name == "Cube 1");
    CHECK(history.Undo(scene) && scene.Objects().size() == 1);
    CHECK(history.Redo(scene) && scene.Objects().size() == 2);
    CHECK(history.Undo(scene));
    const auto replacement = scene.AddObject(ObjectType::Cube).id;
    CHECK(replacement != capsule);   // IDs are never reused.
    CHECK(!history.Redo(scene));     // A new edit drops the redo branch.

    const auto path = std::filesystem::temp_directory_path() /
        std::filesystem::path(std::u8string(u8"eg_test_\u0645\u0634\u0647\u062f.egscene"));
    std::string error;
    scene.FindObject(cube)->transform.rotation = {10.5F, -20.25F, 179.0F};
    CHECK(eg::SaveScene(scene, path, error));
    CHECK(eg::SaveScene(scene, path, error)); // Overwriting works.
    eg::Scene loaded;
    CHECK(eg::LoadScene(loaded, path, error));
    CHECK(loaded.Objects() == scene.Objects());
    CHECK(loaded.NextId() == scene.NextId());
    CHECK(loaded.CubeCount() == scene.CubeCount());

    // A failed save keeps the previous file.
    eg::Scene broken = scene;
    broken.FindObject(cube)->transform.position.x = std::numeric_limits<float>::quiet_NaN();
    CHECK(!eg::SaveScene(broken, path, error));
    CHECK(eg::LoadScene(loaded, path, error) && loaded.Objects() == scene.Objects());

    // Bad files are rejected and leave the scene untouched.
    const char* badFiles[] = {
        "not json",
        "{}",
        R"({"version":99,"nextId":1,"cubeCount":0,"capsuleCount":0,"objects":[]})",
        R"({"version":1,"nextId":1,"cubeCount":0,"capsuleCount":0,"objects":{}})",
        R"({"version":1,"nextId":2,"cubeCount":1,"capsuleCount":0,"objects":[{"id":1,"type":"cube","name":"a","position":[1e999,0,0],"rotation":[0,0,0],"scale":[1,1,1]}]})",
    };
    for (const char* content : badFiles) {
        std::ofstream(path, std::ios::trunc) << content;
        const auto before = loaded.Objects();
        CHECK(!eg::LoadScene(loaded, path, error));
        CHECK(loaded.Objects() == before);
    }
    // Physics settings survive a round trip, and version 1 files load without collision.
    eg::Scene bodies;
    eg::SceneObject& heavy = bodies.AddObject(ObjectType::Cube);
    heavy.physics = {eg::BodyType::Dynamic, 12.5F, 0.25F, 0.75F};
    CHECK(eg::SaveScene(bodies, path, error));
    CHECK(eg::LoadScene(loaded, path, error) && loaded.Objects() == bodies.Objects());
    std::ofstream(path, std::ios::trunc) <<
        R"({"version":1,"nextId":2,"cubeCount":1,"capsuleCount":0,"objects":[{"id":1,"type":"cube","name":"a","position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]}]})";
    CHECK(eg::LoadScene(loaded, path, error));
    CHECK(loaded.Objects()[0].physics.body == eg::BodyType::None);
    std::filesystem::remove(path);

#ifndef EG_NO_LEGACY_PHYSICS
    // Dynamic bodies fall and come to rest on a static ground; others stay put.
    eg::Scene world;
    const auto ground = world.AddObject(ObjectType::Cube).id;
    world.FindObject(ground)->transform.position.y = -0.5F;
    world.FindObject(ground)->transform.scale = {20.0F, 1.0F, 20.0F};
    const auto box = world.AddObject(ObjectType::Cube).id;
    world.FindObject(box)->transform.position = {-3.0F, 3.0F, 0.0F};
    world.FindObject(box)->physics.body = eg::BodyType::Dynamic;
    const auto pill = world.AddObject(ObjectType::Capsule).id;
    world.FindObject(pill)->transform.position = {3.0F, 4.0F, 0.0F};
    world.FindObject(pill)->physics.body = eg::BodyType::Dynamic;
    const auto ghost = world.AddObject(ObjectType::Cube).id;
    world.FindObject(ghost)->transform.position = {0.0F, 5.0F, 0.0F};
    world.FindObject(ghost)->physics.body = eg::BodyType::None;
    const auto floor = world.FindObject(ground)->transform;
    {
        eg::PhysicsWorld physics(world);
        for (int step = 0; step < 240; ++step)
            physics.Advance(world, eg::PhysicsWorld::kFixedStep);
    }
    CHECK(std::abs(world.FindObject(box)->transform.position.y - 0.5F) < 0.05F);
    CHECK(std::abs(world.FindObject(pill)->transform.position.y - 1.0F) < 0.05F);
    CHECK(world.FindObject(ground)->transform == floor);
    CHECK(world.FindObject(ghost)->transform.position.y == 5.0F);

    // Euler angles keep their meaning between the editor and Jolt: a body that has
    // barely moved reports the rotation it started with.
    eg::Scene tilted;
    eg::SceneObject& spinner = tilted.AddObject(ObjectType::Cube);
    spinner.transform.rotation = {30.0F, 40.0F, 50.0F};
    spinner.physics.body = eg::BodyType::Dynamic;
    {
        eg::PhysicsWorld physics(tilted);
        physics.Advance(tilted, eg::PhysicsWorld::kFixedStep);
    }
    const eg::Vec3 angles = tilted.Objects()[0].transform.rotation;
    CHECK(std::abs(angles.x - 30.0F) < 0.01F && std::abs(angles.y - 40.0F) < 0.01F &&
          std::abs(angles.z - 50.0F) < 0.01F);
#endif

    if (failures == 0)
        std::puts("All tests passed");
    return failures == 0 ? 0 : 1;
}
