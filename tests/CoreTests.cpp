#include <eg/editor/EditorHistory.hpp>
#include <eg/engine/SceneSerializer.hpp>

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
    std::filesystem::remove(path);

    if (failures == 0)
        std::puts("All tests passed");
    return failures == 0 ? 0 : 1;
}
