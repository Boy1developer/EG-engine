#ifndef EG_ENGINE_BUILD_COMMIT
#define EG_ENGINE_BUILD_COMMIT "unknown"
#endif

#include <eg/editor/EditorPanels.hpp>
#include "EditorPanelsInternal.hpp"
#include <eg/editor/EditorInputGuards.hpp>
#include <eg/editor/EventInputMap.hpp>
#include <eg/editor/NativeFileDialog.hpp>
#include <eg/editor/StartupDiagnostics.hpp>
#include <eg/engine/AssetCopy.hpp>
#include <eg/engine/ProjectCopy.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/Recovery.hpp>
#include <eg/engine/SceneReferences.hpp>
#include <eg/engine/SceneSerializer.hpp>
#include <eg/engine/assets/ImageData.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <imgui.h>
#include <ImGuizmo.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace eg::editor {

using detail::CaptureSceneSnapshot;
using detail::PathToUtf8;
using detail::Utf8Path;

namespace {

std::string LeafName(const std::string& utf8Path)
{
    const std::size_t separator = utf8Path.find_last_of("/\\");
    return separator == std::string::npos ? utf8Path
                                          : utf8Path.substr(separator + 1);
}

// Copies the FBX and its textures into <sceneDir>/assets/models/ and rewrites
// material slot paths to project-relative ones. Embedded textures are written
// from the imported bytes. Missing textures keep their original path value.
bool CopyModelAssetsForImport(const ModelImportDialog& dialog,
                              const std::filesystem::path& sceneDirectory,
                              std::string& relativeModelPath,
                              std::vector<Material>& slots, std::string* error)
{
    slots = dialog.MaterialSlots();
    const std::filesystem::path sourcePath = dialog.SourcePath();
    const std::filesystem::path modelsDir = sceneDirectory / "assets" / "models";
    const std::filesystem::path texturesDir = modelsDir / "textures";
    std::error_code copyError;
    std::filesystem::create_directories(modelsDir, copyError);
    if (copyError) {
        if (error != nullptr) *error = "Could not create the models folder: " + copyError.message();
        return false;
    }
    std::string modelCopyError;
    const auto copiedModel = eg::CopyAssetKeepExisting(sourcePath, modelsDir, &modelCopyError);
    if (!copiedModel) {
        if (error != nullptr) *error = "Could not copy the model file: " + modelCopyError;
        return false;
    }
    relativeModelPath = PathToUtf8(std::filesystem::path("assets") / "models" /
                                   copiedModel->filename());

    const auto copyTexture = [&dialog, &texturesDir](std::string& field,
                                                    const Material& slot) {
        if (field.empty()) return false;
        const std::string leaf = LeafName(field);
        if (leaf.empty()) return false;
        std::filesystem::path source = Utf8Path(field);
        std::error_code textureError;
        if (source.is_relative() && !slot.sourceFile.empty()) {
            const std::filesystem::path besideMaterial =
                Utf8Path(slot.sourceFile).parent_path() / source;
            if (std::filesystem::is_regular_file(besideMaterial, textureError))
                source = besideMaterial;
        }
        std::filesystem::path written;
        bool copied = false;
        if (std::filesystem::is_regular_file(source, textureError)) {
            std::string copyError;
            if (const auto destination =
                    eg::CopyAssetKeepExisting(source, texturesDir, &copyError)) {
                written = *destination;
                copied = true;
            }
        }
        if (!copied) {
            for (const EmbeddedTexture& embedded : dialog.Data().embeddedTextures) {
                if (embedded.name != field) continue;
                std::string writeError;
                if (const auto destination = eg::WriteAssetKeepExisting(
                        embedded.contents.data(), embedded.contents.size(), texturesDir,
                        Utf8Path(leaf), &writeError)) {
                    written = *destination;
                    copied = true;
                }
                break;
            }
        }
        if (copied)
            field = PathToUtf8(std::filesystem::path("assets") / "models" / "textures" /
                               written.filename());
        return copied;
    };
    for (Material& slot : slots) {
        std::string* fields[] = {&slot.albedoMap, &slot.normalMap, &slot.ormMap,
                                 &slot.roughnessMap, &slot.metallicMap, &slot.aoMap,
                                 &slot.emissiveMap, &slot.heightMap, &slot.specularMap,
                                 &slot.detailMaskMap, &slot.detailAlbedoMap,
                                 &slot.detailNormalMap, &slot.clearCoatMaskMap,
                                 &slot.clearCoatRoughnessMap};
        int textureCount = 0;
        int copiedCount = 0;
        for (std::string* field : fields) {
            if (!field->empty()) ++textureCount;
            if (copyTexture(*field, slot)) ++copiedCount;
        }
        // When every texture now lives in the project, the original .egmat
        // location must no longer anchor relative resolution in the renderer.
        if (textureCount > 0 && copiedCount == textureCount)
            slot.sourceFile.clear();
    }
    return true;
}

} // namespace

