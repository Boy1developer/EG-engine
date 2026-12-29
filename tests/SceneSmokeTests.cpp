#include <eg/editor/EditorHistory.hpp>
#include <eg/editor/EditorCamera.hpp>
#include <eg/editor/EditorInputGuards.hpp>
#include <eg/editor/EventInputMap.hpp>
#include <eg/editor/FrameTimeProfiler.hpp>
#include <eg/editor/RecentScenes.hpp>
#include <eg/editor/SceneTransform.hpp>
#include <eg/editor/SceneViewportRenderer.hpp>
#include <eg/engine/FixedTimestep.hpp>
#include <eg/engine/ObjectMetrics.hpp>
#include <eg/engine/Project.hpp>
#include <eg/engine/ProjectCopy.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/RuntimeSession.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/SceneSerializer.hpp>
#include <eg/engine/assets/ImageData.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>
#include <eg/engine/assets/ModelData.hpp>
#include <eg/render/IRenderer.hpp>

#include <DirectXMath.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <string>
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

void TestFixedTimestep()
{
    eg::FixedTimestep clock(1.0 / 60.0, 4);
    std::size_t updates = 0;
    Check(clock.Advance(1.0 / 30.0, [&updates](double step) {
        Check(std::abs(step - 1.0 / 60.0) < 1.0e-10,
              "fixed timestep supplies a consistent update interval");
        ++updates;
    }) == 2, "fixed timestep executes the expected catch-up updates");
    Check(updates == 2, "fixed timestep invokes its callback once per step");
    Check(clock.Advance(0.5, [&updates](double) { ++updates; }) == 4,
          "fixed timestep caps per-frame catch-up work");
    Check(clock.DroppedSeconds() > 0.0, "fixed timestep accounts for discarded lag");
    Check(clock.InterpolationAlpha() >= 0.0 && clock.InterpolationAlpha() < 1.0,
          "fixed timestep interpolation alpha stays normalized");
    clock.Reset();
    Check(clock.DroppedSeconds() == 0.0 && clock.InterpolationAlpha() == 0.0,
          "fixed timestep reset clears accumulated state");
}

void TestEditorCameraMouseDirection()
{
    eg::editor::EditorCamera camera;
    eg::editor::CameraInput input{};
    input.deltaTime = 1.0F / 60.0F;
    input.viewportHovered = true;
    input.rightPressed = true;
    input.rightDown = true;
    input.mouseDeltaX = 10.0F;
    camera.Update(input);
    Check(camera.Yaw() < 0.0F,
          "editor camera defaults to inverted horizontal mouse look");

    camera.Reset();
    camera.Settings().invertX = false;
    input.rightPressed = true;
    camera.Update(input);
    Check(camera.Yaw() > 0.0F,
          "editor camera horizontal mouse look can be restored to normal direction");

    camera.Reset();
    camera.Settings().invertX = true;
    input.rightPressed = false;
    input.rightDown = false;
    input.alt = true;
    input.leftPressed = true;
    input.leftDown = true;
    camera.Update(input);
    Check(camera.Yaw() < 0.0F,
          "editor orbit camera uses the selected horizontal mouse direction");

    camera.Reset();
    camera.Settings().smoothing = false;
    input = {};
    input.deltaTime = 0.1F;
    input.viewportHovered = true;
    input.rightPressed = true;
    input.rightDown = true;
    input.moveLeft = true;
    camera.Update(input);
    Check(camera.Position().x > 0.0F,
          "A moves the editor camera left on screen when looking down negative Z");

    camera.Reset();
    camera.Settings().smoothing = false;
    input.rightPressed = true;
    input.moveLeft = false;
    input.moveRight = true;
    camera.Update(input);
    Check(camera.Position().x < 0.0F,
          "D moves the editor camera right on screen when looking down negative Z");
}

void TestEditorCameraVelocityTracksRotation()
{
    // Smoothed fly velocity lives in camera space: spinning the view while
    // holding a movement key must redirect travel immediately instead of
    // sliding along the old heading (world-space smoothing lagged ~80 ms
    // behind the view, which read as broken rotation while moving).
    eg::editor::EditorCamera camera;
    eg::editor::CameraInput input{};
    input.deltaTime = 1.0F / 60.0F;
    input.viewportHovered = true;
    input.rightPressed = true;
    input.rightDown = true;
    input.moveForward = true;
    for (int frame = 0; frame < 30; ++frame)
        camera.Update(input);
    const eg::Vec3 beforeTurn = camera.Position();
    Check(beforeTurn.z < -1.0F, "setup: flying forward moved the camera down -Z");

    // One hard yaw turn (invertX defaults true, so a negative delta turns
    // toward +X) with W still held.
    input.rightPressed = false;
    input.mouseDeltaX = -523.0F;
    camera.Update(input);
    const eg::Vec3 afterTurn = camera.Position();
    const float stepX = afterTurn.x - beforeTurn.x;
    const float stepZ = afterTurn.z - beforeTurn.z;
    Check(stepX > 0.0F && stepX > -stepZ,
          "travel follows the new heading immediately after a hard turn");
}

void TestRuntimeSession()
{
    eg::Scene editScene;
    const auto editId = editScene.AddObject(eg::ObjectType::Cube).id;
    eg::RuntimeSession session;
    session.Start(editScene);
    Check(session.State() == eg::RuntimeState::Running, "Play starts a runtime session");
    Check(session.RuntimeScene() != nullptr && session.RuntimeScene()->FindObject(editId) != nullptr,
          "Play creates a separate runtime scene copy");
    std::size_t updates = 0;
    double receivedDelta = 0.0;
    session.Advance(1.0 / 30.0, [&](eg::Scene& runtime, double delta) {
        ++updates;
        receivedDelta = delta;
        runtime.FindObject(editId)->transform.position.x += 1.0F;
    });
    Check(updates == 2 && session.TickCount() == 2, "runtime callback receives fixed updates");
    Check(std::abs(receivedDelta - 1.0 / 60.0) < 1.0e-10,
          "runtime callback receives the fixed delta time");
    Check(session.ElapsedSeconds() > 0.033 && session.ElapsedSeconds() < 0.034,
          "runtime session tracks elapsed simulation time");
    session.Pause();
    Check(session.IsPaused(), "Pause changes runtime state");
    Check(session.Advance(1.0, [&](eg::Scene&, double) { ++updates; }) == 0 && updates == 2,
          "paused sessions do not run updates");
    session.Resume();
    Check(session.State() == eg::RuntimeState::Running, "Resume restarts runtime updates");
    session.Stop();
    Check(session.State() == eg::RuntimeState::Stopped && session.RuntimeScene() == nullptr,
          "Stop discards the runtime copy");
    Check(editScene.FindObject(editId)->transform.position.x == 0.0F,
          "runtime changes never mutate the edit scene");
}

void TestFrameTimeProfiler()
{
    eg::editor::FrameTimeProfiler profiler(4);
    profiler.AddSample(0.010);
    profiler.AddSample(0.020);
    profiler.AddSample(0.030);
    profiler.AddSample(std::numeric_limits<double>::quiet_NaN());
    auto summary = profiler.Summary();
    Check(summary.sampleCount == 3 && std::abs(summary.averageMilliseconds - 20.0) < 1.0e-9,
          "frame profiler computes a rolling average and ignores invalid samples");
    Check(summary.p95Milliseconds == 30.0, "frame profiler reports the 95th percentile");
    profiler.AddSample(0.040);
    profiler.AddSample(0.050);
    summary = profiler.Summary();
    Check(summary.sampleCount == 4 && std::abs(summary.averageMilliseconds - 35.0) < 1.0e-9,
          "frame profiler bounds samples to its configured history window");
}

void TestEditorInputGuards()
{
    using eg::editor::AllowViewportShortcuts;
    Check(AllowViewportShortcuts(true, false, false, false, false),
          "viewport shortcuts work while the viewport is focused");
    Check(!AllowViewportShortcuts(true, true, false, false, false),
          "viewport shortcuts are suppressed during text input");
    Check(!AllowViewportShortcuts(true, false, true, false, false),
          "viewport shortcuts are suppressed while an ImGui item is active");
    Check(!AllowViewportShortcuts(true, false, false, true, false),
          "viewport shortcuts are suppressed during camera flight");
    Check(!AllowViewportShortcuts(true, false, false, false, true),
          "viewport shortcuts are suppressed during gizmo interaction");
    Check(!AllowViewportShortcuts(false, false, false, false, false),
          "viewport shortcuts require the viewport to be hovered");
}

void TestRecentScenes()
{
    const auto root = std::filesystem::temp_directory_path() / "eg_engine_recent_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "config");
    eg::editor::RecentScenes recent;
    const auto storage = root / "config" / "recent-scenes.txt";
    for (std::size_t i = 0; i < 12; ++i) {
        const auto scene = root / ("scene_" + std::to_string(i) + ".egscene");
        std::ofstream(scene) << "{}";
        Check(recent.Record(scene, storage), "existing scene is recorded in recent history");
    }
    Check(recent.Paths().size() == eg::editor::RecentScenes::Capacity,
          "recent history is capped at ten entries");
    Check(recent.Paths().front().find("scene_11.egscene") != std::string::npos,
          "most recently recorded scene appears first");
    Check(std::none_of(recent.Paths().begin(), recent.Paths().end(), [](const std::string& path) {
              return path.find("scene_0.egscene") != std::string::npos;
          }), "oldest scene is removed when recent history reaches capacity");
    eg::editor::RecentScenes loaded;
    Check(loaded.Load(storage) && loaded.Paths() == recent.Paths(),
          "recent scene list persists and reloads from disk");

    // Non-ASCII folder names (Arabic, UTF-8 bytes D9 85 D8 AD D8 B1 D9 83
    // D9 8A) must round-trip as UTF-8. The old ANSI storage called
    // path.string(), which throws for characters outside the system code
    // page and crashed the editor right after a dialog save.
    const auto arabicDir = root / eg::Utf8Path("\xD9\x85\xD8\xAD\xD8\xB1\xD9\x83\xD9\x8A");
    std::filesystem::create_directories(arabicDir);
    const auto arabicScene = arabicDir / "scene.egscene";
    std::ofstream(arabicScene) << "{}";
    eg::editor::RecentScenes arabicRecent;
    Check(arabicRecent.Record(arabicScene, storage),
          "scene in a non-ASCII folder is recorded without throwing");
    Check(!arabicRecent.Paths().empty() &&
              arabicRecent.Paths().front() == eg::PathToUtf8(arabicScene),
          "recent scene path is stored as UTF-8");
    eg::editor::RecentScenes arabicLoaded;
    Check(arabicLoaded.Load(storage) && arabicLoaded.Paths() == arabicRecent.Paths(),
          "non-ASCII recent scene path reloads from disk");
    std::filesystem::remove_all(root);
}

void TestSceneHierarchy()
{
    eg::Scene scene;
    const std::uint64_t parentId = scene.AddObject(eg::ObjectType::Cube).id;
    const std::uint64_t childId = scene.AddObject(eg::ObjectType::Capsule).id;
    const std::uint64_t grandchildId = scene.AddObject(eg::ObjectType::Sphere).id;
    scene.FindObject(childId)->transform.position = {4.0F, 2.0F, -3.0F};
    Check(scene.SetParent(childId, parentId), "scene objects can be reparented");
    Check(scene.SetParent(grandchildId, childId), "nested hierarchy can be created");
    Check(!scene.SetParent(parentId, grandchildId), "reparenting cannot create a cycle");
    Check(!scene.SetParent(childId, 9999), "reparenting rejects a missing parent");
    Check(scene.FindObject(childId)->transform.position.x == 4.0F,
          "organizational reparenting preserves world-space transform values");

    std::vector<eg::SceneObject> cyclic = scene.Objects();
    cyclic[0].parentId = grandchildId;
    eg::Scene unchanged;
    const auto retainedId = unchanged.AddObject(eg::ObjectType::Cube).id;
    Check(!unchanged.ReplaceObjects(cyclic), "scene replacement rejects cyclic hierarchies");
    Check(unchanged.FindObject(retainedId) != nullptr,
          "invalid hierarchy replacement leaves the old scene intact");
    Check(scene.RemoveObject(childId), "parent object can be removed");
    Check(scene.FindObject(grandchildId)->parentId == 0,
          "removing an object safely promotes its direct children to the root");
}

void TestObjectTypeNames()
{
    using eg::ObjectType;
    Check(eg::ObjectTypeName(ObjectType::Cube) == "cube" &&
          eg::ObjectTypeFromString("cube") == ObjectType::Cube,
          "object type helpers round-trip the Cube name");
    Check(eg::ObjectTypeName(ObjectType::Cylinder) == "cylinder" &&
          eg::ObjectTypeFromString("cylinder") == ObjectType::Cylinder,
          "object type helpers round-trip the Cylinder name");
    Check(eg::ObjectTypeName(ObjectType::Model) == "model" &&
          eg::ObjectTypeFromString("model") == ObjectType::Model,
          "object type helpers round-trip the Model name");
    Check(!eg::ObjectTypeFromString("not-a-shape") &&
          eg::ObjectTypeName(ObjectType::Count).empty(),
          "object type helpers reject unknown serialized values");

    eg::Scene scene;
    Check(scene.AddObject(ObjectType::Cube).name == "Cube 1" &&
          scene.AddObject(ObjectType::Cube).name == "Cube 2" &&
          scene.AddObject(ObjectType::Capsule).name == "Capsule 1" &&
          scene.AddObject(ObjectType::Model).name == "Model 1",
          "central object type indexing preserves per-type default name counters");
}

void TestSceneDuplicate()
{
    eg::Scene scene;
    const std::uint64_t templateId = scene.FindOrCreateTemplate(eg::ObjectType::Cube);
    const std::uint64_t instanceId = scene.Instantiate(templateId);
    eg::SceneObject* sourcePointer = scene.FindObject(instanceId);
    Check(sourcePointer != nullptr, "duplicate fixture instantiates a library template");
    eg::SceneObject& source = *sourcePointer;
    const std::uint64_t sourceId = source.id;
    source.parentId = 77;
    source.transform.position = {2.0F, 3.0F, 4.0F};
    source.transform.rotation = {10.0F, 20.0F, 30.0F};
    source.transform.scale = {2.0F, 0.5F, 3.0F};
    source.material.baseColor = {0.2F, 0.4F, 0.8F};
    source.material.roughness = 0.25F;
    const eg::SceneObject original = source;
    Check(scene.DuplicateObject(9999) == 0, "duplicate rejects a missing source object");
    const std::uint64_t duplicateId = scene.DuplicateObject(sourceId);
    const eg::SceneObject* copy = scene.FindObject(duplicateId);
    Check(copy != nullptr && duplicateId != sourceId, "duplicate creates a distinct scene object");
    Check(copy->type == original.type && copy->parentId == original.parentId &&
          copy->transform.rotation.x == original.transform.rotation.x &&
          copy->transform.scale.z == original.transform.scale.z,
          "duplicate preserves type, hierarchy, rotation and scale");
    Check(copy->material.baseColor.x == original.material.baseColor.x &&
          copy->material.baseColor.z == original.material.baseColor.z &&
          copy->material.roughness == original.material.roughness,
          "duplicate preserves all material values");
    Check(copy->templateId == templateId && copy->templateId == original.templateId,
          "duplicate preserves the source object's library template link");
    Check(copy->name == "Cube 1 Copy" && copy->transform.position.x == 3.0F,
          "duplicate receives a unique logical name and a one-unit offset");
}

