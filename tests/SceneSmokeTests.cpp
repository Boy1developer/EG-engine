#include <eg/editor/EditorHistory.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/render/IRenderer.hpp>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <type_traits>

static_assert(std::is_abstract_v<eg::render::IRenderer>);

namespace {

void Check(const bool condition, const std::string_view message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool NearlyEqual(const float left, const float right)
{
    return std::abs(left - right) <= 1.0e-5F;
}

} // namespace

int main()
{
    eg::Scene scene;
    Check(scene.Objects().empty(), "new scenes start empty");

    const std::uint64_t firstId = scene.AddObject(eg::ObjectType::Cube).id;
    const eg::SceneObject* first = scene.FindObject(firstId);
    Check(first != nullptr, "newly created object can be found by ID");
    Check(first->name == "Cube 1", "cube receives its first default name");
    Check(first->transform.position.x == 0.0F && first->transform.position.y == 0.0F &&
              first->transform.position.z == 0.0F,
          "new object position defaults to the origin");
    Check(first->transform.scale.x == 1.0F && first->transform.scale.y == 1.0F &&
              first->transform.scale.z == 1.0F,
          "new object scale defaults to unit scale");

    const std::uint64_t secondId = scene.AddObject(eg::ObjectType::Capsule).id;
    Check(secondId != firstId, "scene object IDs are unique");
    Check(scene.FindObject(firstId) != nullptr, "adding an object preserves earlier IDs");
    Check(scene.FindObject(secondId)->name == "Capsule 1", "capsule receives its first default name");

    eg::SceneObject* second = scene.FindObject(secondId);
    second->transform.position = {1.25F, -2.5F, 3.75F};
    second->transform.rotation = {0.1F, 0.2F, 0.3F};
    second->transform.scale = {2.0F, 0.5F, 4.0F};
    Check(NearlyEqual(scene.FindObject(secondId)->transform.position.y, -2.5F),
          "transform position values are retained");
    Check(NearlyEqual(scene.FindObject(secondId)->transform.rotation.z, 0.3F),
          "transform rotation values are retained");
    Check(NearlyEqual(scene.FindObject(secondId)->transform.scale.x, 2.0F),
          "transform scale values are retained");

    Check(scene.RemoveObject(firstId), "existing object can be removed");
    Check(scene.FindObject(firstId) == nullptr, "removed ID no longer resolves");
    Check(scene.FindObject(secondId) != nullptr, "removing one object preserves other IDs");
    const std::uint64_t thirdId = scene.AddObject(eg::ObjectType::Cube).id;
    Check(thirdId > secondId, "IDs remain monotonic after removal");
    Check(!scene.RemoveObject(firstId), "removing a missing ID reports failure");

    eg::editor::EditorHistory history;
    eg::SceneObject* historyObject = scene.FindObject(secondId);
    const eg::Transform before = historyObject->transform;
    eg::Transform after = before;
    after.position = {9.0F, 8.0F, 7.0F};
    historyObject->transform = after;
    history.Push({{secondId, before}}, {{secondId, after}});
    Check(history.Undo(scene), "transform history undoes a recorded edit");
    Check(NearlyEqual(scene.FindObject(secondId)->transform.position.x, before.position.x),
          "undo restores the original transform");
    Check(history.Redo(scene), "transform history redoes an undone edit");
    Check(NearlyEqual(scene.FindObject(secondId)->transform.position.x, after.position.x),
          "redo restores the edited transform");

    std::cout << "Scene smoke tests passed.\n";
    return EXIT_SUCCESS;
}