std::filesystem::path EditorPanels::ResolveModelPath(const SceneObject& object) const
{
    std::filesystem::path modelPath = Utf8Path(object.modelPath);
    if (modelPath.is_absolute()) return modelPath;
    if (m_hasProject) {
        if (const auto resolved = ResolveProjectPath(m_project.rootPath, object.modelPath))
            return *resolved;
    }
    const std::filesystem::path sceneDirectory = CurrentSceneDirectory();
    return sceneDirectory.empty() ? modelPath : sceneDirectory / modelPath;
}

void EditorPanels::EnsureModelsUploaded(const Scene& scene,
                                        eg::render::IRenderer& renderer)
{
    // While playing, models must be present immediately (bounds/collision
    // read them), so imports block; in edit mode they load in the background
    // and the placeholder shows meanwhile.
    const bool blocking = m_runtimeSession.IsPlaying();
    for (const SceneObject& object : scene.Objects()) {
        if (object.type != ObjectType::Model) continue;
        std::string error;
        if (m_modelCache.EnsureUploaded(object, ResolveModelPath(object), renderer,
                                        blocking, &error) != ModelLoadState::Failed)
            continue;
        const std::string key =
            eg::render::ModelMeshKey(object.modelPath, object.modelHash);
        if (m_reportedMissingModels.insert(key).second) {
            SetStatus("Could not load model '" + object.modelPath + "': " + error +
                      " (showing placeholder)");
        }
    }
}

void EditorPanels::ApplyModelImport(Scene& scene)
{
    WriteStartupLog(L"Model import apply: started.");
    ModelImportDialog& dialog = m_importDialog;
    if (m_runtimeSession.IsPlaying()) {
        SetStatus("Cannot apply model changes while Play is active.");
        return;
    }
    const auto uniqueName = [&scene](const std::string& desired,
                                     const std::uint64_t ignoreId) {
        std::string base = desired.empty() ? std::string("Model") : desired;
        std::string candidate = base;
        int suffix = 2;
        while (std::any_of(scene.Objects().begin(), scene.Objects().end(),
                           [&](const SceneObject& object) {
                               return object.id != ignoreId && object.name == candidate;
                           })) {
            candidate = base + " (" + std::to_string(suffix++) + ")";
        }
        return candidate;
    };

    if (dialog.Mode() == ModelImportMode::Edit) {
        // P7: re-find by id (never hold the pointer across edits), preserve the
        // scene position, and record exactly one object-edit undo step.
        SceneObject* object = scene.FindObject(dialog.TargetObjectId());
        if (object == nullptr) {
            SetStatus("Edit cancelled because the object no longer exists.");
            dialog.Close();
            return;
        }
        const SceneObject before = *object;
        const Vec3 position = object->transform.position;
        object->name = uniqueName(dialog.Name(), object->id);
        object->transform.rotation = dialog.Rotation();
        object->transform.scale = dialog.Size();
        object->transform.position = position;
        object->materialSlots = dialog.MaterialSlots();
        m_history.PushObjectEdit(before, *object);
        // Slots sync to linked copies; the dialog's rotation/size stay on
        // this object only (transforms are per-instance).
        scene.SyncTemplateMaterialFromObject(object->id);
        const std::string editedName = object->name;
        dialog.Close();
        WriteStartupLog(L"Model edit apply: finished.");
        SetStatus("Updated model '" + editedName + "'");
        return;
    }

    const std::filesystem::path sceneDirectory = AssetBaseDirectory();
    std::string relativeModelPath;
    std::vector<Material> slots;
    std::string error;
    if (!CopyModelAssetsForImport(dialog, sceneDirectory, relativeModelPath, slots,
                                  &error)) {
        SetStatus("Could not import model: " + error);
        return;
    }
    WriteStartupLog(L"Model import apply: assets copied.");

    SceneObject prototype;
    prototype.type = ObjectType::Model;
    prototype.name = dialog.Name();
    prototype.modelPath = relativeModelPath;
    prototype.modelHash = dialog.SourceHash();
    prototype.materialSlots = slots;
    // Record the dialog size/rotation on the master itself, so library
    // instances created later carry the same settings as the original
    // import instead of falling back to unit scale / zero rotation.
    prototype.transform.rotation = dialog.Rotation();
    prototype.transform.scale = dialog.Size();
    const std::uint64_t templateId = scene.FindOrCreateTemplate(prototype);

    const SceneSnapshot before = CaptureSceneSnapshot(scene);
    const std::uint64_t instanceId = scene.Instantiate(templateId);
    SceneObject* instance = scene.FindObject(instanceId);
    if (instance == nullptr) {
        SetStatus("Could not create the imported model instance.");
        return;
    }
    instance->name = uniqueName(dialog.Name(), instanceId);
    instance->modelPath = relativeModelPath;
    instance->materialSlots = slots;
    instance->transform.rotation = dialog.Rotation();
    instance->transform.scale = dialog.Size();
    instance->transform.position = {};
    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
    m_selectedObjectId = instanceId;
    m_selectedObjectIds = {instanceId};
    const std::string importedName = instance->name;
    WriteStartupLog(L"Model import apply: instance created.");
    dialog.Close();
    WriteStartupLog(L"Model import apply: finished.");
    SetStatus("Imported model '" + importedName + "'");
}

} // namespace eg::editor