void TestObjectTemplates()
{
    eg::Scene scene;
    const std::uint64_t cubeTemplate = scene.FindOrCreateTemplate(eg::ObjectType::Cube);
    const std::uint64_t sameCubeTemplate = scene.FindOrCreateTemplate(eg::ObjectType::Cube);
    const std::uint64_t capsuleTemplate = scene.FindOrCreateTemplate(eg::ObjectType::Capsule);
    Check(cubeTemplate != 0 && cubeTemplate == sameCubeTemplate &&
          capsuleTemplate != cubeTemplate && scene.Templates().size() == 2,
          "each default primitive type has one reusable object template");
    const std::uint64_t first = scene.Instantiate(cubeTemplate);
    const std::uint64_t second = scene.Instantiate(cubeTemplate);
    const std::uint64_t third = scene.Instantiate(cubeTemplate);
    Check(first != 0 && second != 0 && third != 0 &&
          scene.FindObject(first)->templateId == cubeTemplate &&
          scene.FindObject(second)->templateId == cubeTemplate &&
          scene.FindObject(third)->templateId == cubeTemplate,
          "repeated template instantiation creates linked independent instances");
    Check(scene.FindObject(first)->transform.position == eg::Vec3{} &&
          scene.FindObject(second)->transform.position == eg::Vec3{} &&
          scene.FindObject(third)->transform.position == eg::Vec3{} &&
          scene.FindTemplate(cubeTemplate) != nullptr,
          "new instances begin at the origin and retain their master template");
    Check(scene.Instantiate(9999) == 0,
          "instantiation rejects an unknown template ID");

    eg::SceneObject customCube;
    customCube.type = eg::ObjectType::Cube;
    customCube.name = "Custom Cube";
    customCube.material = eg::Material{eg::Vec3{0.2F, 0.4F, 0.6F}, 0.3F, 0.7F};
    customCube.transform.rotation = {10.0F, 20.0F, 30.0F};
    customCube.transform.scale = {2.0F, 3.0F, 4.0F};
    const std::uint64_t customTemplate = scene.FindOrCreateTemplate(customCube);
    Check(customTemplate != 0 && customTemplate != cubeTemplate &&
              scene.FindOrCreateTemplate(customCube) == customTemplate,
          "a customized primitive gets its own master instead of reusing the default");
    const std::uint64_t customInstanceId = scene.Instantiate(customTemplate);
    const eg::SceneObject* customInstance = scene.FindObject(customInstanceId);
    Check(customInstance != nullptr && customInstance->templateId == customTemplate &&
              customInstance->material == customCube.material &&
              customInstance->transform.rotation == customCube.transform.rotation &&
              customInstance->transform.scale == customCube.transform.scale &&
              customInstance->transform.position == eg::Vec3{},
          "library copies preserve the original material, rotation and scale");

    const std::uint64_t siblingId = scene.Instantiate(customTemplate);
    scene.FindObject(siblingId)->transform.position = {7.0F, 8.0F, 9.0F};
    eg::SceneObject* editable = scene.FindObject(customInstanceId);
    editable->material.albedoMap = "brick.png";
    editable->transform.rotation = {0.0F, 45.0F, 0.0F};
    editable->transform.scale = {5.0F, 5.0F, 5.0F};
    editable->transform.position = {9.0F, 9.0F, 9.0F};
    Check(scene.UpdateTemplateFromObject(customInstanceId) &&
              !scene.UpdateTemplateFromObject(9999),
          "a linked instance can save its edited settings back to its master");
    const eg::SceneObject* refreshed =
        scene.FindObject(scene.Instantiate(customTemplate));
    Check(refreshed != nullptr && refreshed->material.albedoMap == "brick.png" &&
              refreshed->transform.rotation == eg::Vec3{0.0F, 45.0F, 0.0F} &&
              refreshed->transform.scale == eg::Vec3{5.0F, 5.0F, 5.0F} &&
              refreshed->transform.position == eg::Vec3{},
          "instances created after a master update carry the edited settings");
    const eg::SceneObject* sibling = scene.FindObject(siblingId);
    Check(sibling != nullptr && sibling->material.albedoMap == "brick.png" &&
              sibling->transform.rotation == eg::Vec3{0.0F, 45.0F, 0.0F} &&
              sibling->transform.scale == eg::Vec3{5.0F, 5.0F, 5.0F} &&
              sibling->transform.position == eg::Vec3{7.0F, 8.0F, 9.0F},
          "existing copies adopt the updated master settings but keep their position");
}

void TestModelObjects()
{
    eg::Scene scene;
    eg::SceneObject prototype;
    prototype.type = eg::ObjectType::Model;
    prototype.name = "Crate";
    prototype.modelPath = "assets/models/crate.fbx";
    prototype.modelHash = 4242;
    prototype.materialSlots = {
        eg::Material{eg::Vec3{0.9F, 0.2F, 0.1F}, 0.1F, 0.8F},
        eg::Material{eg::Vec3{0.1F, 0.3F, 0.9F}, 0.9F, 0.25F},
    };
    const std::uint64_t crateTemplate = scene.FindOrCreateTemplate(prototype);
    eg::SceneObject sameModel = prototype;
    sameModel.name = "Crate (again)";
    Check(crateTemplate != 0 && scene.FindOrCreateTemplate(sameModel) == crateTemplate,
          "model masters are unique by content hash regardless of display name");
    eg::SceneObject otherModel = prototype;
    otherModel.modelHash = 777;
    Check(scene.FindOrCreateTemplate(otherModel) != crateTemplate,
          "different model content hashes create different masters");

    const std::uint64_t instanceId = scene.Instantiate(crateTemplate);
    const eg::SceneObject* instance = scene.FindObject(instanceId);
    Check(instance != nullptr && instance->type == eg::ObjectType::Model &&
          instance->templateId == crateTemplate &&
          instance->modelPath == "assets/models/crate.fbx" && instance->modelHash == 4242 &&
          instance->materialSlots.size() == 2 &&
          instance->materialSlots[1].metallic == 0.9F &&
          instance->materialSlots[0].baseColor.x == 0.9F,
          "instantiating a model master copies path, hash and material slots");

    eg::SceneObject sizedModel = prototype;
    sizedModel.transform.rotation = {0.0F, -90.0F, 0.0F};
    sizedModel.transform.scale = {2.0F, 2.0F, 2.0F};
    sizedModel.materialSlots = {eg::Material{eg::Vec3{0.5F, 0.5F, 0.5F}, 0.0F, 0.4F}};
    const std::uint64_t sizedTemplate = scene.FindOrCreateTemplate(sizedModel);
    Check(sizedTemplate != 0 && sizedTemplate != crateTemplate,
          "same model hash with different slots/settings creates a different master");
    const eg::SceneObject* sizedInstance =
        scene.FindObject(scene.Instantiate(sizedTemplate));
    Check(sizedInstance != nullptr && sizedInstance->templateId == sizedTemplate &&
              sizedInstance->materialSlots == sizedModel.materialSlots &&
              sizedInstance->transform.rotation == sizedModel.transform.rotation &&
              sizedInstance->transform.scale == sizedModel.transform.scale &&
              sizedInstance->transform.position == eg::Vec3{},
          "model library copies preserve slots, rotation and scale from the original");

    const std::uint64_t duplicateId = scene.DuplicateObject(instanceId);
    const eg::SceneObject* duplicate = scene.FindObject(duplicateId);
    // AddObject inside DuplicateObject may reallocate, so re-find the source.
    const eg::SceneObject* sourceAfterDuplicate = scene.FindObject(instanceId);
    Check(duplicate != nullptr && sourceAfterDuplicate != nullptr &&
          duplicate->modelPath == sourceAfterDuplicate->modelPath &&
          duplicate->modelHash == 4242 &&
          duplicate->materialSlots == sourceAfterDuplicate->materialSlots &&
          duplicate->templateId == crateTemplate,
          "duplicating a model instance preserves its model fields and slots");

    std::string encoded;
    std::string error;
    Check(eg::SerializeScene(scene, encoded, &error), "model scene serializes: " + error);
    Check(encoded.find("\"version\": 21") != std::string::npos,
          "model data is written as scene format version 12");
    eg::Scene loaded;
    Check(eg::DeserializeScene(encoded, loaded, &error), "model scene deserializes: " + error);
    const eg::SceneObject* loadedInstance = loaded.FindObject(instanceId);
    Check(loadedInstance != nullptr && loadedInstance->type == eg::ObjectType::Model &&
          loadedInstance->modelPath == "assets/models/crate.fbx" &&
          loadedInstance->modelHash == 4242 &&
          loadedInstance->materialSlots.size() == 2 &&
          loadedInstance->materialSlots[1].baseColor.z == 0.9F &&
          loadedInstance->templateId == crateTemplate &&
          loaded.Templates().size() == 3 &&
          loaded.FindTemplate(crateTemplate)->prototype.materialSlots.size() == 2,
          "model objects, slots, masters and links round-trip through version 12");

    const std::filesystem::path fixture =
        std::filesystem::path(EG_ENGINE_TEST_DATA_DIR) / "data" / "cube.fbx";
    const std::uint64_t hash = eg::ComputeModelContentHash(fixture);
    Check(hash != 0 && eg::ComputeModelContentHash(fixture) == hash,
          "model content hash is deterministic");
    Check(eg::ComputeModelContentHash(fixture.parent_path() / "missing.fbx") == 0,
          "unreadable model files hash to zero");
}

void TestWorldMatrix()
{
    eg::Transform transform{};
    transform.position = {4.0F, -2.0F, 7.0F};
    transform.rotation = {30.0F, 45.0F, 60.0F};
    transform.scale = {2.0F, 3.0F, 4.0F};
    DirectX::XMFLOAT3 origin{};
    DirectX::XMStoreFloat3(&origin, DirectX::XMVector3TransformCoord(
        DirectX::XMVectorZero(), eg::editor::WorldMatrix(transform)));
    Check(NearlyEqual(origin.x, transform.position.x) &&
          NearlyEqual(origin.y, transform.position.y) &&
          NearlyEqual(origin.z, transform.position.z),
          "the shared world matrix applies translation after rotation and scale");
    const DirectX::XMVECTOR worldX = DirectX::XMVector3TransformNormal(
        DirectX::XMVectorSet(1.0F, 0.0F, 0.0F, 0.0F), eg::editor::WorldMatrix(transform));
    DirectX::XMFLOAT3 transformedX{};
    DirectX::XMStoreFloat3(&transformedX, worldX);
    Check(!NearlyEqual(transformedX.y, 0.0F) && !NearlyEqual(transformedX.z, 0.0F),
          "the shared world matrix consistently composes all three Euler rotations");

    const eg::Mat3 rotation = eg::RotationMatrix(transform.rotation);
    const DirectX::XMMATRIX reference = DirectX::XMMatrixRotationRollPitchYaw(
        DirectX::XMConvertToRadians(transform.rotation.x),
        DirectX::XMConvertToRadians(transform.rotation.y),
        DirectX::XMConvertToRadians(transform.rotation.z));
    DirectX::XMFLOAT4X4 referenceValues{};
    DirectX::XMStoreFloat4x4(&referenceValues, reference);
    bool rotationMatches = true;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            rotationMatches = rotationMatches &&
                NearlyEqual(rotation.m[row][column], referenceValues.m[row][column]);
        }
    }
    Check(rotationMatches,
          "the core rotation matrix matches DirectXMath's Euler order exactly");
}

// D6: on non-Windows DirectXMath runs its scalar reference path, and these
// matrices have hand-computed expected values, so a wrong intrinsics path (or
// a broken <sal.h> polyfill) fails loudly instead of silently skewing math.
void TestDirectXMathMatrices()
{
#ifndef _WIN32
#ifndef _XM_NO_INTRINSICS_
#error "The portable build must define _XM_NO_INTRINSICS_ for DirectXMath."
#endif
#endif
    using namespace DirectX;

    // Scale(2, 3, 4) then rotate 90 degrees around Z then translate (1, 2, 3),
    // applied to (1, 0, 0): scale -> (2, 0, 0), rotate -> (0, 2, 0),
    // translate -> (1, 4, 3).
    const XMMATRIX world = XMMatrixMultiply(
        XMMatrixMultiply(XMMatrixScaling(2.0F, 3.0F, 4.0F), XMMatrixRotationZ(XM_PIDIV2)),
        XMMatrixTranslation(1.0F, 2.0F, 3.0F));
    XMFLOAT3 transformed{};
    XMStoreFloat3(&transformed,
                  XMVector3Transform(XMVectorSet(1.0F, 0.0F, 0.0F, 1.0F), world));
    Check(NearlyEqual(transformed.x, 1.0F) && NearlyEqual(transformed.y, 4.0F) &&
              NearlyEqual(transformed.z, 3.0F),
          "world matrix transforms a point to the hand-computed position");
    XMFLOAT4X4 worldValues{};
    XMStoreFloat4x4(&worldValues, world);
    Check(NearlyEqual(worldValues.m[3][0], 1.0F) && NearlyEqual(worldValues.m[3][1], 2.0F) &&
              NearlyEqual(worldValues.m[3][2], 3.0F),
          "world matrix keeps the translation row");

    // Right-handed perspective, fovY 90 degrees, aspect 2, near 1, far 5:
    // m00 = 0.5, m11 = 1, m22 = far / (near - far) = -1.25, m32 = -1.25.
    XMFLOAT4X4 projection{};
    XMStoreFloat4x4(&projection, XMMatrixPerspectiveFovRH(XM_PIDIV2, 2.0F, 1.0F, 5.0F));
    Check(NearlyEqual(projection.m[0][0], 0.5F) && NearlyEqual(projection.m[1][1], 1.0F) &&
              NearlyEqual(projection.m[2][2], -1.25F) &&
              NearlyEqual(projection.m[3][2], -1.25F) && NearlyEqual(projection.m[3][3], 0.0F),
          "perspective matrix matches hand-computed values");

    // Looking down -Z from the origin with +Y up is the identity view.
    XMFLOAT4X4 view{};
    XMStoreFloat4x4(&view, XMMatrixLookAtRH(XMVectorSet(0.0F, 0.0F, 0.0F, 1.0F),
                                           XMVectorSet(0.0F, 0.0F, -1.0F, 1.0F),
                                           XMVectorSet(0.0F, 1.0F, 0.0F, 0.0F)));
    bool viewIsIdentity = true;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            viewIsIdentity = viewIsIdentity &&
                NearlyEqual(view.m[row][column], row == column ? 1.0F : 0.0F);
        }
    }
    Check(viewIsIdentity, "look-at view matrix is the identity for a -Z look direction");

    // Inverse round trip: world * inverse(world) is the identity.
    XMVECTOR determinant{};
    XMFLOAT4X4 product{};
    XMStoreFloat4x4(&product, XMMatrixMultiply(world, XMMatrixInverse(&determinant, world)));
    bool productIsIdentity = true;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            productIsIdentity = productIsIdentity &&
                NearlyEqual(product.m[row][column], row == column ? 1.0F : 0.0F);
        }
    }
    Check(productIsIdentity, "matrix inverse round trip is the identity");
}

void TestEventInputMap()
{
    for (std::size_t index = 0; index < static_cast<std::size_t>(eg::KeyCode::Count); ++index) {
        const auto key = static_cast<eg::KeyCode>(index);
        if (key == eg::KeyCode::None)
            continue;
        const ImGuiKey imguiKey = eg::editor::ToImGuiKey(key);
        Check(imguiKey != ImGuiKey_None, "every engine key maps to an editor key");
        Check(eg::editor::ToKeyCode(imguiKey) == key,
              "the editor key maps back to the engine key");
    }
    Check(eg::editor::ToImGuiKey(eg::KeyCode::None) == ImGuiKey_None,
          "None maps to no editor key");
    Check(eg::editor::ToKeyCode(ImGuiKey_None) == eg::KeyCode::None,
          "an unmapped editor key is None");
}

void TestViewportGroundIntersection()
{
    eg::editor::EditorCamera camera;
    eg::editor::SceneViewportRenderer viewport;
    viewport.UpdateCameraState(camera, 800.0F, 600.0F);
    eg::Vec3 ground{};
    Check(viewport.IntersectGroundPlane(400.0F, 300.0F, 0.0F, 0.0F,
                                       800.0F, 600.0F, ground),
          "viewport center ray intersects the ground plane for library drops");
    Check(NearlyEqual(ground.y, 0.0F) && std::isfinite(ground.x) && std::isfinite(ground.z),
          "ground-plane drag placement returns finite world coordinates at y=0");
}

void TestModelBoundsAndPicking()
{
    eg::SceneObject capsule;
    capsule.type = eg::ObjectType::Capsule;
    eg::Vec3 boundsMin{};
    eg::Vec3 boundsMax{};
    Check(eg::editor::LocalBounds(capsule, nullptr, boundsMin, boundsMax) &&
          boundsMin.y == -1.0F && boundsMax.y == 1.0F,
          "capsule local bounds span its full two-unit height");

    eg::Scene pickScene;
    const std::uint64_t modelId = pickScene.AddObject(eg::ObjectType::Model).id;
    eg::SceneObject* model = pickScene.FindObject(modelId);
    model->modelPath = "assets/models/crate.fbx";
    model->modelHash = 4242;

    const eg::editor::ModelBoundsProvider largeBounds =
        [](const eg::SceneObject&, eg::Vec3& minimum, eg::Vec3& maximum) {
            minimum = {-2.0F, -1.0F, -2.0F};
            maximum = {2.0F, 3.0F, 2.0F};
            return true;
        };
    Check(eg::editor::LocalBounds(*model, largeBounds, boundsMin, boundsMax) &&
          boundsMin.x == -2.0F && boundsMax.y == 3.0F,
          "model local bounds come from the bounds provider");
    Check(eg::editor::LocalBounds(*model, nullptr, boundsMin, boundsMax) &&
          boundsMin.x == -0.5F && boundsMax.x == 0.5F,
          "unloaded models fall back to unit local bounds");

    eg::SceneObject cube;
    cube.type = eg::ObjectType::Cube;
    cube.transform.position = {10.0F, 0.0F, 0.0F};
    cube.transform.scale = {2.0F, 2.0F, 2.0F};
    eg::Vec3 center{};
    float radius = 0.0F;
    const bool worldBoundsOk = eg::editor::WorldBounds(cube, nullptr, center, radius);
    const std::string worldBoundsMessage =
        "world bounds account for object position and scale (center " +
        std::to_string(center.x) + ", " + std::to_string(center.y) + ", " +
        std::to_string(center.z) + "; radius " + std::to_string(radius) + ")";
    Check(worldBoundsOk && NearlyEqual(center.x, 10.0F) && NearlyEqual(center.y, 0.0F) &&
          std::abs(radius - 1.7320508F) < 1.0e-4F,
          worldBoundsMessage);

    eg::editor::EditorCamera camera;
    eg::editor::SceneViewportRenderer viewport;
    viewport.UpdateCameraState(camera, 800.0F, 600.0F);
    Check(viewport.Pick(pickScene, 400.0F, 300.0F, 0.0F, 0.0F, 800.0F, 600.0F,
                        largeBounds) == modelId,
          "viewport center pick hits a model through provider bounds");
    const eg::editor::ModelBoundsProvider offsetBounds =
        [](const eg::SceneObject&, eg::Vec3& minimum, eg::Vec3& maximum) {
            minimum = {3.0F, -0.5F, -0.5F};
            maximum = {4.0F, 0.5F, 0.5F};
            return true;
        };
    Check(viewport.Pick(pickScene, 400.0F, 300.0F, 0.0F, 0.0F, 800.0F, 600.0F,
                        offsetBounds) == 0,
          "model picking uses provider bounds instead of the unit fallback");
    Check(viewport.Pick(pickScene, 400.0F, 300.0F, 0.0F, 0.0F, 800.0F, 600.0F) == modelId,
          "unloaded models pick through the unit fallback bounds");
}

void TestImageLoading()
{
    eg::ImageData image;
    std::string error;
    const auto pngPath = std::filesystem::path(EG_ENGINE_TEST_ASSET_DIR) / "eg-engine-icon.png";
    Check(eg::LoadImage(pngPath, image, &error), "PNG image loads into CPU RGBA data: " + error);
    Check(image.width > 0 && image.height > 0 &&
          image.rgba.size() == static_cast<std::size_t>(image.width) * image.height * 4U,
          "PNG image output has bounded dimensions and four channels");

    eg::ImageData mipSource;
    mipSource.width = 2;
    mipSource.height = 2;
    mipSource.rgba = {255, 0, 0, 255, 0, 255, 0, 255,
                      0, 0, 255, 255, 255, 255, 255, 255};
    std::vector<eg::ImageMip> mips;
    Check(eg::GenerateMipChain(mipSource, false, mips) && mips.size() == 2 &&
          mips[1].width == 1 && mips[1].height == 1,
          "mip generation produces the complete chain down to 1x1");
    Check(mips[1].rgba[0] == 128 && mips[1].rgba[1] == 128 &&
          mips[1].rgba[2] == 128 && mips[1].rgba[3] == 255,
          "linear mip filtering averages all source texels and keeps opaque alpha");
    Check(eg::GenerateMipChain(mipSource, true, mips) && mips[1].rgba[0] == 188,
          "sRGB color mips average in linear light before encoding");
    eg::ImageData invalidMipSource{};
    Check(!eg::GenerateMipChain(invalidMipSource, false, mips),
          "mip generation rejects invalid image dimensions safely");

    std::array<std::uint8_t, 21> tga{};
    tga[2] = 2;
    tga[12] = 1;
    tga[14] = 1;
    tga[16] = 24;
    tga[17] = 0x20;
    tga[18] = 10;
    tga[19] = 20;
    tga[20] = 230;
    const auto tgaPath = std::filesystem::temp_directory_path() / "eg-engine-image-smoke.tga";
    {
        std::ofstream stream(tgaPath, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(tga.data()),
                     static_cast<std::streamsize>(tga.size()));
    }
    Check(eg::LoadImage(tgaPath, image, &error), "TGA image loads into CPU RGBA data: " + error);
    Check(image.width == 1 && image.height == 1 && image.rgba.size() == 4 &&
          image.rgba[0] == 230 && image.rgba[1] == 20 && image.rgba[2] == 10 &&
          image.rgba[3] == 255,
          "TGA BGR pixels are normalized to four-channel RGBA");

    const auto invalidPath = std::filesystem::temp_directory_path() / "eg-engine-image-smoke-invalid.jpg";
    {
        std::ofstream stream(invalidPath, std::ios::binary | std::ios::trunc);
        stream << "not an image";
    }
    const auto retainedSize = image.rgba.size();
    Check(!eg::LoadImage(invalidPath, image, &error) && !error.empty(),
          "corrupt image input fails safely with an error");
    Check(image.rgba.size() == retainedSize,
          "failed image load leaves the last valid image data unchanged");
    std::error_code ignored;
    std::filesystem::remove(tgaPath, ignored);
    std::filesystem::remove(invalidPath, ignored);
}

void TestMaterialDocumentsAndOrmPacking()
{
    eg::MaterialDocument source;
    source.name = "Rusty \"Steel\"";
    source.material.baseColor = {0.8F, 0.7F, 0.6F};
    source.material.metallic = 0.9F;
    source.material.roughness = 0.35F;
    source.material.emissive = {0.01F, 0.02F, 0.03F};
    source.material.normalScale = 0.75F;
    source.material.occlusionStrength = 0.8F;
    source.material.albedoMap = "textures/albedo map.png";
    source.material.normalMap = "textures/normal.png";
    source.material.ormMap = "textures/orm.png";
    source.roughnessMap = "textures/rough.png";
    source.metallicMap = "textures/metal.png";
    source.aoMap = "textures/ao.png";
    source.material.emissiveMap = "textures/glow.png";
    source.material.opacity = 0.75F;
    source.material.alphaCutoff = 0.25F;
    source.material.surfaceType = eg::SurfaceType::Fade;
    source.material.renderFace = eg::RenderFace::Both;
    source.material.castShadows = false;
    source.material.receiveShadows = false;
    source.material.emissionIntensity = 2.5F;
    source.material.emissionEnabled = false;
    source.material.specularColor = {0.1F, 0.2F, 0.3F};
    source.material.specularMap = "textures/spec.png";
    source.material.ior = 1.33F;
    source.material.specularHighlights = false;
    source.material.environmentReflections = false;
    source.material.workflow = eg::MaterialWorkflow::Specular;
    source.material.smoothnessSource = eg::SmoothnessSource::MetallicAlpha;
    source.material.invertSmoothness = true;
    source.material.aoChannel = 2;
    source.material.roughnessChannel = 0;
    source.material.metallicChannel = 1;
    source.material.heightMap = "textures/height.png";
    source.material.heightScale = 0.05F;
    source.material.mainTilingU = 2.0F;
    source.material.mainTilingV = 3.0F;
    source.material.mainOffsetU = 0.25F;
    source.material.mainOffsetV = -0.5F;
    source.material.triplanar = true;
    source.material.triplanarSharpness = 8.0F;
    source.material.detailMaskMap = "textures/detail-mask.png";
    source.material.detailAlbedoMap = "textures/detail-albedo.png";
    source.material.detailNormalMap = "textures/detail-normal.png";
    source.material.detailNormalScale = 0.75F;
    source.material.clearCoat = 0.6F;
    source.material.clearCoatSmoothness = 0.4F;
    source.material.clearCoatMaskMap = "textures/coat-mask.png";
    source.material.clearCoatRoughnessMap = "textures/coat-rough.png";
    source.material.anisotropy = 0.5F;
    source.material.anisotropyRotation = 45.0F;
    source.material.sheenColor = {0.2F, 0.3F, 0.4F};
    source.material.sheenRoughness = 0.7F;
    source.material.transmission = 0.3F;
    source.material.thickness = 2.5F;

    std::string encoded;
    std::string error;
    Check(eg::SerializeMaterial(source, encoded, &error),
          "material document serializes as versioned .egmat JSON: " + error);
    eg::MaterialDocument decoded;
    Check(eg::DeserializeMaterial(encoded, decoded, &error),
          "material document deserializes through the shared JSON parser: " + error);
    Check(decoded.name == source.name && decoded.material.baseColor == source.material.baseColor &&
          decoded.material.metallic == source.material.metallic &&
          decoded.material.roughness == source.material.roughness &&
          decoded.material.emissive == source.material.emissive &&
          decoded.material.normalScale == source.material.normalScale &&
          decoded.material.occlusionStrength == source.material.occlusionStrength &&
          decoded.material.albedoMap == source.material.albedoMap &&
          decoded.material.normalMap == source.material.normalMap &&
          decoded.material.ormMap == source.material.ormMap &&
          decoded.material.roughnessMap == source.roughnessMap &&
          decoded.material.metallicMap == source.metallicMap &&
          decoded.material.aoMap == source.aoMap &&
          decoded.roughnessMap == source.roughnessMap &&
          decoded.metallicMap == source.metallicMap && decoded.aoMap == source.aoMap &&
          decoded.material.emissiveMap == source.material.emissiveMap,
          ".egmat round-trip preserves PBR values and all texture paths");
    Check(decoded.material.opacity == source.material.opacity &&
          decoded.material.alphaCutoff == source.material.alphaCutoff &&
          decoded.material.surfaceType == source.material.surfaceType &&
          decoded.material.renderFace == source.material.renderFace &&
          decoded.material.castShadows == source.material.castShadows &&
          decoded.material.receiveShadows == source.material.receiveShadows &&
          decoded.material.emissionIntensity == source.material.emissionIntensity &&
          decoded.material.emissionEnabled == source.material.emissionEnabled &&
          decoded.material.specularColor == source.material.specularColor &&
          decoded.material.specularMap == source.material.specularMap &&
          decoded.material.ior == source.material.ior &&
          decoded.material.specularHighlights == source.material.specularHighlights &&
          decoded.material.environmentReflections == source.material.environmentReflections &&
          decoded.material.workflow == source.material.workflow &&
          decoded.material.smoothnessSource == source.material.smoothnessSource &&
          decoded.material.invertSmoothness == source.material.invertSmoothness &&
          decoded.material.aoChannel == source.material.aoChannel &&
          decoded.material.roughnessChannel == source.material.roughnessChannel &&
          decoded.material.metallicChannel == source.material.metallicChannel &&
          decoded.material.heightMap == source.material.heightMap &&
          decoded.material.heightScale == source.material.heightScale &&
          decoded.material.mainTilingU == source.material.mainTilingU &&
          decoded.material.mainTilingV == source.material.mainTilingV &&
          decoded.material.mainOffsetU == source.material.mainOffsetU &&
          decoded.material.mainOffsetV == source.material.mainOffsetV &&
          decoded.material.triplanar == source.material.triplanar &&
          decoded.material.triplanarSharpness == source.material.triplanarSharpness &&
          decoded.material.detailMaskMap == source.material.detailMaskMap &&
          decoded.material.detailAlbedoMap == source.material.detailAlbedoMap &&
          decoded.material.detailNormalMap == source.material.detailNormalMap &&
          decoded.material.detailNormalScale == source.material.detailNormalScale &&
          decoded.material.clearCoat == source.material.clearCoat &&
          decoded.material.clearCoatSmoothness == source.material.clearCoatSmoothness &&
          decoded.material.clearCoatMaskMap == source.material.clearCoatMaskMap &&
          decoded.material.clearCoatRoughnessMap == source.material.clearCoatRoughnessMap &&
          decoded.material.anisotropy == source.material.anisotropy &&
          decoded.material.anisotropyRotation == source.material.anisotropyRotation &&
          decoded.material.sheenColor == source.material.sheenColor &&
          decoded.material.sheenRoughness == source.material.sheenRoughness &&
          decoded.material.transmission == source.material.transmission &&
          decoded.material.thickness == source.material.thickness,
          ".egmat round-trip preserves extended PBR fields");
    eg::MaterialDocument legacyMaterial;
    Check(eg::DeserializeMaterial(
              R"({"format":"eg-engine-material","version":1,"name":"Legacy","baseColor":[0.5,0.5,0.5],"metallic":0.25,"roughness":0.5,"emissive":[0,0,0],"normalScale":1,"occlusionStrength":1,"textures":{"albedo":"","normal":"","orm":"","roughness":"","metallic":"","ao":"","emissive":""}})",
              legacyMaterial, &error),
          "version 1 .egmat documents remain loadable: " + error);
    Check(legacyMaterial.material.opacity == 1.0F &&
          legacyMaterial.material.surfaceType == eg::SurfaceType::Opaque &&
          legacyMaterial.material.renderFace == eg::RenderFace::Front &&
          legacyMaterial.material.workflow == eg::MaterialWorkflow::Metallic &&
          legacyMaterial.material.ior == 1.5F &&
          legacyMaterial.material.heightMap.empty() &&
          legacyMaterial.material.mainTilingU == 1.0F &&
          legacyMaterial.material.clearCoat == 0.0F,
          "version 1 .egmat documents receive extended-field defaults");

    const auto materialPath = std::filesystem::temp_directory_path() / "eg-engine-material-smoke.egmat";
    Check(eg::SaveMaterial(source, materialPath, &error),
          ".egmat file writer saves a material document: " + error);
    eg::MaterialDocument loaded;
    Check(eg::LoadMaterial(materialPath, loaded, &error) && loaded.name == source.name &&
          loaded.material.normalMap == source.material.normalMap && loaded.aoMap == source.aoMap,
          ".egmat file loader restores the saved document: " + error);

    eg::ImageData ao{2, 1, {17, 17, 17, 255, 34, 34, 34, 255}};
    eg::ImageData rough{2, 1, {51, 51, 51, 255, 68, 68, 68, 255}};
    eg::ImageData metal{2, 1, {85, 85, 85, 255, 102, 102, 102, 255}};
    eg::ImageData packed;
    Check(eg::PackOrmImage(&ao, &rough, &metal, 1.0F, 0.35F, 0.9F, packed),
          "ORM packing combines separate grayscale maps");
    Check(packed.width == 2 && packed.height == 1 && packed.rgba[0] == 17 &&
          packed.rgba[1] == 51 && packed.rgba[2] == 85 && packed.rgba[3] == 255 &&
          packed.rgba[4] == 34 && packed.rgba[5] == 68 && packed.rgba[6] == 102,
          "ORM packing uses R=AO, G=roughness and B=metallic");
    Check(eg::PackOrmImage(nullptr, &rough, nullptr, 1.0F, 0.35F, 0.9F, packed) &&
          packed.rgba[0] == 255 && packed.rgba[1] == 51 && packed.rgba[2] == 230,
          "ORM packing uses scalar defaults for absent maps");
    eg::ImageData mismatched{1, 1, {0, 0, 0, 255}};
    const auto retained = packed.rgba;
    Check(!eg::PackOrmImage(&ao, &mismatched, nullptr, 1.0F, 0.5F, 0.0F, packed) &&
          packed.rgba == retained,
          "ORM packing rejects mismatched dimensions without replacing prior output");
    std::error_code ignored;
    std::filesystem::remove(materialPath, ignored);
}

void TestFbxImport()
{
    const std::filesystem::path fixture =
        std::filesystem::path(EG_ENGINE_TEST_DATA_DIR) / "data" / "cube.fbx";
    eg::ModelData model;
    std::string error;
    const bool imported = eg::ImportFbx(fixture, model, &error);
    Check(imported, "cube FBX fixture imports: " + error);
    Check(model.indices.size() == 36, "cube FBX triangulates to 12 triangles");
    Check(model.vertices.size() == 24, "flat-normal cube corners stay split after import");
    std::uint32_t indexedCount = 0;
    for (const eg::SubMesh& subMesh : model.subMeshes) indexedCount += subMesh.indexCount;
    Check(!model.subMeshes.empty() && indexedCount == model.indices.size(),
          "every cube index belongs to exactly one submesh");
    Check(model.importedMaterials.size() == 1, "cube FBX produces one imported material");
    Check(NearlyEqual(model.importedMaterials[0].baseColor.x, 0.1F) &&
          NearlyEqual(model.importedMaterials[0].baseColor.y, 0.2F) &&
          NearlyEqual(model.importedMaterials[0].baseColor.z, 0.3F),
          "FBX diffuse color converts to the PBR base color");
    const float sizeX = model.boundsMax.x - model.boundsMin.x;
    const float sizeY = model.boundsMax.y - model.boundsMin.y;
    const float sizeZ = model.boundsMax.z - model.boundsMin.z;
    Check(sizeX > 0.0F && NearlyEqual(sizeX, sizeY) && NearlyEqual(sizeY, sizeZ),
          "cube bounds form a positive equal-sided box");
    Check(model.boundsMin.x < 0.0F && model.boundsMax.x > 0.0F &&
          model.boundsMin.y < 0.0F && model.boundsMax.y > 0.0F &&
          model.boundsMin.z < 0.0F && model.boundsMax.z > 0.0F,
          "cube bounds straddle the origin");
    bool unitNormals = true;
    for (const eg::MeshVertex& vertex : model.vertices) {
        const float length = std::sqrt(vertex.nx * vertex.nx + vertex.ny * vertex.ny +
                                       vertex.nz * vertex.nz);
        unitNormals = unitNormals && NearlyEqual(length, 1.0F);
    }
    Check(unitNormals, "imported cube normals are unit length");

    eg::ModelData sentinel;
    sentinel.vertices.push_back(eg::MeshVertex{});
    Check(!eg::ImportFbx(fixture.parent_path() / "missing.fbx", sentinel, &error) &&
          sentinel.vertices.size() == 1 && sentinel.indices.empty(),
          "missing FBX files are rejected without touching the output");

    const auto corruptPath = std::filesystem::temp_directory_path() / "eg-engine-corrupt.fbx";
    {
        std::ofstream corrupt(corruptPath, std::ios::binary | std::ios::trunc);
        corrupt << "this is not an fbx file at all";
    }
    Check(!eg::ImportFbx(corruptPath, sentinel, &error) && sentinel.vertices.size() == 1,
          "corrupt FBX input is rejected without crashing");

    const auto emptyPath = std::filesystem::temp_directory_path() / "eg-engine-empty.fbx";
    { std::ofstream empty(emptyPath, std::ios::binary | std::ios::trunc); }
    Check(!eg::ImportFbx(emptyPath, sentinel, &error) && sentinel.vertices.size() == 1,
          "empty FBX input is rejected without crashing");

    std::string fixtureContents;
    {
        std::ifstream fixtureStream(fixture, std::ios::binary);
        fixtureContents.assign(std::istreambuf_iterator<char>(fixtureStream),
                               std::istreambuf_iterator<char>());
    }
    const auto truncatedPath = std::filesystem::temp_directory_path() / "eg-engine-truncated.fbx";
    {
        std::ofstream truncated(truncatedPath, std::ios::binary | std::ios::trunc);
        truncated.write(fixtureContents.data(),
                        static_cast<std::streamsize>((std::min)(std::size_t{128},
                                                                 fixtureContents.size())));
    }
    Check(!eg::ImportFbx(truncatedPath, sentinel, &error) && sentinel.vertices.size() == 1,
          "truncated FBX input is rejected without crashing");

    std::error_code ignored;
    std::filesystem::remove(corruptPath, ignored);
    std::filesystem::remove(emptyPath, ignored);
    std::filesystem::remove(truncatedPath, ignored);
}

void TestSceneSerialization()
{
    eg::Scene source;
    eg::SceneObject& cube = source.AddObject(eg::ObjectType::Cube);
    const std::uint64_t cubeId = cube.id;
    cube.name = "Cube \"one\"\n\xe2\x98\x83";
    cube.transform.position = {-12.25F, 0.125F, 99.0F};
    cube.transform.rotation = {0.5F, -1.0F, 3.14159F};
    cube.transform.scale = {2.0F, 0.5F, 4.0F};
    const std::uint64_t capsuleId = source.AddObject(eg::ObjectType::Capsule).id;
    Check(source.RemoveObject(cubeId), "scene serializer test permits gaps in object IDs");
    const std::uint64_t sphereTemplateId = source.FindOrCreateTemplate(eg::ObjectType::Sphere);
    eg::SceneObject& sphere = *source.FindObject(source.Instantiate(sphereTemplateId));
    source.FindTemplate(sphereTemplateId)->prototype.material.roughness = 0.35F;
    sphere.name = "Sphere\tobject";
    const std::uint64_t sphereId = sphere.id;
    sphere.material.baseColor = {0.1F, 0.4F, 0.8F};
    sphere.material.metallic = 0.75F;
    sphere.material.roughness = 0.25F;
    sphere.material.emissive = {0.05F, 0.1F, 0.2F};
    sphere.material.normalScale = 0.8F;
    sphere.material.occlusionStrength = 0.6F;
    sphere.material.albedoMap = "assets\\textures\\albedo.png";
    sphere.material.normalMap = "assets\\textures\\normal.png";
    sphere.material.ormMap = "assets\\textures\\surface.png";
    sphere.material.roughnessMap = "assets\\textures\\roughness.png";
    sphere.material.metallicMap = "assets\\textures\\metallic.png";
    sphere.material.aoMap = "assets\\textures\\ao.png";
    sphere.material.emissiveMap = "assets\\textures\\emissive.png";
    sphere.material.sourceFile = "materials\\sample.egmat";
    sphere.material.opacity = 0.6F;
    sphere.material.surfaceType = eg::SurfaceType::Cutout;
    sphere.material.alphaCutoff = 0.35F;
    sphere.material.renderFace = eg::RenderFace::Both;
    sphere.material.workflow = eg::MaterialWorkflow::Specular;
    sphere.material.specularColor = {0.2F, 0.2F, 0.2F};
    sphere.material.heightMap = "assets\\textures\\height.png";
    sphere.material.mainTilingU = 4.0F;
    sphere.material.clearCoat = 0.8F;
    sphere.material.anisotropy = -0.5F;
    sphere.material.sheenColor = {0.1F, 0.2F, 0.3F};
    Check(source.SetParent(sphere.id, capsuleId), "scene serializer fixture assigns a hierarchy parent");
    const std::uint64_t planeId = source.AddObject(eg::ObjectType::Plane).id;
    const std::uint64_t cylinderId = source.AddObject(eg::ObjectType::Cylinder).id;

    std::string encoded;
    std::string error;
    Check(eg::SerializeScene(source, encoded, &error), "scene serializes: " + error);
    Check(encoded.find("eg-engine-scene") != std::string::npos, "scene document has a format marker");
    Check(encoded.find("\"version\": 21") != std::string::npos,
          "library masters and links are written as scene format version 12");
    eg::Scene loaded;
    Check(eg::DeserializeScene(encoded, loaded, &error), "scene deserializes: " + error);
    Check(loaded.Objects().size() == 4, "scene round-trip preserves object count");
    Check(loaded.Objects()[0].id == capsuleId, "scene round-trip preserves stable IDs and order");
    Check(loaded.Objects()[1].id == sphereId &&
          loaded.Objects()[1].name == "Sphere\tobject",
          "scene round-trip preserves escaped names");
    Check(loaded.Objects()[1].parentId == capsuleId, "scene round-trip preserves parent IDs");
    Check(loaded.Templates().size() == 1 &&
          loaded.Templates()[0].id == sphereTemplateId &&
          loaded.Templates()[0].prototype.material.roughness == 0.35F &&
          loaded.Objects()[1].templateId == sphereTemplateId,
          "scene round-trip preserves library prototype data and object template links");
    Check(loaded.Objects()[1].material.baseColor.z == 0.8F &&
          loaded.Objects()[1].material.metallic == 0.75F &&
          loaded.Objects()[1].material.roughness == 0.25F &&
          loaded.Objects()[1].material.emissive == eg::Vec3{0.05F, 0.1F, 0.2F} &&
          loaded.Objects()[1].material.normalScale == 0.8F &&
          loaded.Objects()[1].material.occlusionStrength == 0.6F &&
          loaded.Objects()[1].material.albedoMap == "assets\\textures\\albedo.png" &&
          loaded.Objects()[1].material.normalMap == "assets\\textures\\normal.png" &&
          loaded.Objects()[1].material.ormMap == "assets\\textures\\surface.png" &&
          loaded.Objects()[1].material.roughnessMap == "assets\\textures\\roughness.png" &&
          loaded.Objects()[1].material.metallicMap == "assets\\textures\\metallic.png" &&
          loaded.Objects()[1].material.aoMap == "assets\\textures\\ao.png" &&
          loaded.Objects()[1].material.emissiveMap == "assets\\textures\\emissive.png" &&
          loaded.Objects()[1].material.sourceFile == "materials\\sample.egmat" &&
          loaded.Objects()[1].material.opacity == 0.6F &&
          loaded.Objects()[1].material.surfaceType == eg::SurfaceType::Cutout &&
          loaded.Objects()[1].material.alphaCutoff == 0.35F &&
          loaded.Objects()[1].material.renderFace == eg::RenderFace::Both &&
          loaded.Objects()[1].material.workflow == eg::MaterialWorkflow::Specular &&
          loaded.Objects()[1].material.specularColor == eg::Vec3{0.2F, 0.2F, 0.2F} &&
          loaded.Objects()[1].material.heightMap == "assets\\textures\\height.png" &&
          loaded.Objects()[1].material.mainTilingU == 4.0F &&
          loaded.Objects()[1].material.clearCoat == 0.8F &&
          loaded.Objects()[1].material.anisotropy == -0.5F &&
          loaded.Objects()[1].material.sheenColor == eg::Vec3{0.1F, 0.2F, 0.3F},
          "scene round-trip preserves complete PBR material values and texture paths");
    Check(loaded.Objects()[2].type == eg::ObjectType::Plane &&
          loaded.Objects()[3].type == eg::ObjectType::Cylinder,
          "scene round-trip preserves the Plane and Cylinder primitive types");
    Check(loaded.Objects()[2].id == planeId && loaded.Objects()[3].id == cylinderId,
          "new primitive IDs remain stable through serialization");
    const std::uint64_t addedId = loaded.AddObject(eg::ObjectType::Sphere).id;
    Check(addedId > cylinderId, "scene load advances the stable-ID allocator");

    eg::Scene legacy;
    const std::string legacyDocument = R"({"format":"eg-engine-scene","version":1,"objects":[{"id":"8","type":"cube","name":"Legacy","transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]}}]})";
    Check(eg::DeserializeScene(legacyDocument, legacy, &error),
          "version 1 scenes remain loadable after the version 4 material schema");
    Check(legacy.Objects()[0].material.roughness == 0.5F && legacy.Objects()[0].parentId == 0,
          "legacy scenes receive default material and root hierarchy values");

    const std::string versionTwoDocument = R"({"format":"eg-engine-scene","version":2,"objects":[{"id":"9","type":"cube","name":"Legacy v2","parentId":"0","transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]}}]})";
    Check(eg::DeserializeScene(versionTwoDocument, legacy, &error) &&
          legacy.Objects()[0].material.baseColor == eg::Material{}.baseColor,
          "version 2 scenes load with default PBR material values");

    const std::string versionThreeDocument = R"({"format":"eg-engine-scene","version":3,"objects":[{"id":"10","type":"cube","name":"Legacy v3","parentId":"0","transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]},"material":{"color":[0.4,0.5,0.6],"roughness":0.3}}]})";
    Check(eg::DeserializeScene(versionThreeDocument, legacy, &error) &&
          legacy.Objects()[0].material.baseColor == eg::Vec3{0.4F, 0.5F, 0.6F} &&
          legacy.Objects()[0].material.metallic == 0.0F &&
          legacy.Objects()[0].material.roughness == 0.3F,
          "version 3 color and roughness migrate into PBR base color defaults");

    Check(!eg::DeserializeScene(R"({"format":"eg-engine-scene","version":4,"objects":[{"id":"11","type":"cube","name":"Invalid","parentId":"0","transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]},"material":{"baseColor":[1,1,1],"metallic":1.5,"roughness":0.5,"emissive":[0,0,0],"normalScale":1,"occlusionStrength":1,"albedoMap":"","normalMap":"","ormMap":"","emissiveMap":"","sourceFile":""}}]})",
          legacy, &error), "scene format version 4 rejects metallic values outside the unit interval");

    const std::size_t originalCount = loaded.Objects().size();
    Check(!eg::DeserializeScene(R"({"format":"eg-engine-scene","version":1,"objects":[{"id":"2","id":"2"}]})", loaded, &error),
          "duplicate JSON keys are rejected");
    Check(loaded.Objects().size() == originalCount, "failed load leaves the previous scene unchanged");
    Check(!eg::DeserializeScene(R"({"format":"eg-engine-scene","version":99,"objects":[]})", loaded, &error),
          "unsupported scene format versions are rejected");

    eg::Scene versionFour;
    const std::string defaultMaterial =
        R"("material":{"baseColor":[0.28,0.62,0.92],"metallic":0,"roughness":0.5,"emissive":[0,0,0],"normalScale":1,"occlusionStrength":1,"albedoMap":"","normalMap":"","ormMap":"","roughnessMap":"","metallicMap":"","aoMap":"","emissiveMap":"","sourceFile":""})";
    const std::string versionFourDocument =
        R"({"format":"eg-engine-scene","version":4,"objects":[{"id":"11","type":"cube","name":"V4 Cube","parentId":"0","transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]},)" +
        defaultMaterial + "}] }";
    Check(eg::DeserializeScene(versionFourDocument, versionFour, &error) &&
          versionFour.Templates().empty() && versionFour.Objects()[0].templateId == 0,
          "version 4 scenes load with an empty library and no template links");

    const std::string spherePrototype =
        R"({"id":"1","templateId":"0","type":"sphere","name":"Sphere","parentId":"0","transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]},)" +
        defaultMaterial + "}";
    const std::string templateEntry =
        R"({"id":"41","name":"Sphere","prototype":)" + spherePrototype + "}";
    const std::string versionFiveDocument =
        R"({"format":"eg-engine-scene","version":5,"objects":[{"id":"7","templateId":"41","type":"sphere","name":"Sphere 1","parentId":"0","transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]},)" +
        defaultMaterial + R"(}],"templates":[)" + templateEntry + "]}";
    eg::Scene versionFive;
    Check(eg::DeserializeScene(versionFiveDocument, versionFive, &error) &&
          versionFive.Templates().size() == 1 && versionFive.Templates()[0].id == 41 &&
          versionFive.Objects()[0].templateId == 41,
          "version 5 scenes restore library masters and instance links");
    Check(versionFive.FindOrCreateTemplate(eg::ObjectType::Sphere) == 41,
          "loading a library reuses its default-shape master instead of duplicating it");
    Check(versionFive.FindOrCreateTemplate(eg::ObjectType::Cube) > 41,
          "template IDs allocated after a load never reuse loaded master IDs");

    eg::Scene missingTemplateTarget;
    missingTemplateTarget.AddObject(eg::ObjectType::Cube);
    const std::string missingTemplateDocument =
        R"({"format":"eg-engine-scene","version":5,"objects":[{"id":"7","templateId":"99","type":"sphere","name":"Orphan","parentId":"0","transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]},)" +
        defaultMaterial + R"(}],"templates":[]})";
    Check(!eg::DeserializeScene(missingTemplateDocument, missingTemplateTarget, &error) &&
          missingTemplateTarget.Objects().size() == 1 && missingTemplateTarget.Templates().empty(),
          "objects referencing a missing library template are rejected without touching the scene");

    const std::string duplicateTemplateDocument =
        R"({"format":"eg-engine-scene","version":5,"objects":[],"templates":[)" +
        templateEntry + "," + templateEntry + "]}";
    Check(!eg::DeserializeScene(duplicateTemplateDocument, missingTemplateTarget, &error) &&
          missingTemplateTarget.Objects().size() == 1,
          "duplicate library template IDs are rejected without touching the scene");

    eg::Scene monotonicTarget;
    for (int index = 0; index < 6; ++index) monotonicTarget.AddObject(eg::ObjectType::Cube);
    for (const eg::SceneObject& object : std::vector<eg::SceneObject>(monotonicTarget.Objects()))
        monotonicTarget.RemoveObject(object.id);
    Check(eg::DeserializeScene(R"({"format":"eg-engine-scene","version":1,"objects":[{"id":"3","type":"cube","name":"Small","transform":{"position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]}}]})",
                               monotonicTarget, &error) &&
          monotonicTarget.AddObject(eg::ObjectType::Sphere).id > 6,
          "object ID allocation stays monotonic across scene loads");

    const auto path = std::filesystem::temp_directory_path() / "eg-engine-scene-smoke.egscene";
    Check(eg::SaveScene(source, path, &error), "scene saves atomically to disk: " + error);
    eg::Scene fromFile;
    Check(eg::LoadScene(path, fromFile, &error), "scene loads from disk: " + error);
    Check(fromFile.Objects().size() == source.Objects().size(), "file round-trip preserves object count");
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

void TestInstanceTransformIndependence()
{
    eg::Scene scene;
    const std::uint64_t originalId = scene.AddObject(eg::ObjectType::Cube).id;
    eg::SceneObject* original = scene.FindObject(originalId);
    original->material.albedoMap = "brick.png";
    original->transform.rotation = {10.0F, 20.0F, 30.0F};
    original->transform.scale = {2.0F, 2.0F, 2.0F};
    original->transform.position = {1.0F, 0.0F, 0.0F};
    const std::uint64_t templateId = scene.FindOrCreateTemplate(*original);
    Check(templateId != 0, "instance independence fixture creates a master");
    // Mirror Add to Library: the original becomes a linked instance too.
    scene.FindObject(originalId)->templateId = templateId;
    const std::uint64_t instanceId = scene.Instantiate(templateId);
    Check(instanceId != 0, "instance independence fixture instantiates a copy");
    const eg::SceneObject* fresh = scene.FindObject(instanceId);
    Check(fresh->transform.rotation == eg::Vec3{10.0F, 20.0F, 30.0F} &&
              fresh->material.albedoMap == "brick.png",
          "new instances start from the master settings");

    // Transform edits are per-instance now: the editor makes no sync call
    // for them at all, so diverging transforms simply stay divergent.
    scene.FindObject(instanceId)->transform.rotation = {45.0F, 0.0F, 0.0F};
    scene.FindObject(instanceId)->transform.scale = {3.0F, 1.0F, 1.0F};
    scene.FindObject(instanceId)->transform.position = {5.0F, 5.0F, 5.0F};
    Check(scene.FindObject(originalId)->transform.rotation ==
              eg::Vec3{10.0F, 20.0F, 30.0F},
          "instance rotation edits do not leak to the original");

    // Material-only sync: material reaches master and original, every
    // transform stays where it was.
    scene.FindObject(instanceId)->material.albedoMap = "stone.png";
    Check(scene.SyncTemplateMaterialFromObject(instanceId),
          "material sync reports a linked instance");
    Check(scene.FindTemplate(templateId)->prototype.material.albedoMap == "stone.png",
          "master adopts the synced material");
    Check(scene.FindObject(originalId)->material.albedoMap == "stone.png",
          "sibling adopts the synced material");
    Check(scene.FindObject(originalId)->transform.rotation ==
              eg::Vec3{10.0F, 20.0F, 30.0F} &&
              scene.FindObject(originalId)->transform.scale ==
                  eg::Vec3{2.0F, 2.0F, 2.0F} &&
              scene.FindObject(originalId)->transform.position ==
                  eg::Vec3{1.0F, 0.0F, 0.0F},
          "material sync leaves sibling transforms alone");
    Check(scene.FindTemplate(templateId)->prototype.transform.rotation ==
              eg::Vec3{10.0F, 20.0F, 30.0F},
          "material sync leaves the master rotation alone");
    const std::uint64_t unlinkedId = scene.AddObject(eg::ObjectType::Cube).id;
    Check(!scene.SyncTemplateMaterialFromObject(unlinkedId),
          "material sync refuses unlinked objects");

    // The explicit full sync (Update Library Master) still publishes
    // rotation/scale everywhere, while positions stay per-instance.
    Check(scene.UpdateTemplateFromObject(instanceId),
          "full sync reports a linked instance");
    Check(scene.FindObject(originalId)->transform.rotation ==
              eg::Vec3{45.0F, 0.0F, 0.0F} &&
              scene.FindObject(originalId)->transform.scale ==
                  eg::Vec3{3.0F, 1.0F, 1.0F} &&
              scene.FindObject(originalId)->transform.position ==
                  eg::Vec3{1.0F, 0.0F, 0.0F},
          "full sync publishes rotation/scale but keeps positions");
    Check(scene.FindTemplate(templateId)->prototype.transform.rotation ==
              eg::Vec3{45.0F, 0.0F, 0.0F},
          "full sync updates the master rotation");
}

void TestLights()
{
    const auto nearlyVec = [](const eg::Vec3& a, const eg::Vec3& b,
                              const float tolerance) {
        return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance &&
            std::abs(a.z - b.z) <= tolerance;
    };
    const auto dot = [](const eg::Vec3& a, const eg::Vec3& b) {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    };

    // Euler <-> travel-direction round trips (project order X, then Y, then Z).
    const eg::Vec3 directions[] = {
        {0.0F, 0.0F, 1.0F}, {0.0F, 0.0F, -1.0F}, {1.0F, 0.0F, 0.0F},
        {0.0F, 1.0F, 0.0F}, {0.0F, -1.0F, 0.0F}, {0.3F, -0.7F, 0.65F}};
    for (const eg::Vec3& direction : directions) {
        const eg::Vec3 normalized =
            eg::NormalizeOr(direction, {0.0F, 0.0F, 1.0F});
        const eg::Vec3 roundTripped =
            eg::DirectionFromEulerDegrees(eg::EulerDegreesFromDirection(normalized));
        Check(nearlyVec(roundTripped, normalized, 1.0e-4F),
              "euler direction round-trips through the helper pair");
    }
    Check(nearlyVec(eg::NormalizeOr({0.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}),
                    {0.0F, 1.0F, 0.0F}, 1.0e-6F),
          "normalize falls back for zero vectors");

    // Directional light creation defaults.
    eg::Scene scene;
    const std::uint64_t firstLightId = scene.AddDirectionalLight();
    Check(firstLightId != 0, "directional light creation succeeds");
    const eg::SceneObject* firstLight = scene.FindObject(firstLightId);
    Check(firstLight != nullptr &&
              firstLight->type == eg::ObjectType::DirectionalLight,
          "directional light is a scene object of its type");
    Check(firstLight->transform.position == eg::Vec3{6.0F, 6.0F, 6.0F},
          "directional light starts at (6, 6, 6)");
    Check(firstLight->name.starts_with("Directional Light"),
          "directional light gets a distinct default name");
    const eg::Vec3 expectedTravel =
        eg::NormalizeOr({-1.0F, -1.0F, -1.0F}, {0.0F, 0.0F, 1.0F});
    Check(nearlyVec(eg::DirectionFromEulerDegrees(firstLight->transform.rotation),
                    expectedTravel, 1.0e-4F),
          "new directional light aims at the world origin");
    Check(firstLight->directionalLight.enabled &&
              firstLight->directionalLight.shadowsEnabled &&
              firstLight->directionalLight.shadowQuality == eg::ShadowQuality::Medium,
          "directional light defaults are enabled with medium shadows");
    Check(firstLight->castShadow && firstLight->receiveShadow,
          "shadow participation defaults to on");

    // Several directional lights may coexist, each with its own settings.
    const std::uint64_t secondLightId = scene.AddDirectionalLight();
    Check(secondLightId != 0 && secondLightId != firstLightId,
          "a second directional light can be added");
    eg::SceneObject* secondLight = scene.FindObject(secondLightId);
    secondLight->directionalLight.color = {1.0F, 0.5F, 0.25F};
    secondLight->directionalLight.intensity = 3.5F;
    secondLight->directionalLight.shadowQuality = eg::ShadowQuality::High;
    secondLight->directionalLight.shadowStrength = 0.4F;
    secondLight->directionalLight.shadowBias = 0.007F;
    const eg::DirectionalLight expectedSettings = secondLight->directionalLight;
    const std::uint64_t duplicateId = scene.DuplicateObject(secondLightId);
    Check(duplicateId != 0 && duplicateId != secondLightId,
          "duplicating a directional light succeeds");
    const eg::SceneObject* duplicate = scene.FindObject(duplicateId);
    Check(duplicate != nullptr &&
              duplicate->type == eg::ObjectType::DirectionalLight &&
              duplicate->directionalLight == expectedSettings,
          "duplicated directional light keeps its settings");

    // Hemisphere add/remove with never-reused IDs.
    const std::uint64_t hemi1 = scene.AddHemisphereLight();
    const std::uint64_t hemi2 = scene.AddHemisphereLight();
    Check(hemi1 != 0 && hemi2 > hemi1, "hemisphere IDs increase");
    Check(scene.FindHemisphereLight(hemi1)->name == "Hemisphere Light" &&
              scene.FindHemisphereLight(hemi2)->name == "Hemisphere Light 2",
          "hemisphere lights receive uniquified names");
    Check(scene.RemoveHemisphereLight(hemi1), "hemisphere light removal succeeds");
    Check(!scene.RemoveHemisphereLight(hemi1),
          "removing a missing hemisphere light fails");
    const std::uint64_t hemi3 = scene.AddHemisphereLight();
    Check(hemi3 > hemi2, "hemisphere IDs are never reused after removal");

    const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
    Check(scene.FindObject(cubeId)->castShadow &&
              scene.FindObject(cubeId)->receiveShadow,
          "new objects cast and receive shadows by default");

    // Hemisphere combine matches the straightforward per-light sum.
    {
        eg::Scene hemiScene;
        const std::uint64_t a = hemiScene.AddHemisphereLight();
        const std::uint64_t b = hemiScene.AddHemisphereLight();
        const std::uint64_t disabled = hemiScene.AddHemisphereLight();
        eg::HemisphereLight* first = hemiScene.FindHemisphereLight(a);
        first->skyColor = {0.8F, 0.6F, 0.4F};
        first->groundColor = {0.1F, 0.2F, 0.3F};
        first->intensity = 2.0F;
        first->up = eg::NormalizeOr({1.0F, 2.0F, 3.0F}, {0.0F, 1.0F, 0.0F});
        eg::HemisphereLight* second = hemiScene.FindHemisphereLight(b);
        second->skyColor = {0.2F, 0.3F, 0.9F};
        second->groundColor = {0.4F, 0.1F, 0.0F};
        second->intensity = 0.5F;
        second->up = {0.0F, -1.0F, 0.0F};
        hemiScene.FindHemisphereLight(disabled)->enabled = false;

        const eg::HemisphereAmbient combined =
            eg::CombineHemisphereLights(hemiScene.HemisphereLights());
        std::uint32_t state = 12345;
        const auto nextUnit = [&state]() {
            state = state * 1664525U + 1013904223U;
            return static_cast<float>(state >> 8) / 16777216.0F;
        };
        for (int sample = 0; sample < 64; ++sample) {
            const eg::Vec3 normal = eg::NormalizeOr(
                {nextUnit() * 2.0F - 1.0F, nextUnit() * 2.0F - 1.0F,
                 nextUnit() * 2.0F - 1.0F},
                {0.0F, 1.0F, 0.0F});
            eg::Vec3 expected{};
            for (const eg::HemisphereLight& light : hemiScene.HemisphereLights()) {
                if (!light.enabled)
                    continue;
                const float blend = 0.5F + 0.5F * dot(normal, light.up);
                expected.x += light.intensity *
                    (light.groundColor.x +
                     (light.skyColor.x - light.groundColor.x) * blend);
                expected.y += light.intensity *
                    (light.groundColor.y +
                     (light.skyColor.y - light.groundColor.y) * blend);
                expected.z += light.intensity *
                    (light.groundColor.z +
                     (light.skyColor.z - light.groundColor.z) * blend);
            }
            const eg::Vec3 actual{
                combined.termA.x + combined.columnX.x * normal.x +
                    combined.columnY.x * normal.y + combined.columnZ.x * normal.z,
                combined.termA.y + combined.columnX.y * normal.x +
                    combined.columnY.y * normal.y + combined.columnZ.y * normal.z,
                combined.termA.z + combined.columnX.z * normal.x +
                    combined.columnY.z * normal.y + combined.columnZ.z * normal.z};
            Check(nearlyVec(actual, expected, 1.0e-4F),
                  "hemisphere combine matches the per-light sum");
        }
        const eg::HemisphereAmbient empty = eg::CombineHemisphereLights({});
        Check(empty.termA == eg::Vec3{} && empty.columnX == eg::Vec3{},
              "empty hemisphere combine is zero");
    }

    // Shadow camera fitting.
    {
        const eg::Vec3 travel =
            eg::NormalizeOr({0.3F, -1.0F, 0.2F}, {0.0F, -1.0F, 0.0F});
        const eg::ShadowCameraFit fit = eg::FitShadowCamera(
            {-5.0F, -1.0F, -5.0F}, {5.0F, 2.0F, 5.0F}, travel, 1024);
        for (int corner = 0; corner < 8; ++corner) {
            const eg::Vec3 point{corner & 1 ? 5.0F : -5.0F, corner & 2 ? 2.0F : -1.0F,
                                 corner & 4 ? 5.0F : -5.0F};
            const eg::Vec3 relative{point.x - fit.center.x, point.y - fit.center.y,
                                    point.z - fit.center.z};
            Check(std::abs(dot(relative, fit.right)) <= fit.halfWidth + 1.0e-3F &&
                      std::abs(dot(relative, fit.up)) <= fit.halfHeight + 1.0e-3F,
                  "shadow camera covers every caster bound");
        }
        const eg::ShadowCameraFit tiny =
            eg::FitShadowCamera({2.0F, 2.0F, 2.0F}, {2.0F, 2.0F, 2.0F}, travel, 512);
        Check(tiny.halfWidth >= 0.5F && tiny.halfHeight >= 0.5F &&
                  tiny.farZ > tiny.nearZ,
              "shadow fit respects the minimum extent");
        Check(eg::ShadowMapSize(eg::ShadowQuality::Low) == 512 &&
                  eg::ShadowMapSize(eg::ShadowQuality::Medium) == 1024 &&
                  eg::ShadowMapSize(eg::ShadowQuality::High) == 2048,
              "shadow quality map sizes are 512/1024/2048");

        const eg::ShadowCameraFit base = eg::FitShadowCamera(
            {-5.0F, -1.0F, -5.0F}, {5.0F, 2.0F, 5.0F}, travel, 1024);
        const float texel = 2.0F * base.halfWidth / 1024.0F;
        const float shift = texel * 0.1F;
        const eg::Vec3 shiftedMin{-5.0F + base.right.x * shift,
                                  -1.0F + base.right.y * shift,
                                  -5.0F + base.right.z * shift};
        const eg::Vec3 shiftedMax{5.0F + base.right.x * shift,
                                  2.0F + base.right.y * shift,
                                  5.0F + base.right.z * shift};
        const eg::ShadowCameraFit shifted =
            eg::FitShadowCamera(shiftedMin, shiftedMax, travel, 1024);
        const float rightDiff =
            std::abs(dot(shifted.center, base.right) - dot(base.center, base.right));
        const float upDiff =
            std::abs(dot(shifted.center, base.up) - dot(base.center, base.up));
        Check((rightDiff <= 1.0e-4F || std::abs(rightDiff - texel) <= 1.0e-3F) &&
                  upDiff <= 1.0e-4F,
              "shadow fit center stays texel-snapped under tiny shifts");
    }

    // Shadow cache keys.
    {
        eg::Scene keyScene;
        const std::uint64_t casterId = keyScene.AddObject(eg::ObjectType::Cube).id;
        const std::uint64_t bystanderId = keyScene.AddObject(eg::ObjectType::Cube).id;
        keyScene.FindObject(bystanderId)->castShadow = false;
        const std::uint64_t lightA = keyScene.AddDirectionalLight();
        const std::uint64_t lightB = keyScene.AddDirectionalLight();
        const auto keys1 = eg::BuildDirectionalShadowKeys(keyScene);
        Check(keys1.size() == 2, "one shadow key per directional light");
        Check(keys1[0].casters.size() == 1 && keys1[0].casters[0].id == casterId,
              "shadow keys list casters only");

        keyScene.FindObject(bystanderId)->transform.position = {9.0F, 9.0F, 9.0F};
        Check(eg::BuildDirectionalShadowKeys(keyScene) == keys1,
              "moving a non-caster keeps shadow keys");
        keyScene.FindObject(casterId)->transform.position = {1.0F, 0.0F, 0.0F};
        Check(!(eg::BuildDirectionalShadowKeys(keyScene) == keys1),
              "moving a caster changes shadow keys");

        const auto keys2 = eg::BuildDirectionalShadowKeys(keyScene);
        keyScene.FindObject(lightA)->directionalLight.shadowStrength = 0.3F;
        keyScene.FindObject(lightA)->directionalLight.shadowBias = 0.01F;
        keyScene.FindObject(casterId)->receiveShadow = false;
        Check(eg::BuildDirectionalShadowKeys(keyScene) == keys2,
              "sampling-only settings keep shadow keys");

        keyScene.FindObject(lightA)->transform.rotation.x += 5.0F;
        Check(!(eg::BuildDirectionalShadowKeys(keyScene) == keys2),
              "rotating a light changes its shadow key");
        const auto keys3 = eg::BuildDirectionalShadowKeys(keyScene);
        keyScene.FindObject(lightB)->directionalLight.shadowQuality =
            eg::ShadowQuality::Low;
        Check(!(eg::BuildDirectionalShadowKeys(keyScene) == keys3),
              "changing shadow quality changes its key");

        keyScene.FindObject(casterId)->castShadow = false;
        keyScene.FindObject(lightA)->directionalLight.shadowsEnabled = false;
        const auto keys4 = eg::BuildDirectionalShadowKeys(keyScene);
        Check(keys4.size() == 1 && keys4[0].lightObjectId == lightB &&
                  keys4[0].casters.empty(),
              "shadow key set tracks casters and shadow toggles");
    }

    // Save/load round trip with lights (several directional lights, custom
    // hemisphere lights, object shadow flags).
    {
        eg::Scene source;
        const std::uint64_t sourceCube = source.AddObject(eg::ObjectType::Cube).id;
        source.FindObject(sourceCube)->castShadow = false;
        source.FindObject(sourceCube)->receiveShadow = false;
        const std::uint64_t dirA = source.AddDirectionalLight();
        const std::uint64_t dirB = source.AddDirectionalLight();
        eg::DirectionalLight settingsA;
        settingsA.color = {1.0F, 0.5F, 0.25F};
        settingsA.intensity = 3.25F;
        settingsA.shadowQuality = eg::ShadowQuality::High;
        settingsA.shadowStrength = 0.4F;
        settingsA.shadowBias = 0.007F;
        source.FindObject(dirA)->directionalLight = settingsA;
        source.FindObject(dirB)->directionalLight.shadowsEnabled = false;
        source.FindObject(dirB)->directionalLight.intensity = 0.75F;
        source.FindObject(dirB)->directionalLight.shadowQuality =
            eg::ShadowQuality::Low;
        source.FindObject(dirB)->transform.rotation = {10.0F, 20.0F, 30.0F};
        const std::uint64_t hemiA = source.AddHemisphereLight();
        const std::uint64_t hemiB = source.AddHemisphereLight();
        eg::HemisphereLight* firstHemi = source.FindHemisphereLight(hemiA);
        firstHemi->skyColor = {0.9F, 0.8F, 0.7F};
        firstHemi->groundColor = {0.05F, 0.06F, 0.07F};
        firstHemi->intensity = 2.5F;
        firstHemi->up = {1.0F, 2.0F, 3.0F};
        source.FindHemisphereLight(hemiB)->enabled = false;

        std::string encoded;
        std::string error;
        Check(eg::SerializeScene(source, encoded, &error),
              "scene with lights serializes: " + error);
        Check(encoded.find("\"hemisphereLights\"") != std::string::npos,
              "serialized scene carries hemisphere lights");
        eg::Scene loaded;
        Check(eg::DeserializeScene(encoded, loaded, &error),
              "scene with lights deserializes: " + error);
        const eg::SceneObject* loadedCube = loaded.FindObject(sourceCube);
        Check(loadedCube != nullptr && !loadedCube->castShadow &&
                  !loadedCube->receiveShadow,
              "object shadow flags round-trip");
        const eg::SceneObject* loadedDirA = loaded.FindObject(dirA);
        Check(loadedDirA != nullptr &&
                  loadedDirA->type == eg::ObjectType::DirectionalLight &&
                  nearlyVec(loadedDirA->directionalLight.color, settingsA.color,
                            1.0e-5F) &&
                  NearlyEqual(loadedDirA->directionalLight.intensity,
                              settingsA.intensity) &&
                  loadedDirA->directionalLight.shadowQuality ==
                      settingsA.shadowQuality &&
                  NearlyEqual(loadedDirA->directionalLight.shadowStrength,
                              settingsA.shadowStrength) &&
                  NearlyEqual(loadedDirA->directionalLight.shadowBias,
                              settingsA.shadowBias),
              "directional settings round-trip");
        const eg::SceneObject* loadedDirB = loaded.FindObject(dirB);
        Check(loadedDirB != nullptr && !loadedDirB->directionalLight.shadowsEnabled &&
                  NearlyEqual(loadedDirB->directionalLight.intensity, 0.75F) &&
                  loadedDirB->directionalLight.shadowQuality ==
                      eg::ShadowQuality::Low &&
                  nearlyVec(loadedDirB->transform.rotation, {10.0F, 20.0F, 30.0F},
                            1.0e-5F),
              "second directional light round-trips with its own settings");
        Check(loaded.HemisphereLights().size() == 2,
              "hemisphere lights round-trip");
        const eg::HemisphereLight* loadedHemiA = loaded.FindHemisphereLight(hemiA);
        Check(loadedHemiA != nullptr &&
                  nearlyVec(loadedHemiA->skyColor, {0.9F, 0.8F, 0.7F}, 1.0e-5F) &&
                  nearlyVec(loadedHemiA->groundColor, {0.05F, 0.06F, 0.07F},
                            1.0e-5F) &&
                  NearlyEqual(loadedHemiA->intensity, 2.5F) &&
                  nearlyVec(loadedHemiA->up, {1.0F, 2.0F, 3.0F}, 1.0e-5F),
              "hemisphere settings round-trip");
        const eg::HemisphereLight* loadedHemiB = loaded.FindHemisphereLight(hemiB);
        Check(loadedHemiB != nullptr && !loadedHemiB->enabled,
              "disabled hemisphere light round-trips");

        // The same bytes labeled version 7 load with defaults for the new
        // fields (flags on, no hemisphere lights).
        std::string asVersion7 = encoded;
        const std::string_view currentVersion = "\"version\": 21";
        if (const std::size_t at = asVersion7.find(currentVersion); at != std::string::npos)
            asVersion7.replace(at, currentVersion.size(), "\"version\": 7");
        eg::Scene legacy;
        Check(eg::DeserializeScene(asVersion7, legacy, &error),
              "version 7 documents still load: " + error);
        Check(legacy.HemisphereLights().empty() &&
                  legacy.FindObject(sourceCube) != nullptr &&
                  legacy.FindObject(sourceCube)->castShadow,
              "version 7 documents keep light defaults");
    }

    // Undo/redo cover lights through snapshots and object edits.
    {
        eg::Scene scene;
        scene.AddObject(eg::ObjectType::Cube);
        eg::editor::EditorHistory history;
        const eg::editor::SceneSnapshot before = {scene.Objects(),
                                                  scene.HemisphereLights(), scene.Events()};
        const std::uint64_t lightId = scene.AddDirectionalLight();
        const std::uint64_t hemiId = scene.AddHemisphereLight();
        if (eg::HemisphereLight* hemi = scene.FindHemisphereLight(hemiId))
            hemi->intensity = 3.0F;
        history.PushSceneSnapshot(before,
                                  {scene.Objects(), scene.HemisphereLights()});
        Check(history.Undo(scene) && scene.FindObject(lightId) == nullptr &&
                  scene.HemisphereLights().empty(),
              "snapshot undo removes added lights");
        Check(history.Redo(scene) && scene.FindObject(lightId) != nullptr &&
                  scene.FindHemisphereLight(hemiId) != nullptr &&
                  NearlyEqual(scene.FindHemisphereLight(hemiId)->intensity, 3.0F),
              "snapshot redo restores added lights with settings");

        const eg::SceneObject beforeEdit = *scene.FindObject(lightId);
        eg::SceneObject* edited = scene.FindObject(lightId);
        edited->directionalLight.color = {0.2F, 0.4F, 0.6F};
        edited->castShadow = false;
        history.PushObjectEdit(beforeEdit, *edited);
        Check(history.Undo(scene) &&
                  scene.FindObject(lightId)->directionalLight.color ==
                      beforeEdit.directionalLight.color &&
                  scene.FindObject(lightId)->castShadow,
              "object edit undo restores light settings and flags");
        Check(history.Redo(scene) &&
                  scene.FindObject(lightId)->directionalLight.color.x == 0.2F &&
                  !scene.FindObject(lightId)->castShadow,
              "object edit redo reapplies light settings and flags");
    }
}

void TestProjectSystem()
{
    // Non-ASCII fixture names written as UTF-8 hex escapes so the source
    // stays ASCII-only (MSVC reads narrow literals in the system code page
    // without /utf-8): Arabic for "my project", "the main scene", "test".
    const std::string arabicProjectName = "\xD9\x85\xD8\xB4\xD8\xB1\xD9\x88\xD8\xB9\xD9\x8A";
    const std::string arabicSceneName =
        "\xD8\xA7\xD9\x84\xD9\x85\xD8\xB4\xD9\x87\xD8\xAF \xD8\xA7\xD9\x84\xD8\xB1\xD8\xA6\xD9\x8A\xD8\xB3\xD9\x8A";
    const std::string arabicTestWord = "\xD8\xA7\xD8\xAE\xD8\xAA\xD8\xA8\xD8\xA7\xD8\xB1";

    const auto normalized = [](const std::string_view path) {
        const auto result = eg::NormalizeProjectRelativePath(path);
        return result.has_value() ? *result : std::string{"<invalid>"};
    };
    Check(normalized("scenes/Main.egscene") == "scenes/Main.egscene",
          "project paths keep their normalized form");
    Check(normalized("scenes\\Main.egscene") == "scenes/Main.egscene",
          "backslashes become forward slashes");
    Check(normalized("./scenes/./Main.egscene") == "scenes/Main.egscene",
          "dot segments are removed");
    Check(normalized("scenes/sub/../Main.egscene") == "scenes/Main.egscene",
          "dot-dot inside the root resolves");
    Check(normalized("a/b/../../c.egscene") == "c.egscene",
          "dot-dot at the root boundary resolves");
    Check(!eg::NormalizeProjectRelativePath("").has_value(), "empty paths are rejected");
    Check(!eg::NormalizeProjectRelativePath(".").has_value(), "the bare dot is rejected");
    Check(!eg::NormalizeProjectRelativePath("..").has_value(), "the bare dot-dot is rejected");
    Check(!eg::NormalizeProjectRelativePath("../escape.egscene").has_value(),
          "paths escaping the root are rejected");
    Check(!eg::NormalizeProjectRelativePath("a/../../escape.egscene").has_value(),
          "paths escaping after a descent are rejected");
    Check(!eg::NormalizeProjectRelativePath("/absolute.egscene").has_value(),
          "rooted paths are rejected");
    Check(!eg::NormalizeProjectRelativePath("\\absolute.egscene").has_value(),
          "backslash-rooted paths are rejected");
    Check(!eg::NormalizeProjectRelativePath("C:/escape.egscene").has_value(),
          "drive paths are rejected");
    Check(!eg::NormalizeProjectRelativePath("C:\\escape.egscene").has_value(),
          "drive backslash paths are rejected");
    Check(!eg::NormalizeProjectRelativePath("//server/share/file.egscene").has_value(),
          "UNC paths are rejected");
    Check(normalized("scenes/" + arabicSceneName + ".egscene") ==
              "scenes/" + arabicSceneName + ".egscene",
          "non-ASCII scene names survive normalization");

    Check(eg::IsSafeProjectFileName("MyGame"), "plain names are safe file names");
    Check(eg::IsSafeProjectFileName("My Game"), "spaces inside a name are fine");
    Check(eg::IsSafeProjectFileName(arabicProjectName), "non-ASCII names are safe file names");
    Check(eg::IsSafeProjectFileName("console"), "names starting with a reserved word are fine");
    Check(!eg::IsSafeProjectFileName(""), "empty names are unsafe");
    Check(!eg::IsSafeProjectFileName(" "), "blank names are unsafe");
    Check(!eg::IsSafeProjectFileName("."), "dot names are unsafe");
    Check(!eg::IsSafeProjectFileName(".."), "dot-dot names are unsafe");
    Check(!eg::IsSafeProjectFileName("a/b"), "separators are unsafe in a file name");
    Check(!eg::IsSafeProjectFileName("a\\b"), "backslash separators are unsafe in a file name");
    Check(!eg::IsSafeProjectFileName("a:b"), "colons are unsafe in a file name");
    Check(!eg::IsSafeProjectFileName("a*b"), "asterisks are unsafe in a file name");
    Check(!eg::IsSafeProjectFileName("CON"), "reserved device names are unsafe");
    Check(!eg::IsSafeProjectFileName("con.txt"), "reserved device names stay unsafe with extensions");
    Check(!eg::IsSafeProjectFileName("COM1"), "reserved port names are unsafe");
    Check(!eg::IsSafeProjectFileName("name."), "trailing dots are unsafe");
    Check(!eg::IsSafeProjectFileName("name "), "trailing spaces are unsafe");

    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "eg_project_path_test";
    const auto resolved = eg::ResolveProjectPath(root, "scenes/Main.egscene");
    Check(resolved.has_value(), "valid relative paths resolve against the root");
    Check(eg::PathToUtf8(*resolved) == eg::PathToUtf8(root / "scenes" / "Main.egscene"),
          "resolved paths are root-joined");
    Check(!eg::ResolveProjectPath(root, "../escape.egscene").has_value(),
          "escaping relative paths do not resolve");
    const auto relative = eg::MakeProjectRelativePath(root, root / "scenes" / "Main.egscene");
    Check(relative.has_value() && *relative == "scenes/Main.egscene",
          "absolute paths inside the root become project-relative");
    Check(!eg::MakeProjectRelativePath(root, root).has_value(),
          "the root itself has no relative form");
    const std::filesystem::path outside =
        std::filesystem::temp_directory_path() / "eg_project_outside_test" / "file.egscene";
    Check(!eg::MakeProjectRelativePath(root, outside).has_value(),
          "paths outside the root are refused");
    Check(eg::IsPathInsideDirectory(root, root / "a" / "b"),
          "descendant paths are inside the directory");
    Check(eg::IsPathInsideDirectory(root, root), "the directory itself counts as inside");
    Check(!eg::IsPathInsideDirectory(root, outside), "sibling paths are outside the directory");

    std::string error;
    eg::Scene firstProjectScene;
    firstProjectScene.AddObject(eg::ObjectType::Cube);
    std::string firstSceneDocument;
    Check(eg::SerializeScene(firstProjectScene, firstSceneDocument, &error),
          "the first project scene serializes: " + error);
    std::string secondSceneDocument;
    Check(eg::SerializeScene(eg::Scene{}, secondSceneDocument, &error),
          "the second project scene serializes: " + error);

    eg::Project project;
    project.name = "MyGame";
    project.engineVersion = "0.1.0";
    project.created = "2026-12-13T10:00:00Z";
    project.modified = "2026-12-13T10:05:00Z";
    project.activeScene = 1;
    project.scenes = {{"Main", firstSceneDocument, {}}, {"Level 2", secondSceneDocument, {}}};
    std::string encoded;
    Check(eg::SerializeProject(project, encoded, &error),
          "project manifest serializes: " + error);
    Check(encoded.find("\"format\": \"egproject\"") != std::string::npos,
          "manifest carries the egproject format tag");
    Check(encoded.find("\"formatVersion\": 2") != std::string::npos,
          "manifest is written as format version 2");
    Check(encoded.find("\"activeScene\": 1") != std::string::npos,
          "manifest records the active scene index");
    eg::Project decoded;
    Check(eg::DeserializeProject(encoded, decoded, &error),
          "project manifest deserializes: " + error);
    Check(decoded.name == project.name && decoded.engineVersion == project.engineVersion &&
              decoded.created == project.created && decoded.modified == project.modified &&
              decoded.activeScene == project.activeScene &&
              decoded.scenes.size() == project.scenes.size(),
          "manifest round trip preserves the project fields");
    Check(decoded.scenes[0].name == "Main" && decoded.scenes[1].name == "Level 2" &&
              decoded.scenes[0].document == firstSceneDocument &&
              decoded.scenes[1].document == secondSceneDocument,
          "manifest round trip preserves every scene document");
    eg::Scene decodedScene;
    Check(eg::DeserializeScene(decoded.scenes[0].document, decodedScene, &error) &&
              decodedScene.Objects().size() == 1,
          "an embedded scene document loads back as a scene: " + error);

    std::string discarded;
    eg::Project duplicateNames = project;
    duplicateNames.scenes[1].name = "Main";
    Check(!eg::SerializeProject(duplicateNames, discarded, &error),
          "duplicate scene names refuse to save");
    eg::Project emptyDocument = project;
    emptyDocument.scenes[0].document.clear();
    Check(!eg::SerializeProject(emptyDocument, discarded, &error),
          "a scene without a document refuses to save");
    eg::Project badActive = project;
    badActive.activeScene = 5;
    Check(!eg::SerializeProject(badActive, discarded, &error),
          "an out-of-range active scene refuses to save");

    eg::Project fallback;
    fallback.name = "FallbackName";
    Check(fallback.DisplayName() == "FallbackName", "the name field is the display-name fallback");

    eg::Project colliding;
    colliding.extensionFields["name"] = "\"evil\"";
    Check(!eg::SerializeProject(colliding, discarded, &error),
          "extension fields may not shadow known keys");

    const std::string withFutureKeys =
        R"({"format":"egproject","formatVersion":2,"name":"Future","activeScene":0,"scenes":[{"name":"Main","document":"{\"version\":9}"}],"futurePhysics":{"gravity":[0,-9.8,0]},"experimentalFlag":true,"buildNumber":42})";
    eg::Project future;
    Check(eg::DeserializeProject(withFutureKeys, future, &error),
          "unknown manifest keys do not block loading: " + error);
    Check(future.extensionFields.size() == 3U, "unknown keys are kept aside for later");
    std::string futureEncoded;
    Check(eg::SerializeProject(future, futureEncoded, &error),
          "manifest with unknown keys re-serializes: " + error);
    Check(futureEncoded.find("\"futurePhysics\"") != std::string::npos &&
              futureEncoded.find("-9.8") != std::string::npos &&
              futureEncoded.find("\"experimentalFlag\": true") != std::string::npos &&
              futureEncoded.find("\"buildNumber\": 42") != std::string::npos,
          "unknown keys survive a round trip verbatim");
    eg::Project futureAgain;
    Check(eg::DeserializeProject(futureEncoded, futureAgain, &error) &&
              futureAgain.extensionFields.size() == 3U,
          "preserved unknown keys stay preserved on the second round trip");

    // Version 1 manifests list scene files by path; the reader turns them
    // into uniquely named legacy entries that LoadProject resolves.
    const std::string legacyManifest =
        R"({"format":"egproject","formatVersion":1,"name":"Old","scenes":["scenes/A/Main.egscene","scenes/B/Main.egscene"],"startupScene":"scenes/B/Main.egscene"})";
    eg::Project legacy;
    Check(eg::DeserializeProject(legacyManifest, legacy, &error),
          "version 1 manifests stay readable: " + error);
    Check(legacy.scenes.size() == 2 && legacy.scenes[0].name == "Main" &&
              legacy.scenes[1].name == "Main 2" && legacy.activeScene == 1 &&
              legacy.scenes[0].legacyPath == "scenes/A/Main.egscene",
          "version 1 scene paths become uniquely named legacy entries");

    eg::Project rejected;
    Check(!eg::DeserializeProject(R"({"format":"egproject","formatVersion":3,"scenes":[]})",
                                  rejected, &error) &&
              error.find("newer") != std::string::npos,
          "newer manifest versions are refused with a clear message");
    Check(!eg::DeserializeProject("{", rejected, &error), "truncated JSON is rejected");
    Check(!eg::DeserializeProject("[]", rejected, &error), "a non-object manifest is rejected");
    Check(!eg::DeserializeProject(R"({"format":"other","formatVersion":1})", rejected, &error),
          "a wrong format tag is rejected");
    Check(!eg::DeserializeProject(R"({"format":"egproject"})", rejected, &error),
          "a missing formatVersion is rejected");
    Check(!eg::DeserializeProject(R"({"format":"egproject","formatVersion":1.5})", rejected,
                                  &error),
          "a fractional formatVersion is rejected");
    Check(!eg::DeserializeProject(R"({"format":"egproject","formatVersion":1} trailing)",
                                  rejected, &error),
          "trailing garbage after the document is rejected");
    Check(!eg::DeserializeProject(
              R"({"format":"egproject","formatVersion":1,"scenes":"scenes/Main.egscene"})",
              rejected, &error),
          "version 1 scenes must be an array");
    Check(!eg::DeserializeProject(R"({"format":"egproject","formatVersion":1,"scenes":["C:/evil.egscene"]})",
                                  rejected, &error),
          "absolute scene paths are rejected");
    Check(!eg::DeserializeProject(
              R"({"format":"egproject","formatVersion":1,"scenes":["../evil.egscene"]})",
              rejected, &error),
          "escaping scene paths are rejected");
    Check(!eg::DeserializeProject(
              R"({"format":"egproject","formatVersion":1,"scenes":["scenes/A.egscene","scenes/./A.egscene"]})",
              rejected, &error),
          "duplicate scenes after normalization are rejected");
    Check(!eg::DeserializeProject(
              R"({"format":"egproject","formatVersion":1,"scenes":["scenes/A.egscene"],"startupScene":"scenes/B.egscene"})",
              rejected, &error),
          "the startup scene must be listed in scenes");
    Check(!eg::DeserializeProject(
              R"({"format":"egproject","formatVersion":2,"scenes":["scenes/A.egscene"]})",
              rejected, &error),
          "version 2 scene entries must be objects");
    Check(!eg::DeserializeProject(
              R"({"format":"egproject","formatVersion":2,"scenes":[{"name":"Main"}]})",
              rejected, &error),
          "a version 2 scene entry needs a document");
    Check(!eg::DeserializeProject(
              R"({"format":"egproject","formatVersion":2,"scenes":[{"name":"Main","document":"{}"},{"name":"Main","document":"{}"}]})",
              rejected, &error),
          "version 2 scene names must be unique");
    Check(!eg::DeserializeProject(
              R"({"format":"egproject","formatVersion":2,"activeScene":3,"scenes":[{"name":"Main","document":"{}"}]})",
              rejected, &error),
          "the active scene must be inside the scene list");

    const std::filesystem::path projectDir =
        std::filesystem::temp_directory_path() / eg::Utf8Path("eg_project_" + arabicTestWord);
    std::error_code ignored;
    std::filesystem::remove_all(projectDir, ignored);
    ignored.clear();
    std::filesystem::create_directories(projectDir, ignored);
    Check(!ignored, "a non-ASCII project folder can be created");

    eg::Project onDisk;
    onDisk.manifestPath = projectDir / eg::Utf8Path(arabicProjectName + ".egproj");
    onDisk.name = arabicProjectName;
    onDisk.engineVersion = "0.1.0";
    onDisk.created = "2026-12-13T10:00:00Z";
    onDisk.modified = "2026-12-13T10:00:00Z";
    onDisk.activeScene = 0;
    onDisk.scenes = {{arabicSceneName, secondSceneDocument, {}}};
    Check(eg::SaveProject(onDisk, &error), "a project with non-ASCII names saves: " + error);
    Check(std::filesystem::exists(onDisk.manifestPath), "the manifest file was created");

    eg::Project loaded;
    Check(eg::LoadProject(onDisk.manifestPath, loaded, &error),
          "a project with non-ASCII names loads: " + error);
    Check(loaded.scenes.size() == 1 && loaded.scenes[0].name == arabicSceneName &&
              loaded.scenes[0].document == secondSceneDocument &&
              loaded.activeScene == onDisk.activeScene,
          "non-ASCII scene names and documents survive the file round trip");
    Check(loaded.DisplayName() == arabicProjectName,
          "the display name comes from the manifest file name");
    Check(eg::PathToUtf8(loaded.rootPath) == eg::PathToUtf8(projectDir),
          "the root path is the manifest folder");

    onDisk.modified = "2026-12-13T11:00:00Z";
    Check(eg::SaveProject(onDisk, &error), "the project saves a second time: " + error);
    std::filesystem::path backupPath = onDisk.manifestPath;
    backupPath += ".bak";
    Check(std::filesystem::exists(backupPath), "the previous manifest is kept as .bak");
    std::ifstream backupStream(backupPath, std::ios::binary);
    const std::string backupText((std::istreambuf_iterator<char>(backupStream)),
                                 std::istreambuf_iterator<char>());
    Check(backupText.find("2026-12-13T10:00:00Z") != std::string::npos &&
              backupText.find("2026-12-13T11:00:00Z") == std::string::npos,
          ".bak holds the previous manifest, not the new one");
    std::filesystem::path temporaryPath = onDisk.manifestPath;
    temporaryPath += ".tmp";
    Check(!std::filesystem::exists(temporaryPath), "no temporary file is left behind after saving");

    eg::Project invalid = onDisk;
    invalid.scenes[0].name.clear();
    Check(!eg::SaveProject(invalid, &error), "an invalid project refuses to save");
    eg::Project afterFailure;
    Check(eg::LoadProject(onDisk.manifestPath, afterFailure, &error) &&
              afterFailure.modified == "2026-12-13T11:00:00Z",
          "a failed save leaves the previous manifest intact");

    eg::Project missing;
    Check(!eg::LoadProject(projectDir / "does-not-exist.egproj", missing, &error),
          "loading a missing manifest fails cleanly");

    // Version 1 projects migrate on load: scene files listed by path are
    // read into the project, scene-relative paths are rebased to the project
    // root, and the next save writes version 2.
    const std::filesystem::path legacyDir = projectDir.parent_path() / "eg_project_legacy";
    std::filesystem::remove_all(legacyDir, ignored);
    std::filesystem::create_directories(legacyDir / "scenes", ignored);
    eg::Scene legacyScene;
    const std::uint64_t migratedCubeId = legacyScene.AddObject(eg::ObjectType::Cube).id;
    legacyScene.FindObject(migratedCubeId)->material.albedoMap =
        "../assets/models/textures/brick.png";
    std::string legacySceneText;
    Check(eg::SerializeScene(legacyScene, legacySceneText, &error),
          "the legacy scene serializes: " + error);
    const std::size_t legacyVersionTag = legacySceneText.find("\"version\": 21");
    Check(legacyVersionTag != std::string::npos, "the legacy scene has a version tag");
    legacySceneText.replace(legacyVersionTag, std::string("\"version\": 21").size(),
                            "\"version\": 8");
    {
        std::ofstream sceneFile(legacyDir / "scenes" / "Main.egscene", std::ios::binary);
        sceneFile << legacySceneText;
        std::ofstream manifestFile(legacyDir / "OldGame.egproj", std::ios::binary);
        manifestFile << R"({"format":"egproject","formatVersion":1,"name":"OldGame","scenes":["scenes/Main.egscene"],"startupScene":"scenes/Main.egscene"})";
    }
    eg::Project migrated;
    Check(eg::LoadProject(legacyDir / "OldGame.egproj", migrated, &error),
          "a version 1 project loads and migrates: " + error);
    Check(migrated.scenes.size() == 1 && migrated.scenes[0].legacyPath.empty() &&
              migrated.scenes[0].name == "Main" && migrated.activeScene == 0,
          "the legacy scene file is read into the project");
    eg::Scene migratedScene;
    Check(eg::DeserializeScene(migrated.scenes[0].document, migratedScene, &error) &&
              migratedScene.Objects()[0].material.albedoMap ==
                  "assets/models/textures/brick.png",
          "legacy scene-relative paths are rebased to the project root: " + error);
    std::string migratedEncoded;
    Check(eg::SerializeProject(migrated, migratedEncoded, &error) &&
              migratedEncoded.find("\"formatVersion\": 2") != std::string::npos,
          "a migrated project writes version 2");
    std::filesystem::remove_all(legacyDir, ignored);
    std::filesystem::remove_all(projectDir, ignored);

    // Scene format v12: current scenes write version 12, while a version 8
    // document loads unchanged and re-saves to v11 with identical content.
    // The serializer stores paths verbatim; resolving them against the
    // project root instead of the scene file is done by project-aware
    // callers.
    eg::Scene versionSource;
    const std::uint64_t cubeId = versionSource.AddObject(eg::ObjectType::Cube).id;
    eg::SceneObject* cube = versionSource.FindObject(cubeId);
    cube->material.albedoMap = "assets/models/textures/brick.png";
    const std::uint64_t masterId = versionSource.FindOrCreateTemplate(*cube);
    cube->templateId = masterId;
    const std::uint64_t lightId = versionSource.AddDirectionalLight();
    eg::SceneObject* sun = versionSource.FindObject(lightId);
    sun->directionalLight.intensity = 2.5F;
    sun->castShadow = false;

    std::string versionEleven;
    Check(eg::SerializeScene(versionSource, versionEleven, &error),
          "scene serializes for the version 12 test: " + error);
    Check(versionEleven.find("\"version\": 21") != std::string::npos,
          "scenes are written as format version 12");

    std::string versionEight = versionEleven;
    const std::size_t versionTag = versionEight.find("\"version\": 21");
    Check(versionTag != std::string::npos, "the version 12 tag is present to forge a v8 twin");
    versionEight.replace(versionTag, std::string("\"version\": 21").size(), "\"version\": 8");

    eg::Scene fromLegacy;
    Check(eg::DeserializeScene(versionEight, fromLegacy, &error),
          "version 8 scenes remain loadable: " + error);
    std::string resaved;
    Check(eg::SerializeScene(fromLegacy, resaved, &error),
          "a legacy scene re-saves cleanly: " + error);
    Check(resaved.find("\"version\": 21") != std::string::npos,
          "legacy scenes are rewritten as version 12 on save");
    Check(resaved == versionEleven,
          "legacy load then save reproduces the original document exactly");

    eg::Scene reloaded;
    Check(eg::DeserializeScene(resaved, reloaded, &error),
          "the rewritten version 12 scene loads again: " + error);
    Check(reloaded.Objects().size() == 2 && reloaded.Templates().size() == 1,
          "the rewritten scene keeps its objects, light and library master");
    const eg::SceneObject& roundTrippedCube = reloaded.Objects()[0];
    Check(roundTrippedCube.material.albedoMap == "assets/models/textures/brick.png" &&
              roundTrippedCube.templateId == reloaded.Templates()[0].id,
          "materials and library links survive the legacy rewrite");
    const eg::SceneObject& roundTrippedSun = reloaded.Objects()[1];
    Check(roundTrippedSun.type == eg::ObjectType::DirectionalLight &&
              NearlyEqual(roundTrippedSun.directionalLight.intensity, 2.5F) &&
              !roundTrippedSun.castShadow,
          "light settings survive the legacy rewrite");

    // Phase 3 engine operations: scene-version peeking, project creation,
    // folder copying for Save As, and legacy path rebasing.
    Check(eg::PeekSceneFormatVersion(versionEleven) == std::optional<std::uint64_t>{21},
          "the current scene version peeks as 14");
    Check(eg::PeekSceneFormatVersion(versionEight) == std::optional<std::uint64_t>{8},
          "a legacy scene version peeks as 8");
    Check(!eg::PeekSceneFormatVersion("not json").has_value(), "garbage has no scene version");
    Check(!eg::PeekSceneFormatVersion(R"({"format":"eg-engine-scene"})").has_value(),
          "a missing version has no scene version");

    const std::filesystem::path phase3Root =
        std::filesystem::temp_directory_path() / "eg_project_phase3";
    std::filesystem::remove_all(phase3Root, ignored);
    const std::filesystem::path newProjectFolder = phase3Root / "MyGame";
    const std::filesystem::path newProjectFile = newProjectFolder / "MyGame.egproj";
    eg::Project created;
    Check(eg::CreateProject(newProjectFile, created, &error),
          "a project can be created: " + error);
    Check(std::filesystem::is_directory(newProjectFolder / "assets" / "models") &&
              std::filesystem::is_directory(newProjectFolder / "assets" / "materials") &&
              std::filesystem::is_directory(newProjectFolder / "settings"),
          "project creation makes the standard folders");
    Check(created.DisplayName() == "MyGame", "the created project is named after its file");
    Check(created.scenes.size() == 1U && created.scenes[0].name == "Scene 1" &&
              created.activeScene == 0,
          "the created project starts with one active scene");
    Check(created.created.size() == 20U && created.created[4] == '-' &&
              created.created[10] == 'T' && created.created.back() == 'Z',
          "creation stamps an ISO-8601 UTC timestamp");
    eg::Project createdLoaded;
    Check(eg::LoadProject(created.manifestPath, createdLoaded, &error),
          "the created project loads back: " + error);
    eg::Scene emptyStartup;
    Check(eg::DeserializeScene(createdLoaded.scenes[0].document, emptyStartup, &error) &&
              emptyStartup.Objects().empty(),
          "the created startup scene is a loadable empty scene: " + error);
    eg::Project duplicateProject;
    Check(!eg::CreateProject(newProjectFile, duplicateProject, &error),
          "creating a project over an existing file is refused");

    {
        std::ofstream note(newProjectFolder / "assets" / "models" / "note.txt",
                           std::ios::binary);
        note << "hello";
        std::filesystem::create_directories(newProjectFolder / ".egcache", ignored);
        std::ofstream junk(newProjectFolder / ".egcache" / "junk.bin", std::ios::binary);
        junk << "junk";
        std::filesystem::create_directories(newProjectFolder / "keepme", ignored);
        std::ofstream keep(newProjectFolder / "keepme" / "x.txt", std::ios::binary);
        keep << "keep";
    }
    const std::filesystem::path copyFolder = phase3Root / "MyGame Copy";
    Check(eg::CopyProjectFolder(newProjectFolder, copyFolder, &error),
          "a project folder copies to a new location: " + error);
    Check(std::filesystem::exists(copyFolder / "assets" / "models" / "note.txt"),
          "the copy includes assets");
    Check(std::filesystem::exists(copyFolder / "keepme" / "x.txt"),
          "the copy includes unknown folders");
    Check(!std::filesystem::exists(copyFolder / ".egcache"),
          "the copy excludes the .egcache folder");
    std::filesystem::path stagingPath = copyFolder;
    stagingPath += ".staging";
    Check(!std::filesystem::exists(stagingPath),
          "no staging folder is left behind after copying");
    eg::Project copied;
    Check(eg::LoadProject(copyFolder / "MyGame.egproj", copied, &error) &&
              copied.scenes.size() == created.scenes.size() &&
              copied.scenes[0].name == created.scenes[0].name &&
              copied.scenes[0].document == created.scenes[0].document,
          "the copied project opens with the same scenes: " + error);
    const std::filesystem::path movedFolder = phase3Root / "Moved";
    std::filesystem::rename(copyFolder, movedFolder, ignored);
    eg::Project moved;
    Check(eg::LoadProject(movedFolder / "MyGame.egproj", moved, &error) &&
              moved.activeScene == 0 && moved.scenes[0].name == "Scene 1",
          "a moved project still opens: " + error);
    Check(!eg::CopyProjectFolder(newProjectFolder, newProjectFolder / "inside", &error),
          "copying a project into itself is rejected");
    Check(!eg::CopyProjectFolder(newProjectFolder, newProjectFolder, &error),
          "copying a project onto itself is rejected");
    const std::filesystem::path occupiedFolder = phase3Root / "Occupied";
    std::filesystem::create_directories(occupiedFolder, ignored);
    {
        std::ofstream blocker(occupiedFolder / "file.txt", std::ios::binary);
        blocker << "x";
    }
    Check(!eg::CopyProjectFolder(newProjectFolder, occupiedFolder, &error),
          "copying onto a non-empty folder is rejected");
    Check(std::filesystem::exists(occupiedFolder / "file.txt"),
          "a rejected copy leaves the destination untouched");
    Check(std::filesystem::exists(newProjectFolder / "assets" / "models" / "note.txt"),
          "copying leaves the source project untouched");

    eg::Scene legacyPaths;
    const std::uint64_t legacyCubeId = legacyPaths.AddObject(eg::ObjectType::Cube).id;
    eg::SceneObject* legacyCube = legacyPaths.FindObject(legacyCubeId);
    legacyCube->modelPath = "..\\assets\\models\\quad.fbx";
    legacyCube->material.albedoMap = "../assets/models/textures/brick.png";
    legacyCube->material.sourceFile = "assets/materials/wood.egmat";
    const std::uint64_t legacyMaster = legacyPaths.FindOrCreateTemplate(*legacyCube);
    legacyCube->templateId = legacyMaster;
    const std::uint64_t legacyModelId = legacyPaths.AddObject(eg::ObjectType::Model).id;
    eg::SceneObject* legacyModel = legacyPaths.FindObject(legacyModelId);
    legacyModel->materialSlots.push_back(eg::Material{});
    const std::filesystem::path outsideFile =
        std::filesystem::temp_directory_path() / "eg_outside_material.egmat";
    legacyModel->materialSlots[0].sourceFile = eg::PathToUtf8(outsideFile);
    legacyModel->materialSlots[0].normalMap = "../assets/models/textures/normal.png";

    eg::RebaseScenePathsToProjectRoot(legacyPaths, newProjectFolder / "scenes",
                                      newProjectFolder);
    const eg::SceneObject* rebasedCube = legacyPaths.FindObject(legacyCubeId);
    Check(rebasedCube->modelPath == "assets/models/quad.fbx",
          "scene-relative model paths rebase to the project root");
    Check(rebasedCube->material.albedoMap == "assets/models/textures/brick.png",
          "scene-relative texture paths rebase to the project root");
    Check(rebasedCube->material.sourceFile == "scenes/assets/materials/wood.egmat",
          "scene-relative material paths rebase without changing the target file");
    const eg::ObjectTemplate* legacyTemplate = legacyPaths.FindTemplate(legacyMaster);
    Check(legacyTemplate != nullptr &&
              legacyTemplate->prototype.material.albedoMap ==
                  "assets/models/textures/brick.png",
          "library master paths rebase too");
    const eg::SceneObject* rebasedModel = legacyPaths.FindObject(legacyModelId);
    Check(rebasedModel->materialSlots[0].sourceFile == eg::PathToUtf8(outsideFile),
          "references outside the project are left untouched by rebasing");
    Check(rebasedModel->materialSlots[0].normalMap == "assets/models/textures/normal.png",
          "model material slot paths rebase too");
    std::filesystem::remove_all(phase3Root, ignored);

    // Phase 5: editor settings round trip and loose-scene conversion.
    eg::EditorSettings settings;
    settings.hasCamera = true;
    settings.cameraPosition = {1.0F, 2.0F, 3.0F};
    settings.cameraForward = {0.0F, -0.5F, -0.8660254F};
    settings.cameraPivot = {0.0F, 1.0F, 0.0F};
    settings.showGrid = false;
    settings.snapEnabled = true;
    settings.mouseToEvents = false;
    settings.gizmoMode = "rotate";
    settings.lastScene = "scenes/Level 2.egscene";
    settings.lastSceneName = "Level 2";
    std::string settingsText;
    Check(eg::SerializeEditorSettings(settings, settingsText, &error),
          "editor settings serialize: " + error);
    eg::EditorSettings settingsLoaded;
    Check(eg::DeserializeEditorSettings(settingsText, settingsLoaded, &error),
          "editor settings deserialize: " + error);
    Check(settingsLoaded.hasCamera && settingsLoaded.showGrid == settings.showGrid &&
              settingsLoaded.snapEnabled == settings.snapEnabled &&
              settingsLoaded.mouseToEvents == settings.mouseToEvents &&
              settingsLoaded.gizmoMode == settings.gizmoMode &&
              settingsLoaded.lastScene == settings.lastScene &&
              settingsLoaded.lastSceneName == settings.lastSceneName &&
              NearlyEqual(settingsLoaded.cameraPosition.x, 1.0F) &&
              NearlyEqual(settingsLoaded.cameraPosition.y, 2.0F) &&
              NearlyEqual(settingsLoaded.cameraPosition.z, 3.0F) &&
              NearlyEqual(settingsLoaded.cameraForward.y, -0.5F) &&
              NearlyEqual(settingsLoaded.cameraPivot.y, 1.0F),
          "editor settings round trip preserves every field");
    Check(!eg::DeserializeEditorSettings("{oops", settingsLoaded, &error),
          "corrupt editor settings are rejected");
    Check(!eg::DeserializeEditorSettings(R"({"format":"other","version":1})", settingsLoaded,
                                         &error),
          "a wrong editor-settings format is rejected");
    Check(eg::DeserializeEditorSettings(
              R"({"format":"egeditor-settings","version":1,"futureField":42})", settingsLoaded,
              &error) &&
              !settingsLoaded.hasCamera && settingsLoaded.showGrid,
          "unknown settings keys are ignored with defaults kept");

    const std::filesystem::path looseRoot =
        std::filesystem::temp_directory_path() / "eg_project_convert_loose";
    std::filesystem::remove_all(looseRoot, ignored);
    std::filesystem::create_directories(looseRoot / "assets" / "models" / "textures", ignored);
    std::filesystem::create_directories(looseRoot / "assets" / "materials", ignored);
    {
        std::ofstream fbx(looseRoot / "assets" / "models" / "quad.fbx", std::ios::binary);
        fbx << "fbx-bytes";
        std::ofstream brick(looseRoot / "assets" / "materials" / "brick.png", std::ios::binary);
        brick << "brick";
        std::ofstream stone(looseRoot / "assets" / "models" / "textures" / "stone.png",
                            std::ios::binary);
        stone << "stone";
    }
    eg::Scene looseScene;
    const std::uint64_t looseModelId = looseScene.AddObject(eg::ObjectType::Model).id;
    eg::SceneObject* looseModel = looseScene.FindObject(looseModelId);
    looseModel->modelPath = "assets/models/quad.fbx";
    looseModel->materialSlots.push_back(eg::Material{});
    looseModel->materialSlots[0].sourceFile =
        eg::PathToUtf8(looseRoot / "assets" / "materials" / "wood.egmat");
    looseModel->materialSlots[0].albedoMap = "brick.png";
    const std::uint64_t looseCubeId = looseScene.AddObject(eg::ObjectType::Cube).id;
    eg::SceneObject* looseCube = looseScene.FindObject(looseCubeId);
    looseCube->material.albedoMap = "assets/models/textures/stone.png";
    const std::filesystem::path looseScenePath = looseRoot / "level.egscene";
    Check(eg::SaveScene(looseScene, looseScenePath, &error),
          "loose fixture scene saves: " + error);
    std::string originalLooseText;
    {
        std::ifstream input(looseScenePath, std::ios::binary);
        originalLooseText.assign((std::istreambuf_iterator<char>(input)),
                                 std::istreambuf_iterator<char>());
    }
    const std::filesystem::path convertedFolder =
        std::filesystem::temp_directory_path() / "ConvertedGame";
    std::filesystem::remove_all(convertedFolder, ignored);
    eg::Project converted;
    Check(eg::ConvertSceneFileToProject(looseScenePath, convertedFolder, converted, &error),
          "a loose scene converts to a project: " + error);
    Check(converted.DisplayName() == "ConvertedGame" && converted.scenes.size() == 1 &&
              converted.scenes[0].name == "level",
          "the converted project is named after its folder with the converted scene embedded");
    std::string afterConversionText;
    {
        std::ifstream input(looseScenePath, std::ios::binary);
        afterConversionText.assign((std::istreambuf_iterator<char>(input)),
                                   std::istreambuf_iterator<char>());
    }
    Check(afterConversionText == originalLooseText,
          "conversion never modifies the original scene");
    Check(std::filesystem::exists(convertedFolder / "assets" / "models" / "quad.fbx") &&
              std::filesystem::exists(convertedFolder / "assets" / "models" / "textures" /
                                      "brick.png") &&
              std::filesystem::exists(convertedFolder / "assets" / "models" / "textures" /
                                      "stone.png"),
          "conversion copies models and textures into the project");
    eg::Scene convertedScene;
    Check(eg::DeserializeScene(converted.scenes[0].document, convertedScene, &error),
          "the converted scene loads from the project: " + error);
    const eg::SceneObject* convertedModel = &convertedScene.Objects()[0];
    Check(convertedModel->modelPath == "assets/models/quad.fbx" &&
              convertedModel->materialSlots[0].albedoMap == "assets/models/textures/brick.png" &&
              convertedModel->materialSlots[0].sourceFile.empty(),
          "converted references are project-relative and the material anchor is cleared");
    const eg::SceneObject* convertedCube = &convertedScene.Objects()[1];
    Check(convertedCube->material.albedoMap == "assets/models/textures/stone.png",
          "primitive material textures convert too");
    eg::Project convertedLoaded;
    Check(eg::LoadProject(converted.manifestPath, convertedLoaded, &error) &&
              convertedLoaded.scenes.size() == 1 &&
              convertedLoaded.scenes[0].document == converted.scenes[0].document,
          "the converted project opens: " + error);

    // Loose-save asset copying: saving the loose scene to a new folder
    // brings its models and textures along and rewrites the references.
    const std::filesystem::path saveCopyFolder =
        std::filesystem::temp_directory_path() / "eg_project_save_copy_dest";
    std::filesystem::remove_all(saveCopyFolder, ignored);
    Check(eg::CopySceneAssetsToDirectory(looseScene, looseRoot, saveCopyFolder, &error),
          "loose-save asset copy succeeds: " + error);
    Check(std::filesystem::exists(saveCopyFolder / "assets" / "models" / "quad.fbx") &&
              std::filesystem::exists(saveCopyFolder / "assets" / "models" / "textures" /
                                      "brick.png") &&
              std::filesystem::exists(saveCopyFolder / "assets" / "models" / "textures" /
                                      "stone.png"),
          "loose save copies models and textures beside the scene");
    Check(looseScene.Objects()[0].modelPath == "assets/models/quad.fbx" &&
              looseScene.Objects()[0].materialSlots[0].albedoMap ==
                  "assets/models/textures/brick.png" &&
              looseScene.Objects()[0].materialSlots[0].sourceFile.empty() &&
              looseScene.Objects()[1].material.albedoMap == "assets/models/textures/stone.png",
          "loose-save references point at the copied files");
    const std::string copiedModelPath = looseScene.Objects()[0].modelPath;
    Check(eg::CopySceneAssetsToDirectory(looseScene, saveCopyFolder, saveCopyFolder, &error) &&
              looseScene.Objects()[0].modelPath == copiedModelPath &&
              !std::filesystem::exists(saveCopyFolder / "assets" / "models" / "quad 2.fbx"),
          "saving in place copies nothing and keeps references");
    looseScene.Objects()[1].material.normalMap = "assets/models/textures/missing.png";
    const std::filesystem::path saveCopyFolder2 =
        std::filesystem::temp_directory_path() / "eg_project_save_copy_dest2";
    std::filesystem::remove_all(saveCopyFolder2, ignored);
    Check(eg::CopySceneAssetsToDirectory(looseScene, looseRoot, saveCopyFolder2, &error) &&
              looseScene.Objects()[1].material.normalMap ==
                  "assets/models/textures/missing.png",
          "missing texture files keep their reference and do not block saving");
    std::filesystem::remove_all(saveCopyFolder, ignored);
    std::filesystem::remove_all(saveCopyFolder2, ignored);
    std::filesystem::remove_all(looseRoot, ignored);
    std::filesystem::remove_all(convertedFolder, ignored);
}

} // namespace

int main()
{
    TestSceneSerialization();
    TestEditorCameraMouseDirection();
    TestEditorCameraVelocityTracksRotation();
    TestFixedTimestep();
    TestRuntimeSession();
    TestRecentScenes();
    TestEditorInputGuards();
    TestFrameTimeProfiler();
    TestSceneHierarchy();
    TestObjectTypeNames();
    TestSceneDuplicate();
    TestObjectTemplates();
    TestInstanceTransformIndependence();
    TestModelObjects();
    TestLights();
    TestWorldMatrix();
    TestDirectXMathMatrices();
    TestEventInputMap();
    TestViewportGroundIntersection();
    TestModelBoundsAndPicking();
    TestImageLoading();
    TestMaterialDocumentsAndOrmPacking();
    TestFbxImport();
    TestProjectSystem();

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

    const eg::editor::SceneSnapshot beforeDelete = {scene.Objects(), {}, scene.Events()};
    Check(scene.RemoveObject(secondId), "snapshot history test deletes an object");
    const eg::editor::SceneSnapshot afterDelete = {scene.Objects(), {}, scene.Events()};
    history.PushSceneSnapshot(beforeDelete, afterDelete);
    Check(history.Undo(scene), "scene snapshot history undoes object deletion");
    Check(scene.FindObject(secondId) != nullptr, "undo restores deleted object identity");
    Check(history.Redo(scene), "scene snapshot history redoes object deletion");
    Check(scene.FindObject(secondId) == nullptr, "redo reapplies object deletion");

    const eg::editor::SceneSnapshot beforeCreate = {scene.Objects(), {}, scene.Events()};
    const std::uint64_t createdId = scene.AddObject(eg::ObjectType::Sphere).id;
    history.PushSceneSnapshot(beforeCreate, {scene.Objects(), {}, scene.Events()});
    Check(history.Undo(scene), "scene snapshot history undoes object creation");
    Check(scene.FindObject(createdId) == nullptr, "undo removes the created object");
    Check(history.Redo(scene), "scene snapshot history redoes object creation");
    Check(scene.FindObject(createdId) != nullptr, "redo restores the created object");

    eg::SceneObject* edited = scene.FindObject(createdId);
    const eg::SceneObject beforeEdit = *edited;
    edited->name = "Edited Sphere";
    edited->transform.position = {4.0F, 5.0F, 6.0F};
    history.PushObjectEdit(beforeEdit, *edited);
    Check(history.Undo(scene), "object edit history undoes property edits");
    Check(scene.FindObject(createdId)->name == beforeEdit.name,
          "property undo restores object name");
    Check(NearlyEqual(scene.FindObject(createdId)->transform.position.x,
                      beforeEdit.transform.position.x),
          "property undo restores object transform");
    Check(history.Redo(scene), "object edit history redoes property edits");
    Check(scene.FindObject(createdId)->name == "Edited Sphere",
          "property redo restores edited name");
    const eg::SceneObject beforeMaterialEdit = *scene.FindObject(createdId);
    scene.FindObject(createdId)->material.albedoMap = "textures/new-albedo.png";
    history.PushObjectEdit(beforeMaterialEdit, *scene.FindObject(createdId));
    Check(history.Undo(scene) && scene.FindObject(createdId)->material.albedoMap.empty(),
          "material texture slot replacement is undoable");
    Check(history.Redo(scene) &&
          scene.FindObject(createdId)->material.albedoMap == "textures/new-albedo.png",
          "material texture slot replacement is redoable");

    const eg::SceneObject beforeTemplateEdit = *scene.FindObject(createdId);
    const std::uint64_t historyTemplateId = scene.FindOrCreateTemplate(eg::ObjectType::Sphere);
    scene.FindObject(createdId)->templateId = historyTemplateId;
    history.PushObjectEdit(beforeTemplateEdit, *scene.FindObject(createdId));
    Check(history.Undo(scene) &&
          scene.FindObject(createdId)->templateId == beforeTemplateEdit.templateId,
          "template link edits are undoable");
    Check(history.Redo(scene) && scene.FindObject(createdId)->templateId == historyTemplateId,
          "template link edits are redoable");

    eg::Scene libraryScene;
    eg::editor::EditorHistory libraryHistory;
    const std::uint64_t libraryTemplateId = libraryScene.FindOrCreateTemplate(eg::ObjectType::Cube);
    const eg::editor::SceneSnapshot beforeInstance = {libraryScene.Objects(), {},
                                                      libraryScene.Events()};
    const std::uint64_t instanceId = libraryScene.Instantiate(libraryTemplateId);
    libraryHistory.PushSceneSnapshot(beforeInstance, {libraryScene.Objects(), {},
                                                      libraryScene.Events()});
    Check(libraryHistory.Undo(libraryScene) && libraryScene.FindObject(instanceId) == nullptr,
          "snapshot undo removes a created library instance");
    Check(libraryScene.FindTemplate(libraryTemplateId) != nullptr,
          "undoing instance creation keeps the append-only library master");
    Check(libraryHistory.Redo(libraryScene) &&
          libraryScene.FindObject(instanceId) != nullptr &&
          libraryScene.FindObject(instanceId)->templateId == libraryTemplateId,
          "snapshot redo restores the instance with its template link");

    std::cout << "Scene smoke tests passed.\n";
    return EXIT_SUCCESS;
}
