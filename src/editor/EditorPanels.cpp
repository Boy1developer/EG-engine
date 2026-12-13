#include <eg/editor/EditorPanels.hpp>
#include <eg/editor/EditorInputGuards.hpp>
#include <eg/editor/NativeFileDialog.hpp>
#include <eg/editor/StartupDiagnostics.hpp>
#include <eg/engine/ProjectCopy.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/SceneSerializer.hpp>
#include <eg/engine/assets/ImageData.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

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
namespace {

constexpr FileDialogFilter kModelFilters[] = {
    {L"FBX Models", L"*.fbx"}, {L"All Files", L"*.*"}};
constexpr FileDialogFilter kMaterialFilters[] = {
    {L"EG Engine Materials", L"*.egmat"},
    {L"Images", L"*.png;*.jpg;*.jpeg;*.tga"},
    {L"All Files", L"*.*"}};
constexpr FileDialogFilter kTextureFilters[] = {
    {L"Images", L"*.png;*.jpg;*.jpeg;*.tga"}, {L"All Files", L"*.*"}};
constexpr FileDialogFilter kProjectFilters[] = {{L"EG Engine Projects", L"*.egproj"}};
constexpr FileDialogFilter kOpenFilters[] = {{L"EG Engine Projects", L"*.egproj"},
                                             {L"EG Engine Scenes", L"*.egscene"}};
constexpr FileDialogFilter kSceneSaveFilters[] = {{L"EG Engine Scenes", L"*.egscene"}};

// Whether directional light objects appear in the Objects list. Flip to
// hide their rows (lights stay editable from the Add Light window and the
// viewport icon either way).
constexpr bool kShowDirectionalLightsInObjectList = true;

// Screen-space picking radius for directional light icons in the viewport.
constexpr float kDirectionalLightIconPickRadius = 14.0F;

bool IsTextureSlot(const FileDialogPurpose purpose)
{
    return purpose >= FileDialogPurpose::ReplaceAlbedoMap &&
           purpose <= FileDialogPurpose::ReplaceClearCoatRoughnessMap;
}

std::string PathToUtf8(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::filesystem::path Utf8Path(const std::string& value)
{
    const auto* begin = reinterpret_cast<const char8_t*>(value.data());
    return std::filesystem::path(std::u8string(begin, begin + value.size()));
}

std::wstring Utf8ToWide(const std::string_view text)
{
    if (text.empty())
        return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0)
        return {};
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                        length);
    return wide;
}

bool HasProjectManifestExtension(const std::filesystem::path& path)
{
    std::string extension = PathToUtf8(path.extension());
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".egproj";
}

bool HasSceneFileExtension(const std::filesystem::path& path)
{
    std::string extension = PathToUtf8(path.extension());
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".egscene";
}

// Stored form for a user-picked file inside the project: project-relative
// when the pick lives under the project root, otherwise absolute.
std::string StoredPathForPickedFile(const std::filesystem::path& picked,
                                    const eg::Project& project)
{
    if (const auto relative = eg::MakeProjectRelativePath(project.rootPath, picked))
        return *relative;
    return PathToUtf8(picked);
}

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
    std::filesystem::copy_file(sourcePath, modelsDir / sourcePath.filename(),
                               std::filesystem::copy_options::overwrite_existing, copyError);
    if (copyError) {
        if (error != nullptr) *error = "Could not copy the model file: " + copyError.message();
        return false;
    }
    relativeModelPath = PathToUtf8(std::filesystem::path("assets") / "models" /
                                   sourcePath.filename());

    const auto copyTexture = [&dialog, &texturesDir](std::string& field,
                                                    const Material& slot) {
        if (field.empty()) return false;
        const std::string leaf = LeafName(field);
        if (leaf.empty()) return false;
        const std::filesystem::path destination = texturesDir / Utf8Path(leaf);
        std::error_code textureError;
        bool copied = false;
        std::filesystem::path source = Utf8Path(field);
        if (source.is_relative() && !slot.sourceFile.empty()) {
            const std::filesystem::path besideMaterial =
                Utf8Path(slot.sourceFile).parent_path() / source;
            if (std::filesystem::is_regular_file(besideMaterial, textureError))
                source = besideMaterial;
        }
        if (std::filesystem::is_regular_file(source, textureError)) {
            std::filesystem::create_directories(texturesDir, textureError);
            std::filesystem::copy_file(source, destination,
                                       std::filesystem::copy_options::overwrite_existing,
                                       textureError);
            copied = !textureError;
        }
        if (!copied) {
            for (const EmbeddedTexture& embedded : dialog.Data().embeddedTextures) {
                if (embedded.name != field) continue;
                std::error_code directoryError;
                std::filesystem::create_directories(texturesDir, directoryError);
                std::ofstream output(destination, std::ios::binary | std::ios::trunc);
                output.write(reinterpret_cast<const char*>(embedded.contents.data()),
                             static_cast<std::streamsize>(embedded.contents.size()));
                copied = static_cast<bool>(output);
                break;
            }
        }
        if (copied)
            field = PathToUtf8(std::filesystem::path("assets") / "models" / "textures" /
                               Utf8Path(leaf));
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

std::filesystem::path RecentScenesStoragePath()
{
    const char* appData = std::getenv("APPDATA");
    if (appData == nullptr || appData[0] == '\0')
        return {};
    return std::filesystem::path(appData) / "EGEngine" / "recent-scenes.txt";
}

std::filesystem::path RecentProjectsStoragePath()
{
    const char* appData = std::getenv("APPDATA");
    if (appData == nullptr || appData[0] == '\0')
        return {};
    return std::filesystem::path(appData) / "EGEngine" / "recent-projects.txt";
}

float DrawSplitter(const char* id, const ImVec2 size, const bool vertical)
{
    ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    if (hovered || active)
        ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
    const ImU32 color = active ? IM_COL32(70, 145, 230, 210)
        : hovered ? IM_COL32(90, 120, 160, 180) : IM_COL32(55, 62, 74, 150);
    ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(),
                                               ImGui::GetItemRectMax(), color);
    if (!active)
        return 0.0F;
    const ImGuiIO& io = ImGui::GetIO();
    return vertical ? io.MouseDelta.x : io.MouseDelta.y;
}

class ToolbarFlow {
public:
    void Place(const float width)
    {
        if (!m_hasPrevious)
            return;
        const float rightEdge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        if (m_previousRight + ImGui::GetStyle().ItemSpacing.x + width <= rightEdge)
            ImGui::SameLine();
    }

    void Record()
    {
        m_previousRight = ImGui::GetItemRectMax().x;
        m_hasPrevious = true;
    }

private:
    float m_previousRight = 0.0F;
    bool m_hasPrevious = false;
};

// Single capture point for scene snapshots so snapshot-based undo covers
// the whole scene state from one place.
SceneSnapshot CaptureSceneSnapshot(const Scene& scene)
{
    return {scene.Objects(), scene.HemisphereLights()};
}

// Keyboard-editable numeric field: click and type a value (Enter or losing
// focus commits, Up/Down step it). Clamps to [minimum, maximum] on commit.
bool NumericFloat(const char* label, float& value, const float step,
                  const float minimum, const float maximum, const char* format = "%.3f")
{
    const bool changed = ImGui::InputFloat(label, &value, step, step * 10.0F, format);
    const float clamped = (std::clamp)(value, minimum, maximum);
    const bool clampedChanged = clamped != value;
    value = clamped;
    return changed || clampedChanged;
}

bool DrawVec3(const char* label, float values[3], bool& activated, bool& committed)
{
    bool changed = false;
    ImGui::PushID(label);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::TextUnformatted(label);
    ImGui::TableSetColumnIndex(1);
    constexpr const char* axes[] = {"X", "Y", "Z"};
    constexpr ImVec4 axisColors[] = {{0.9F, 0.3F, 0.3F, 1.0F},
                                     {0.35F, 0.8F, 0.4F, 1.0F},
                                     {0.35F, 0.55F, 1.0F, 1.0F}};
    const float axisLabelWidth = ImGui::CalcTextSize("X").x;
    const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
    const float itemWidth =
        (std::max)((ImGui::GetContentRegionAvail().x - 3.0F * axisLabelWidth -
                    5.0F * itemSpacing) /
                       3.0F,
                   10.0F);
    for (int axis = 0; axis < 3; ++axis) {
        if (axis != 0)
            ImGui::SameLine(0.0F, itemSpacing);
        ImGui::PushID(axis);
        // Colored axis letter before a plain numeric field
        // (hidden label, no steppers crowding the narrow panel).
        ImGui::PushStyleColor(ImGuiCol_Text, axisColors[axis]);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(axes[axis]);
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0F, 2.0F);
        ImGui::SetNextItemWidth(itemWidth);
        changed |= ImGui::InputFloat("##axis", &values[axis], 0.0F, 0.0F, "%.2f");
        activated |= ImGui::IsItemActivated();
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::PopID();
    }
    ImGui::PopID();
    return changed;
}

} // namespace

void EditorPanels::QueueFileDialog(const FileDialogPurpose purpose)
{
    m_pendingFileDialogs.push_back(purpose);
}

void EditorPanels::ProcessPendingActions(const std::uintptr_t ownerWindow, Scene& scene,
                                         eg::render::IRenderer& renderer)
{
    m_ownerWindow = ownerWindow;
    ProcessOnePendingAction(ownerWindow);
    ApplyMaterialDialogResults(scene);
    ApplyImportMaterialResults();
    ProcessProjectDialogResults(scene, renderer, ownerWindow);
    ResolvePendingSwitch(scene, renderer, ownerWindow);
}

void EditorPanels::ProcessOnePendingAction(const std::uintptr_t ownerWindow)
{
    if (m_pendingFileDialogs.empty())
        return;
    const FileDialogPurpose purpose = m_pendingFileDialogs.front();
    m_pendingFileDialogs.pop_front();
    if (purpose == FileDialogPurpose::SaveLooseScene) {
        std::string leaf = eg::PathToUtf8(Utf8Path(m_scenePath).filename());
        if (leaf.empty())
            leaf = "scene.egscene";
        m_projectDialogResult = FileDialogResult{
            purpose,
            SaveFileDialog(ownerWindow, L"Save Scene",
                           std::span<const FileDialogFilter>(kSceneSaveFilters),
                           Utf8ToWide(leaf))};
        return;
    }
    if (purpose == FileDialogPurpose::NewProjectFolder ||
        purpose == FileDialogPurpose::OpenProjectFile ||
        purpose == FileDialogPurpose::SaveAsFolder ||
        purpose == FileDialogPurpose::ConvertProjectFolder) {
        std::optional<std::filesystem::path> picked;
        if (purpose == FileDialogPurpose::OpenProjectFile) {
            picked = OpenFileDialog(ownerWindow, L"Open EG Engine Project or Scene",
                                    std::span<const FileDialogFilter>(kOpenFilters));
        } else {
            const wchar_t* folderTitle =
                purpose == FileDialogPurpose::NewProjectFolder
                    ? L"Choose a folder for the new project"
                    : purpose == FileDialogPurpose::ConvertProjectFolder
                          ? L"Convert loose scene to a project folder"
                          : L"Save project copy to folder";
            picked = PickFolderDialog(ownerWindow, folderTitle);
        }
        m_projectDialogResult = FileDialogResult{purpose, picked};
        return;
    }
    const bool importingModel = purpose == FileDialogPurpose::ImportFbx;
    const auto filters = importingModel ? std::span<const FileDialogFilter>(kModelFilters)
        : IsTextureSlot(purpose) ? std::span<const FileDialogFilter>(kTextureFilters)
                                 : std::span<const FileDialogFilter>(kMaterialFilters);
    const std::wstring_view title = importingModel ? L"Import FBX Model"
                                                   : L"Choose Material or Texture";
    m_fileDialogResults.push_back({purpose, OpenFileDialog(ownerWindow, title, filters)});
}

void EditorPanels::ApplyMaterialDialogResults(Scene& scene)
{
    while (!m_fileDialogResults.empty() &&
           m_fileDialogResults.front().purpose != FileDialogPurpose::ImportFbx &&
           m_fileDialogResults.front().purpose !=
               FileDialogPurpose::ReplaceImportMaterial) {
        const auto result = TakeFileDialogResult();
        if (!result || !result->path) continue;
        SceneObject* object = scene.FindObject(m_pendingMaterialObjectId);
        if (object == nullptr) {
            SetStatus("Material change cancelled because the target object no longer exists");
            continue;
        }
        if (m_hasProject)
            EnsureProjectRelativeReferences(scene);
        const SceneObject before = *object;
        std::string error;
        const std::string selectedPath = PathToUtf8(*result->path);
        const std::string storedPath =
            m_hasProject ? StoredPathForPickedFile(*result->path, m_project) : selectedPath;
        const int slotIndex = m_pendingMaterialSlot;
        m_pendingMaterialSlot = -1;
        Material* target = &object->material;
        if (slotIndex >= 0) {
            if (slotIndex >= static_cast<int>(object->materialSlots.size())) {
                SetStatus("Material change cancelled because the material slot no longer exists");
                continue;
            }
            target = &object->materialSlots[static_cast<std::size_t>(slotIndex)];
        }
        bool changed = false;
        if (result->purpose == FileDialogPurpose::ReplaceMaterial) {
            std::string extension = PathToUtf8(result->path->extension());
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](const unsigned char character) { return static_cast<char>(std::tolower(character)); });
            if (extension == ".egmat") {
                MaterialDocument document;
                if (!LoadMaterial(*result->path, document, &error)) {
                    SetStatus("Could not replace material: " + error);
                    continue;
                }
                document.material.sourceFile = storedPath;
                *target = std::move(document.material);
            } else {
                ImageData image;
                if (!LoadImage(*result->path, image, &error)) {
                    SetStatus("Could not use image as an albedo texture: " + error);
                    continue;
                }
                Material material;
                material.albedoMap = storedPath;
                *target = std::move(material);
            }
            changed = true;
        } else if (IsTextureSlot(result->purpose)) {
            ImageData image;
            if (!LoadImage(*result->path, image, &error)) {
                SetStatus("Could not replace texture: " + error);
                continue;
            }
            switch (result->purpose) {
            case FileDialogPurpose::ReplaceAlbedoMap:
                target->albedoMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceNormalMap:
                target->normalMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceOrmMap:
                target->ormMap = storedPath;
                target->roughnessMap.clear();
                target->metallicMap.clear();
                target->aoMap.clear();
                break;
            case FileDialogPurpose::ReplaceRoughnessMap:
                target->ormMap.clear();
                target->roughnessMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceMetallicMap:
                target->ormMap.clear();
                target->metallicMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceAoMap:
                target->ormMap.clear();
                target->aoMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceEmissiveMap:
                target->emissiveMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceHeightMap:
                target->heightMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceSpecularMap:
                target->specularMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceDetailMaskMap:
                target->detailMaskMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceDetailAlbedoMap:
                target->detailAlbedoMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceDetailNormalMap:
                target->detailNormalMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceClearCoatMaskMap:
                target->clearCoatMaskMap = storedPath;
                break;
            case FileDialogPurpose::ReplaceClearCoatRoughnessMap:
                target->clearCoatRoughnessMap = storedPath;
                break;
            default: break;
            }
            changed = true;
        }
        if (changed) {
            if (!m_runtimeSession.IsPlaying()) {
                m_history.PushObjectEdit(before, *object);
                // Keep linked copies' materials in sync with the edited
                // original (transforms stay per-instance).
                scene.SyncTemplateMaterialFromObject(object->id);
            }
            SetStatus("Material updated for " + object->name);
        }
    }
    m_pendingMaterialObjectId = 0;
    m_pendingMaterialSlot = -1;
}

void EditorPanels::ApplyImportMaterialResults()
{
    while (!m_fileDialogResults.empty() &&
           m_fileDialogResults.front().purpose == FileDialogPurpose::ReplaceImportMaterial) {
        const auto result = TakeFileDialogResult();
        const int slotIndex = m_pendingImportMaterialSlot;
        m_pendingImportMaterialSlot = -1;
        if (!result || !result->path) continue;
        std::string error;
        if (!m_importDialog.ApplyMaterialFile(*result->path, slotIndex, &error))
            SetStatus("Could not replace preview material: " + error);
        else
            SetStatus("Material updated in the model preview");
    }
}

void EditorPanels::ProcessProjectDialogResults(Scene& scene, eg::render::IRenderer& renderer,
                                               const std::uintptr_t ownerWindow)
{
    if (!m_projectDialogResult.has_value())
        return;
    FileDialogResult result = std::move(*m_projectDialogResult);
    m_projectDialogResult.reset();
    if (!result.path.has_value() && result.purpose != FileDialogPurpose::SaveLooseScene)
        return;
    switch (result.purpose) {
    case FileDialogPurpose::OpenProjectFile:
        if (HasSceneFileExtension(*result.path))
            StageOpenLooseSceneFile(*result.path, scene);
        else
            StageOpenProject(*result.path, scene);
        break;
    case FileDialogPurpose::NewProjectFolder: {
        const std::string folderName = eg::PathToUtf8(result.path->filename());
        if (!eg::IsSafeProjectFileName(folderName)) {
            SetStatus("Folder name '" + folderName + "' is not a safe project name.");
            break;
        }
        PendingProjectSwitch pending;
        pending.kind = PendingProjectSwitch::Kind::NewProject;
        pending.folder = *result.path;
        RequestSwitch(std::move(pending), scene);
        break;
    }
    case FileDialogPurpose::SaveAsFolder:
        PerformSaveAs(*result.path, scene, renderer, ownerWindow);
        break;
    case FileDialogPurpose::ConvertProjectFolder:
        StageConvertLooseScene(*result.path, scene);
        break;
    case FileDialogPurpose::SaveLooseScene: {
        const auto cancelSaveDialogForSwitch = [&]() {
            m_saveDialogForSwitch = false;
            m_pendingSwitch.reset();
            m_switchDecision = SwitchDecision::Pending;
            m_unsavedPromptRequested = false;
            m_unsavedPromptShown = false;
        };
        if (!result.path.has_value()) {
            if (m_saveDialogForSwitch) {
                cancelSaveDialogForSwitch();
                SetStatus("Save cancelled - switch cancelled");
            } else {
                SetStatus("Save cancelled");
            }
            break;
        }
        std::string error;
        // Bring the referenced models/textures along to the chosen folder
        // (no-op when the scene already lives there).
        if (!eg::CopySceneAssetsToDirectory(scene, CurrentSceneDirectory(),
                                            result.path->parent_path(), &error)) {
            SetStatus(error);
            if (m_saveDialogForSwitch)
                cancelSaveDialogForSwitch();
            break;
        }
        if (!SaveScene(scene, *result.path, &error)) {
            SetStatus(error);
            if (m_saveDialogForSwitch)
                cancelSaveDialogForSwitch();
            break;
        }
        m_looseSceneAbsolutePath = *result.path;
        std::snprintf(m_scenePath, sizeof(m_scenePath), "%s",
                      eg::PathToUtf8(*result.path).c_str());
        NoteSceneSaved(scene);
        m_openSceneVersion = 9;
        {
            const auto storage = RecentScenesStoragePath();
            if (!storage.empty())
                m_recentScenes.Record(*result.path, storage);
        }
        SetStatus("Saved " + eg::PathToUtf8(*result.path));
        if (m_saveDialogForSwitch) {
            m_saveDialogForSwitch = false;
            PendingProjectSwitch pending = std::move(*m_pendingSwitch);
            m_pendingSwitch.reset();
            m_switchDecision = SwitchDecision::Pending;
            m_unsavedPromptRequested = false;
            m_unsavedPromptShown = false;
            FinalizeSwitch(std::move(pending), scene, renderer, ownerWindow);
        }
        break;
    }
    default:
        break;
    }
}

void EditorPanels::ResolvePendingSwitch(Scene& scene, eg::render::IRenderer& renderer,
                                        const std::uintptr_t ownerWindow)
{
    if (!m_pendingSwitch.has_value() || m_switchDecision == SwitchDecision::Pending)
        return;
    const SwitchDecision decision = m_switchDecision;
    m_switchDecision = SwitchDecision::Pending;
    m_unsavedPromptRequested = false;
    m_unsavedPromptShown = false;
    if (decision == SwitchDecision::Cancel) {
        m_pendingSwitch.reset();
        SetStatus("Switch cancelled");
        return;
    }
    if (decision == SwitchDecision::Save) {
        if (!m_hasProject &&
            (m_looseSceneAbsolutePath.empty() || m_scenePath[0] == '\0')) {
            // First save: pick a location first, then resume the switch.
            m_saveDialogForSwitch = true;
            m_switchDecision = SwitchDecision::Pending;
            QueueFileDialog(FileDialogPurpose::SaveLooseScene);
            return;
        }
        if (!SaveCurrentSceneAndProject(scene)) {
            // The save already reported why it failed; stay on the current scene.
            m_pendingSwitch.reset();
            return;
        }
    }
    PendingProjectSwitch pending = std::move(*m_pendingSwitch);
    m_pendingSwitch.reset();
    FinalizeSwitch(std::move(pending), scene, renderer, ownerWindow);
}

void EditorPanels::DrawUnsavedChangesPrompt()
{
    if (!m_pendingSwitch.has_value() || m_switchDecision != SwitchDecision::Pending)
        return;
    if (m_saveDialogForSwitch)
        return;
    if (!m_unsavedPromptRequested) {
        ImGui::OpenPopup("UnsavedChanges");
        m_unsavedPromptRequested = true;
    }
    if (ImGui::BeginPopupModal("UnsavedChanges", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        m_unsavedPromptShown = true;
        ImGui::TextUnformatted("Save changes to the current scene before switching?");
        if (ImGui::Button("Save")) {
            m_switchDecision = SwitchDecision::Save;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Discard")) {
            m_switchDecision = SwitchDecision::Discard;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            m_switchDecision = SwitchDecision::Cancel;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    } else if (m_unsavedPromptShown) {
        // Popup dismissed without a button choice (Esc / close button).
        m_switchDecision = SwitchDecision::Cancel;
    }
}

bool EditorPanels::IsSceneDirty(const Scene& scene) const
{
    if (!m_hasSavedScene)
        return false;
    std::string current;
    std::string saved;
    if (!SerializeScene(scene, current) || !SerializeScene(m_savedScene, saved))
        return false;
    return current != saved;
}

void EditorPanels::NoteSceneSaved(const Scene& scene)
{
    m_savedScene = scene;
    m_hasSavedScene = true;
}

void EditorPanels::EnsureProjectRelativeReferences(Scene& scene)
{
    if (!m_hasProject || m_openSceneVersion >= 9)
        return;
    RebaseScenePathsToProjectRoot(scene, CurrentSceneDirectory(), m_project.rootPath);
    m_openSceneVersion = 9;
}

bool EditorPanels::SaveCurrentSceneAndProject(Scene& scene)
{
    std::string error;
    if (!m_hasProject) {
        const std::filesystem::path target = Utf8Path(m_scenePath);
        const std::filesystem::path sourceDirectory =
            !m_looseSceneAbsolutePath.empty() ? m_looseSceneAbsolutePath.parent_path()
                                              : CurrentSceneDirectory();
        if (!eg::CopySceneAssetsToDirectory(scene, sourceDirectory, target.parent_path(),
                                            &error)) {
            SetStatus(error);
            return false;
        }
        if (!SaveScene(scene, target, &error)) {
            SetStatus(error);
            return false;
        }
        NoteSceneSaved(scene);
        {
            std::error_code ec;
            const std::filesystem::path savedPath =
                std::filesystem::absolute(Utf8Path(m_scenePath), ec);
            m_looseSceneAbsolutePath = ec ? Utf8Path(m_scenePath) : savedPath;
        }
        m_openSceneVersion = ReadSceneFormatVersion(Utf8Path(m_scenePath)).value_or(9);
        SetStatus(std::string("Saved ") + m_scenePath);
        return true;
    }

    EnsureProjectRelativeReferences(scene);
    const auto sceneAbsolute = ResolveProjectPath(m_project.rootPath, m_currentSceneRelative);
    if (!sceneAbsolute.has_value()) {
        SetStatus("Current scene path is invalid: " + m_currentSceneRelative);
        return false;
    }
    if (!SaveScene(scene, *sceneAbsolute, &error)) {
        SetStatus(error);
        return false;
    }
    bool listed = false;
    for (const std::string& listedScene : m_project.scenes)
        listed = listed || listedScene == m_currentSceneRelative;
    if (!listed)
        m_project.scenes.push_back(m_currentSceneRelative);
    m_project.modified = eg::CurrentUtcTimestamp();
    if (!SaveProject(m_project, &error)) {
        SetStatus(error);
        return false;
    }
    WriteCurrentProjectSettings();
    NoteSceneSaved(scene);
    SetStatus("Saved project '" + m_project.DisplayName() + "'");
    return true;
}

void EditorPanels::RequestSwitch(PendingProjectSwitch&& pending, const Scene& scene)
{
    m_pendingSwitch = std::move(pending);
    m_switchDecision = IsSceneDirty(scene) ? SwitchDecision::Pending : SwitchDecision::Discard;
    m_unsavedPromptRequested = false;
    m_unsavedPromptShown = false;
}

void EditorPanels::StageOpenLooseSceneFile(const std::filesystem::path& scenePath,
                                           const Scene& scene)
{
    Scene loaded;
    std::string error;
    if (!LoadScene(scenePath, loaded, &error)) {
        SetStatus("Could not open scene: " + error);
        return;
    }
    PendingProjectSwitch pending;
    pending.kind = PendingProjectSwitch::Kind::OpenLooseScene;
    pending.folder = scenePath;
    pending.scene = std::move(loaded);
    pending.sceneVersion = ReadSceneFormatVersion(scenePath).value_or(9);
    RequestSwitch(std::move(pending), scene);
}

void EditorPanels::StageOpenProject(const std::filesystem::path& manifestPath, const Scene& scene)
{
    eg::Project project;
    std::string error;
    if (!LoadProject(manifestPath, project, &error)) {
        SetStatus("Could not open project: " + error);
        return;
    }
    StageProjectOpen(std::move(project), scene);
}

void EditorPanels::StageProjectOpen(eg::Project&& project, const Scene& scene)
{
    // Editor settings are best-effort: a missing or unreadable
    // settings/editor.json must never block opening the project.
    eg::EditorSettings settings;
    std::string settingsError;
    const bool hasSettings = LoadEditorSettings(
        project.rootPath / "settings" / "editor.json", settings, &settingsError);

    std::string startup = project.startupScene;
    if (hasSettings && !settings.lastScene.empty() &&
        std::find(project.scenes.begin(), project.scenes.end(), settings.lastScene) !=
            project.scenes.end())
        startup = settings.lastScene;
    if (startup.empty() && !project.scenes.empty())
        startup = project.scenes.front();
    if (startup.empty()) {
        SetStatus("Project '" + project.DisplayName() + "' has no scenes to open.");
        return;
    }
    const auto sceneAbsolute = ResolveProjectPath(project.rootPath, startup);
    if (!sceneAbsolute.has_value()) {
        SetStatus("Project startup scene path is invalid: " + startup);
        return;
    }
    Scene loaded;
    std::string error;
    if (!LoadScene(*sceneAbsolute, loaded, &error)) {
        SetStatus("Could not load the project startup scene: " + error);
        return;
    }
    PendingProjectSwitch pending;
    pending.kind = PendingProjectSwitch::Kind::OpenProject;
    pending.project = std::move(project);
    pending.scene = std::move(loaded);
    pending.sceneRelative = startup;
    pending.sceneVersion = ReadSceneFormatVersion(*sceneAbsolute).value_or(8);
    if (hasSettings)
        pending.editorSettings = std::move(settings);
    RequestSwitch(std::move(pending), scene);
}

void EditorPanels::StageConvertLooseScene(const std::filesystem::path& folder, const Scene& scene)
{
    if (m_looseSceneAbsolutePath.empty()) {
        SetStatus("Load a loose scene file before converting.");
        return;
    }
    eg::Project converted;
    std::string error;
    if (!eg::ConvertSceneFileToProject(m_looseSceneAbsolutePath, folder, converted, &error)) {
        SetStatus("Convert to project failed: " + error);
        return;
    }
    StageProjectOpen(std::move(converted), scene);
}

void EditorPanels::StageProjectSceneSwitch(const std::filesystem::path& sceneAbsolute,
                                           const std::string& sceneRelative, const Scene& scene)
{
    Scene loaded;
    std::string error;
    if (!LoadScene(sceneAbsolute, loaded, &error)) {
        SetStatus("Could not load scene: " + error);
        return;
    }
    PendingProjectSwitch pending;
    pending.kind = PendingProjectSwitch::Kind::SwitchScene;
    pending.project = m_project;
    bool listed = false;
    for (const std::string& listedScene : pending.project.scenes)
        listed = listed || listedScene == sceneRelative;
    if (!listed)
        pending.project.scenes.push_back(sceneRelative);
    pending.scene = std::move(loaded);
    pending.sceneRelative = sceneRelative;
    pending.sceneVersion = ReadSceneFormatVersion(sceneAbsolute).value_or(8);
    RequestSwitch(std::move(pending), scene);
}

void EditorPanels::FinalizeSwitch(PendingProjectSwitch&& pending, Scene& scene,
                                  eg::render::IRenderer& renderer,
                                  const std::uintptr_t ownerWindow)
{
    switch (pending.kind) {
    case PendingProjectSwitch::Kind::OpenProject:
    case PendingProjectSwitch::Kind::SwitchScene:
        ApplyProjectSwitch(std::move(pending.project), std::move(pending.scene),
                           pending.sceneRelative, pending.sceneVersion, scene, renderer,
                           ownerWindow, pending.editorSettings);
        break;
    case PendingProjectSwitch::Kind::OpenLooseScene:
        ApplyLooseSceneOpen(std::move(pending.scene), pending.folder, scene, renderer,
                             ownerWindow);
        break;
    case PendingProjectSwitch::Kind::NewProject: {
        eg::Project created;
        std::string error;
        if (!CreateProject(pending.folder, created, &error)) {
            SetStatus("Could not create project: " + error);
            return;
        }
        const std::string startup = created.startupScene;
        const auto startupPath = ResolveProjectPath(created.rootPath, startup);
        Scene loaded;
        if (!startupPath.has_value() || !LoadScene(*startupPath, loaded, &error)) {
            SetStatus("Project created but its scene could not be loaded: " + error);
            return;
        }
        ApplyProjectSwitch(std::move(created), std::move(loaded), startup, 9, scene, renderer,
                           ownerWindow, std::nullopt);
        break;
    }
    case PendingProjectSwitch::Kind::NewSceneInProject: {
        eg::Project project = m_project;
        std::string relative;
        std::filesystem::path absolute;
        for (int number = 1; number < 1000; ++number) {
            relative = "scenes/Untitled " + std::to_string(number) + ".egscene";
            const auto resolved = ResolveProjectPath(project.rootPath, relative);
            if (!resolved.has_value())
                return;
            absolute = *resolved;
            std::error_code ec;
            if (!std::filesystem::exists(absolute, ec))
                break;
            relative.clear();
        }
        if (relative.empty()) {
            SetStatus("Could not find a free scene name in the project.");
            return;
        }
        Scene fresh;
        std::string error;
        if (!SaveScene(fresh, absolute, &error)) {
            SetStatus("Could not create the new scene: " + error);
            return;
        }
        project.scenes.push_back(relative);
        project.modified = eg::CurrentUtcTimestamp();
        if (!SaveProject(project, &error)) {
            SetStatus("Scene file created but could not be registered in the manifest: " +
                      error);
            return;
        }
        ApplyProjectSwitch(std::move(project), std::move(fresh), relative, 9, scene, renderer,
                           ownerWindow, std::nullopt);
        break;
    }
    }
}

void EditorPanels::ApplyProjectSwitch(
    eg::Project&& project, Scene&& loadedScene, const std::string& sceneRelative,
    const std::uint64_t sceneVersion, Scene& scene, eg::render::IRenderer& renderer,
    const std::uintptr_t ownerWindow, const std::optional<eg::EditorSettings>& editorSettings)
{
    WriteCurrentProjectSettings();
    if (m_runtimeSession.IsPlaying())
        m_runtimeSession.Stop();
    m_selectedObjectId = 0;
    m_selectedObjectIds.clear();
    m_propertyEditActive = false;
    m_propertyEditObjectId = 0;
    m_history.Clear();
    m_modelCache.Clear(renderer);
    for (const auto& entry : m_textureThumbnails) {
        if (entry.second != eg::render::InvalidTextureHandle)
            renderer.ReleaseTexture(entry.second);
    }
    m_textureThumbnails.clear();
    m_reportedMissingModels.clear();

    scene = std::move(loadedScene);
    m_project = std::move(project);
    m_hasProject = true;
    m_currentSceneRelative = sceneRelative;
    m_openSceneVersion = sceneVersion;
    m_currentSceneAbsolutePath =
        ResolveProjectPath(m_project.rootPath, sceneRelative).value_or(std::filesystem::path{});
    NoteSceneSaved(scene);
    m_looseSceneAbsolutePath.clear();
    if (editorSettings.has_value())
        ApplyEditorSettings(*editorSettings);
    {
        std::error_code ec;
        std::filesystem::create_directories(m_project.rootPath / "settings", ec);
        m_projectIniPath = eg::PathToUtf8(m_project.rootPath / "settings" / "imgui.ini");
        ImGui::GetIO().IniFilename = m_projectIniPath.c_str();
    }
    std::snprintf(m_scenePath, sizeof(m_scenePath), "%s", sceneRelative.c_str());
    RecordRecentProject(m_project.manifestPath);
    UpdateWindowTitle(ownerWindow, false);
    SetStatus("Opened project '" + m_project.DisplayName() + "'");
}

void EditorPanels::ApplyLooseSceneOpen(Scene&& loadedScene,
                                       const std::filesystem::path& scenePath, Scene& scene,
                                       eg::render::IRenderer& renderer,
                                       const std::uintptr_t ownerWindow)
{
    WriteCurrentProjectSettings();
    if (m_runtimeSession.IsPlaying())
        m_runtimeSession.Stop();
    m_selectedObjectId = 0;
    m_selectedObjectIds.clear();
    m_propertyEditActive = false;
    m_propertyEditObjectId = 0;
    m_history.Clear();
    m_modelCache.Clear(renderer);
    for (const auto& entry : m_textureThumbnails) {
        if (entry.second != eg::render::InvalidTextureHandle)
            renderer.ReleaseTexture(entry.second);
    }
    m_textureThumbnails.clear();
    m_reportedMissingModels.clear();

    scene = std::move(loadedScene);
    DetachProject();
    std::error_code ec;
    m_looseSceneAbsolutePath = std::filesystem::absolute(scenePath, ec);
    if (ec)
        m_looseSceneAbsolutePath = scenePath;
    m_openSceneVersion = ReadSceneFormatVersion(m_looseSceneAbsolutePath).value_or(9);
    NoteSceneSaved(scene);
    std::snprintf(m_scenePath, sizeof(m_scenePath), "%s",
                  eg::PathToUtf8(m_looseSceneAbsolutePath).c_str());
    {
        const auto storage = RecentScenesStoragePath();
        if (!storage.empty())
            m_recentScenes.Record(m_looseSceneAbsolutePath, storage);
    }
    UpdateWindowTitle(ownerWindow, false);
    SetStatus(std::string("Loaded ") + m_scenePath);
}

void EditorPanels::PerformSaveAs(const std::filesystem::path& folder, Scene& scene,
                                 eg::render::IRenderer& renderer,
                                 const std::uintptr_t ownerWindow)
{
    (void)renderer; // Relative references stay identical in the copy; caches remain valid.
    if (!m_hasProject) {
        SetStatus("Open a project before using Save As.");
        return;
    }
    const std::string folderName = eg::PathToUtf8(folder.filename());
    if (!eg::IsSafeProjectFileName(folderName)) {
        SetStatus("Folder name '" + folderName + "' is not a safe project name.");
        return;
    }
    if (IsSceneDirty(scene) && !SaveCurrentSceneAndProject(scene))
        return;

    std::string error;
    if (!CopyProjectFolder(m_project.rootPath, folder, &error)) {
        SetStatus("Save As failed: " + error);
        return;
    }
    const std::filesystem::path oldManifest = folder / m_project.manifestPath.filename();
    eg::Project copied;
    if (!LoadProject(oldManifest, copied, &error)) {
        SetStatus("Project copied but its manifest could not be read back: " + error);
        return;
    }
    copied.name = folderName;
    copied.manifestPath = folder / eg::Utf8Path(folderName + ".egproj");
    copied.modified = eg::CurrentUtcTimestamp();
    if (!SaveProject(copied, &error)) {
        SetStatus("Project copied but its manifest could not be updated: " + error);
        return;
    }
    std::error_code ec;
    std::filesystem::remove(oldManifest, ec);
    m_project = std::move(copied);
    m_currentSceneAbsolutePath =
        ResolveProjectPath(m_project.rootPath, m_currentSceneRelative)
            .value_or(std::filesystem::path{});
    RecordRecentProject(m_project.manifestPath);
    UpdateWindowTitle(ownerWindow, false);
    SetStatus("Saved project copy to " + eg::PathToUtf8(folder));
}

void EditorPanels::DetachProject()
{
    m_hasProject = false;
    m_currentSceneRelative.clear();
    m_currentSceneAbsolutePath.clear();
    m_looseSceneAbsolutePath.clear();
    ImGui::GetIO().IniFilename = m_looseIniPath.c_str();
    UpdateWindowTitle(m_ownerWindow, false);
}

void EditorPanels::UpdateWindowTitle(const std::uintptr_t ownerWindow, const bool dirty)
{
    std::string title =
        m_hasProject ? ("EG Engine - " + m_project.DisplayName()) : "EG Engine";
    if (dirty)
        title += " *";
    if (title == m_lastWindowTitle)
        return;
    m_lastWindowTitle = title;
#ifdef _WIN32
    SetWindowTextW(reinterpret_cast<HWND>(ownerWindow), Utf8ToWide(title).c_str());
#else
    (void)ownerWindow;
#endif
}

void EditorPanels::EnsureRecentProjectsLoaded()
{
    if (m_recentProjectsLoaded)
        return;
    const auto storage = RecentProjectsStoragePath();
    if (!storage.empty())
        m_recentProjects.Load(storage);
    m_recentProjectsLoaded = true;
}

void EditorPanels::RecordRecentProject(const std::filesystem::path& manifestPath)
{
    EnsureRecentProjectsLoaded();
    const auto storage = RecentProjectsStoragePath();
    if (!storage.empty())
        m_recentProjects.Record(manifestPath, storage);
}

eg::EditorSettings EditorPanels::CaptureEditorSettings() const
{
    eg::EditorSettings settings;
    settings.hasCamera = true;
    settings.cameraPosition = m_camera.Position();
    settings.cameraForward = m_camera.Forward();
    settings.cameraPivot = m_camera.Pivot();
    settings.showGrid = m_showViewportGrid;
    settings.snapEnabled = m_snapEnabled;
    switch (m_gizmoMode) {
    case GizmoMode::Hand: settings.gizmoMode = "hand"; break;
    case GizmoMode::Translate: settings.gizmoMode = "translate"; break;
    case GizmoMode::Rotate: settings.gizmoMode = "rotate"; break;
    case GizmoMode::Scale: settings.gizmoMode = "scale"; break;
    case GizmoMode::Universal: settings.gizmoMode = "universal"; break;
    }
    return settings;
}

void EditorPanels::ApplyEditorSettings(const eg::EditorSettings& settings)
{
    if (settings.hasCamera) {
        m_camera.SetOrbitPivot(settings.cameraPivot, false);
        m_camera.SetPose(settings.cameraPosition, settings.cameraForward);
    }
    m_showViewportGrid = settings.showGrid;
    m_snapEnabled = settings.snapEnabled;
    if (settings.gizmoMode == "hand")
        m_gizmoMode = GizmoMode::Hand;
    else if (settings.gizmoMode == "rotate")
        m_gizmoMode = GizmoMode::Rotate;
    else if (settings.gizmoMode == "scale")
        m_gizmoMode = GizmoMode::Scale;
    else if (settings.gizmoMode == "universal")
        m_gizmoMode = GizmoMode::Universal;
    else
        m_gizmoMode = GizmoMode::Translate;
}

void EditorPanels::WriteCurrentProjectSettings() const
{
    if (!m_hasProject)
        return;
    eg::EditorSettings settings = CaptureEditorSettings();
    settings.lastScene = m_currentSceneRelative;
    std::string error;
    // Best effort: losing view state must never block saving or switching.
    SaveEditorSettings(settings, m_project.rootPath / "settings" / "editor.json", &error);
}

std::filesystem::path EditorPanels::CurrentSceneDirectory() const
{
    if (m_hasProject) {
        if (const auto absolute =
                ResolveProjectPath(m_project.rootPath, m_currentSceneRelative))
            return absolute->parent_path();
        return m_project.rootPath;
    }
    return Utf8Path(m_scenePath).parent_path();
}

std::filesystem::path EditorPanels::AssetBaseDirectory() const
{
    if (m_hasProject && m_openSceneVersion >= 9)
        return m_project.rootPath;
    return CurrentSceneDirectory();
}

std::optional<FileDialogResult> EditorPanels::TakeFileDialogResult()
{
    if (m_fileDialogResults.empty())
        return std::nullopt;
    FileDialogResult result = std::move(m_fileDialogResults.front());
    m_fileDialogResults.pop_front();
    return result;
}

void EditorPanels::AddRawMouseDelta(const float deltaX, const float deltaY)
{
    m_rawMouseDeltaX += deltaX;
    m_rawMouseDeltaY += deltaY;
}

void EditorPanels::Draw(Scene& scene, SceneViewportRenderer& viewport,
                        eg::render::IRenderer& renderer)
{
    ImGuizmo::BeginFrame();
    m_frameTimeProfiler.AddSample(ImGui::GetIO().DeltaTime);
    const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(mainViewport->WorkPos);
    ImGui::SetNextWindowSize(mainViewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    constexpr ImGuiWindowFlags rootFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoSavedSettings;
    ImGui::Begin("EGEngineRoot", nullptr, rootFlags);

    m_frameDirty = IsSceneDirty(scene);
    UpdateWindowTitle(m_ownerWindow, m_frameDirty);
    DrawSceneToolbar(scene);
    DrawUnsavedChangesPrompt();
    m_runtimeSession.Advance(ImGui::GetIO().DeltaTime, [](Scene&, double) {});
    Scene& frameScene = m_runtimeSession.RuntimeScene() != nullptr
        ? *m_runtimeSession.RuntimeScene() : scene;

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0F, 0.0F));
    const ImVec2 available = ImGui::GetContentRegionAvail();
    constexpr float splitterSize = 6.0F;
    const float scale = std::clamp(available.x / 760.0F, 0.35F, 1.0F);
    const float minObjects = 160.0F * scale;
    const float minProperties = 260.0F * scale;
    const float minScene = 280.0F * scale;
    const float maxObjects = (std::max)(minObjects,
        available.x - minProperties - minScene - splitterSize * 2.0F);
    m_objectsPanelWidth = std::clamp(m_objectsPanelWidth, minObjects, maxObjects);
    const float maxProperties = (std::max)(minProperties,
        available.x - m_objectsPanelWidth - minScene - splitterSize * 2.0F);
    m_propertiesPanelWidth = std::clamp(m_propertiesPanelWidth, minProperties, maxProperties);
    const float sceneWidth = (std::max)(1.0F,
        available.x - m_objectsPanelWidth - m_propertiesPanelWidth - splitterSize * 2.0F);
    const float minSceneHeight = (std::min)(120.0F,
        (std::max)(1.0F, available.y - 54.0F));
    const float maxConsoleHeight = (std::max)(48.0F,
        (std::min)(available.y - minSceneHeight - splitterSize, available.y * 0.5F));
    const float consoleHeight = std::clamp(m_consolePanelHeight, 48.0F, maxConsoleHeight);
    const float sceneHeight = (std::max)(minSceneHeight,
        available.y - consoleHeight - splitterSize);

    ImGui::BeginChild("ObjectsPanelHost", ImVec2(m_objectsPanelWidth, sceneHeight),
                      ImGuiChildFlags_Borders);
    DrawObjectList(frameScene);
    ImGui::EndChild();
    ImGui::SameLine(0.0F, 0.0F);
    m_objectsPanelWidth = std::clamp(m_objectsPanelWidth +
        DrawSplitter("ObjectsSceneSplitter", ImVec2(splitterSize, sceneHeight), true),
        minObjects, maxObjects);
    ImGui::SameLine(0.0F, 0.0F);
    ImGui::BeginChild("ScenePanelHost", ImVec2(sceneWidth, sceneHeight),
                      ImGuiChildFlags_Borders);
    DrawViewport(frameScene, viewport, renderer);
    ImGui::EndChild();
    ImGui::SameLine(0.0F, 0.0F);
    m_propertiesPanelWidth = std::clamp(m_propertiesPanelWidth -
        DrawSplitter("ScenePropertiesSplitter", ImVec2(splitterSize, sceneHeight), true),
        minProperties, maxProperties);
    ImGui::SameLine(0.0F, 0.0F);
    ImGui::BeginChild("PropertiesPanelHost", ImVec2(m_propertiesPanelWidth, sceneHeight),
                      ImGuiChildFlags_Borders);
    DrawProperties(frameScene, renderer);
    ImGui::EndChild();

    const float consoleDragDelta =
        DrawSplitter("MainConsoleSplitter", ImVec2(available.x, splitterSize), false);
    m_consolePanelHeight = std::clamp(m_consolePanelHeight - consoleDragDelta,
        48.0F, maxConsoleHeight);
    DrawConsole(consoleHeight);
    ImGui::PopStyleVar();
    ImGui::End();
    ImGui::PopStyleVar(2);

    if (!m_importDialog.IsOpen() && !m_fileDialogResults.empty() &&
        m_fileDialogResults.front().purpose == FileDialogPurpose::ImportFbx) {
        if (const auto result = TakeFileDialogResult(); result && result->path)
            m_importDialog.BeginImport(*result->path);
    }
    m_importDialog.Draw(renderer, m_modelCache);
    if (const auto slot = m_importDialog.TakeReplaceMaterialRequest(); slot) {
        m_pendingImportMaterialSlot = *slot;
        QueueFileDialog(FileDialogPurpose::ReplaceImportMaterial);
    }
    if (m_importDialog.ConsumeApplyRequest())
        ApplyModelImport(scene);
}

void EditorPanels::DrawSceneToolbar(Scene& scene)
{
    ImGuiIO& io = ImGui::GetIO();
    if (!m_recentScenesLoaded) {
        const auto storage = RecentScenesStoragePath();
        if (!storage.empty()) m_recentScenes.Load(storage);
        m_recentScenesLoaded = true;
    }
    EnsureRecentProjectsLoaded();
    const auto recordRecentScene = [this]() {
        const auto storage = RecentScenesStoragePath();
        if (!storage.empty()) m_recentScenes.Record(Utf8Path(m_scenePath), storage);
    };
    const bool command = io.KeyCtrl || io.KeySuper;
    const bool shortcutAllowed = !m_runtimeSession.IsPlaying() && !io.WantTextInput &&
        !ImGui::IsAnyItemActive() && !ImGuizmo::IsUsing() && !m_addLightPopupOpen;
    // repeat=false: holding a shortcut key must not fire the action over
    // and over (each save rewrites the file and appends a console line).
    const bool saveShortcut =
        shortcutAllowed && command && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false);
    const bool saveAsShortcut =
        shortcutAllowed && command && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false);
    const bool openShortcut =
        shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_O, false);
    const bool newProjectShortcut =
        shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_N, false);

    const auto doSave = [&]() {
        // First save of a scene that has no file yet: let the user pick where
        // it lives. Later saves go straight back to that path.
        if (!m_hasProject &&
            (m_looseSceneAbsolutePath.empty() || m_scenePath[0] == '\0')) {
            QueueFileDialog(FileDialogPurpose::SaveLooseScene);
            SetStatus("Choose where to save the scene");
            return;
        }
        if (SaveCurrentSceneAndProject(scene) && !m_hasProject)
            recordRecentScene();
    };
    const auto doSaveAs = [&]() {
        if (m_hasProject)
            QueueFileDialog(FileDialogPurpose::SaveAsFolder);
        else
            SetStatus("Open a project before using Save As.");
    };
    const auto doOpenProject = [&]() { QueueFileDialog(FileDialogPurpose::OpenProjectFile); };
    const auto doNewProject = [&]() { QueueFileDialog(FileDialogPurpose::NewProjectFolder); };
    const auto doLoad = [&]() {
        if (m_scenePath[0] == '\0')
            return;
        const std::filesystem::path requested = Utf8Path(m_scenePath);
        if (HasProjectManifestExtension(requested)) {
            StageOpenProject(requested, scene);
        } else if (m_hasProject) {
            const auto relative = eg::NormalizeProjectRelativePath(m_scenePath);
            if (!relative.has_value()) {
                SetStatus(std::string("Scene path must be project-relative: ") + m_scenePath);
            } else if (const auto absolute =
                           eg::ResolveProjectPath(m_project.rootPath, *relative)) {
                StageProjectSceneSwitch(*absolute, *relative, scene);
            } else {
                SetStatus("Scene path is invalid: " + *relative);
            }
        } else if (LoadScene(Utf8Path(m_scenePath), scene, &m_status)) {
            DetachProject();
            recordRecentScene();
            m_history.Clear();
            m_propertyEditActive = false;
            m_propertyEditObjectId = 0;
            m_selectedObjectId = 0;
            m_selectedObjectIds.clear();
            NoteSceneSaved(scene);
            {
                std::error_code ec;
                m_looseSceneAbsolutePath = std::filesystem::absolute(requested, ec);
                if (ec)
                    m_looseSceneAbsolutePath = requested;
            }
            m_openSceneVersion = ReadSceneFormatVersion(requested).value_or(9);
            SetStatus(std::string("Loaded ") + m_scenePath);
        } else {
            SetStatus(m_status);
        }
    };
    const auto doNewScene = [&]() {
        if (m_hasProject) {
            PendingProjectSwitch pending;
            pending.kind = PendingProjectSwitch::Kind::NewSceneInProject;
            RequestSwitch(std::move(pending), scene);
        } else {
            const SceneSnapshot before = CaptureSceneSnapshot(scene);
            scene.ReplaceObjects({});
            scene.ReplaceHemisphereLights({});
            m_propertyEditActive = false;
            m_propertyEditObjectId = 0;
            m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
            m_selectedObjectId = 0;
            m_selectedObjectIds.clear();
            NoteSceneSaved(scene);
            m_looseSceneAbsolutePath.clear();
            m_openSceneVersion = 9;
            SetStatus("New scene");
        }
    };
    if (saveShortcut)
        doSave();
    if (saveAsShortcut)
        doSaveAs();
    if (openShortcut)
        doOpenProject();
    if (newProjectShortcut)
        doNewProject();

    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const auto buttonWidth = [](const char* label) {
        return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0F;
    };
    const float wLoad = buttonWidth("Load");
    const float wNewSceneBtn = buttonWidth("New Scene");
    const float wNewProjectBtn = buttonWidth("New Project");
    const float wOpenProjectBtn = buttonWidth("Open Project");
    const float wSaveAsBtn = buttonWidth("Save As");
    const float wSaveBtn = buttonWidth("Save");
    const float rightGroupWidth =
        wNewSceneBtn + wNewProjectBtn + wOpenProjectBtn + wSaveAsBtn + wSaveBtn + spacing * 4.0F;
    const float available = ImGui::GetContentRegionAvail().x;
    const float sceneFieldWidth = std::clamp(available * 0.24F, 128.0F, 250.0F);
    float comboWidth = std::clamp(available * 0.23F, 160.0F, 300.0F);
    bool collapseRightGroup = false;
    if (sceneFieldWidth + spacing + wLoad + spacing + comboWidth + spacing + rightGroupWidth >
        available) {
        comboWidth =
            (std::max)(140.0F, available - sceneFieldWidth - wLoad - spacing * 4.0F - rightGroupWidth);
        if (sceneFieldWidth + spacing + wLoad + spacing + comboWidth + spacing + rightGroupWidth >
            available)
            collapseRightGroup = true;
    }
    const float rightWidth = collapseRightGroup ? buttonWidth("...") : rightGroupWidth;
    ImGui::SetNextItemWidth(sceneFieldWidth);
    ImGui::InputText("Scene file", m_scenePath, sizeof(m_scenePath));
    ImGui::SameLine();
    ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
    if (ImGui::Button("Load", ImVec2(wLoad, 0.0F)))
        doLoad();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(comboWidth);
    const std::string comboPreview = m_hasProject ? m_project.DisplayName() : "Recent projects";
    if (ImGui::BeginCombo("##ProjectSwitcher", comboPreview.c_str())) {
        for (const std::filesystem::path& recent : m_recentProjects.Paths()) {
            const bool selected = m_hasProject && recent == m_project.manifestPath;
            if (ImGui::Selectable(eg::PathToUtf8(recent.stem()).c_str(), selected))
                StageOpenProject(recent, scene);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", eg::PathToUtf8(recent).c_str());
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - rightWidth);
    if (!collapseRightGroup) {
        if (ImGui::Button("New Scene", ImVec2(wNewSceneBtn, 0.0F)))
            doNewScene();
        ImGui::SameLine();
        if (ImGui::Button("New Project", ImVec2(wNewProjectBtn, 0.0F)))
            doNewProject();
        ImGui::SameLine();
        if (ImGui::Button("Open Project", ImVec2(wOpenProjectBtn, 0.0F)))
            doOpenProject();
        ImGui::SameLine();
        if (ImGui::Button("Save As", ImVec2(wSaveAsBtn, 0.0F)))
            doSaveAs();
        ImGui::SameLine();
        if (ImGui::Button("Save", ImVec2(wSaveBtn, 0.0F)))
            doSave();
    } else if (ImGui::BeginMenu("...")) {
        if (ImGui::MenuItem("New Scene"))
            doNewScene();
        if (ImGui::MenuItem("New Project"))
            doNewProject();
        if (ImGui::MenuItem("Open Project"))
            doOpenProject();
        if (ImGui::MenuItem("Save As"))
            doSaveAs();
        if (ImGui::MenuItem("Save"))
            doSave();
        ImGui::EndMenu();
    }
    ImGui::EndDisabled();
    ImGui::NewLine();
    ToolbarFlow toolbar;
    if (!m_runtimeSession.IsPlaying()) {
        toolbar.Place(62.0F);
        if (ImGui::Button("Play")) {
            m_runtimeSession.Start(scene);
            SetStatus("Play mode (fixed 60 Hz)");
        }
        toolbar.Record();
    } else {
        if (m_runtimeSession.IsPaused()) {
            toolbar.Place(76.0F);
            if (ImGui::Button("Resume")) {
                m_runtimeSession.Resume();
                SetStatus("Runtime resumed");
            }
            toolbar.Record();
        } else {
            toolbar.Place(68.0F);
            if (ImGui::Button("Pause")) {
                m_runtimeSession.Pause();
                SetStatus("Runtime paused");
            }
            toolbar.Record();
        }
        toolbar.Place(60.0F);
        if (ImGui::Button("Stop")) {
            m_runtimeSession.Stop();
            SetStatus("Edit mode");
        }
        toolbar.Record();
        toolbar.Place(112.0F);
        ImGui::TextDisabled("%llu fixed ticks",
                            static_cast<unsigned long long>(m_runtimeSession.TickCount()));
        toolbar.Record();
    }
    if (!m_hasProject && !m_looseSceneAbsolutePath.empty() && !m_runtimeSession.IsPlaying()) {
        toolbar.Place(158.0F);
        if (ImGui::Button("Convert to Project"))
            QueueFileDialog(FileDialogPurpose::ConvertProjectFolder);
        toolbar.Record();
    }
    {
        std::string statusText;
        if (m_hasProject) {
            statusText = "Project " + m_project.DisplayName();
            if (m_frameDirty)
                statusText += " *";
        }
        if (!m_status.empty()) {
            if (!statusText.empty())
                statusText += "  |  ";
            statusText += m_status;
        }
        if (!statusText.empty()) {
            const float statusWidth = ImGui::CalcTextSize(statusText.c_str()).x;
            toolbar.Place(statusWidth);
            ImGui::TextDisabled("%s", statusText.c_str());
        }
    }
    // Add Light sits at the far right of the toolbar row, past the status.
    {
        constexpr float addLightWidth = 96.0F;
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - addLightWidth);
        ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
        if (ImGui::Button("Add Light", ImVec2(addLightWidth, 0.0F))) {
            m_addLightPopupRequested = true;
            m_chooseLightOpen = false;
            m_pendingLightKind = PendingLightKind::None;
            m_newHemisphereLight = HemisphereLight{};
            m_newDirectionalLight = DirectionalLight{};
            m_editHemisphereLights.clear();
            m_editDirectionalLights.clear();
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) &&
            m_runtimeSession.IsPlaying())
            ImGui::SetTooltip("Cannot add lights while playing");
    }

    if (shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_Z)) {
        if (io.KeyShift) m_history.Redo(scene);
        else m_history.Undo(scene);
    } else if (shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_Y)) {
        m_history.Redo(scene);
    }
    if (scene.FindObject(m_selectedObjectId) == nullptr) {
        m_selectedObjectId = 0;
        m_selectedObjectIds.clear();
    }
    DrawAddLightPopup(scene);
}

void EditorPanels::DrawHemisphereLightFields(HemisphereLight& light)
{
    ImGui::Checkbox("Enabled", &light.enabled);
    char name[256]{};
    const auto nameLength = light.name.size() < sizeof(name) - 1
        ? light.name.size()
        : sizeof(name) - 1;
    light.name.copy(name, nameLength);
    if (ImGui::InputText("Name", name, sizeof(name)))
        light.name = name;
    ImGui::ColorEdit3("Sky Color", &light.skyColor.x);
    ImGui::ColorEdit3("Ground Color", &light.groundColor.x);
    NumericFloat("Intensity", light.intensity, 0.1F, 0.0F, 8.0F);
    ImGui::InputFloat3("Up Direction", &light.up.x);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Direction treated as sky-up; normalized on apply");
}

void EditorPanels::DrawDirectionalLightFields(DirectionalLight& light)
{
    ImGui::Checkbox("Enabled", &light.enabled);
    ImGui::ColorEdit3("Color", &light.color.x);
    NumericFloat("Intensity", light.intensity, 0.1F, 0.0F, 16.0F);
    ImGui::Checkbox("Shadows", &light.shadowsEnabled);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Cast shadows from this light (its own shadow map)");
    if (light.shadowsEnabled) {
        static const char* qualityItems[] = {"Low (512)", "Medium (1024)",
                                             "High (2048)"};
        int qualityValue = static_cast<int>(light.shadowQuality);
        ImGui::SetNextItemWidth(180.0F);
        if (ImGui::BeginCombo("Shadow Quality", qualityItems[qualityValue])) {
            for (int index = 0; index < 3; ++index) {
                if (ImGui::Selectable(qualityItems[index], index == qualityValue))
                    qualityValue = index;
            }
            ImGui::EndCombo();
        }
        light.shadowQuality = static_cast<ShadowQuality>(qualityValue);
        NumericFloat("Shadow Strength", light.shadowStrength, 0.05F, 0.0F, 1.0F);
        NumericFloat("Shadow Bias", light.shadowBias, 0.0005F, 0.0F, 0.1F, "%.4f");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "Raises the shadow threshold; increase if surfaces show stripes");
    }
    ImGui::Checkbox("Show Shadow Volume", &light.showShadowVolume);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Draw the aim box showing where this light points");
}

void EditorPanels::DrawAddLightPopup(Scene& scene)
{
    if (m_addLightPopupRequested) {
        ImGui::OpenPopup("Add Light");
        m_addLightPopupRequested = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),
                            ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    const bool open = ImGui::BeginPopupModal("Add Light", nullptr,
                                             ImGuiWindowFlags_AlwaysAutoResize);
    m_addLightPopupOpen = open;
    if (!open)
        return;

    constexpr float chooseWidth = 140.0F;
    ImGui::SetCursorPosX((ImGui::GetWindowContentRegionMax().x - chooseWidth) * 0.5F);
    if (ImGui::Button("Choose Light", ImVec2(chooseWidth, 0.0F)))
        m_chooseLightOpen = !m_chooseLightOpen;

    if (m_chooseLightOpen) {
        ImGui::Separator();
        if (ImGui::Button("Hemisphere Light"))
            m_pendingLightKind = PendingLightKind::Hemisphere;
        ImGui::SameLine();
        if (ImGui::Button("Directional Light"))
            m_pendingLightKind = PendingLightKind::Directional;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "Positioned and aimed in the viewport like other objects");
    }

    if (m_pendingLightKind == PendingLightKind::Hemisphere) {
        ImGui::SeparatorText("New Hemisphere Light");
        ImGui::PushID("newHemisphereLight");
        DrawHemisphereLightFields(m_newHemisphereLight);
        ImGui::PopID();
    } else if (m_pendingLightKind == PendingLightKind::Directional) {
        ImGui::SeparatorText("New Directional Light");
        ImGui::PushID("newDirectionalLight");
        DrawDirectionalLightFields(m_newDirectionalLight);
        ImGui::PopID();
    }

    ImGui::Separator();
    ImGui::BeginDisabled(m_pendingLightKind == PendingLightKind::None ||
                         m_runtimeSession.IsPlaying());
    if (ImGui::Button("Apply")) {
        if (!m_runtimeSession.IsPlaying()) {
            const SceneSnapshot before = CaptureSceneSnapshot(scene);
            if (m_pendingLightKind == PendingLightKind::Hemisphere) {
                HemisphereLight light = m_newHemisphereLight;
                light.up = NormalizeOr(light.up, {0.0F, 1.0F, 0.0F});
                if (light.name.empty())
                    light.name = "Hemisphere Light";
                const std::string baseName = light.name;
                std::uint32_t suffix = 2;
                while (std::any_of(scene.HemisphereLights().begin(),
                                   scene.HemisphereLights().end(),
                                   [&light](const HemisphereLight& existing) {
                                       return existing.name == light.name;
                                   })) {
                    light.name = baseName + " " + std::to_string(suffix++);
                }
                const std::uint64_t id = scene.AddHemisphereLight();
                if (HemisphereLight* stored = scene.FindHemisphereLight(id)) {
                    light.id = id;
                    *stored = light;
                    SetStatus("Added hemisphere light '" + light.name + "'");
                }
            } else if (m_pendingLightKind == PendingLightKind::Directional) {
                const std::uint64_t id = scene.AddDirectionalLight();
                if (SceneObject* created = scene.FindObject(id)) {
                    created->directionalLight = m_newDirectionalLight;
                    m_selectedObjectId = id;
                    m_selectedObjectIds = {id};
                    SetStatus("Added directional light '" + created->name + "'");
                }
            }
            m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
        }
        m_pendingLightKind = PendingLightKind::None;
        m_chooseLightOpen = false;
        m_newHemisphereLight = HemisphereLight{};
        m_newDirectionalLight = DirectionalLight{};
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        m_pendingLightKind = PendingLightKind::None;
        m_chooseLightOpen = false;
        m_newHemisphereLight = HemisphereLight{};
        m_newDirectionalLight = DirectionalLight{};
    }
    ImGui::SameLine();
    if (ImGui::Button("Close")) {
        m_pendingLightKind = PendingLightKind::None;
        m_chooseLightOpen = false;
        ImGui::CloseCurrentPopup();
    }

    // Existing lights: each entry edits a temporary copy; Apply writes it
    // back as one snapshot history step, Delete removes the light. IDs are
    // collected first because Apply/Delete mutate the underlying lists.
    ImGui::SeparatorText("Lights in Scene");
    bool anyLight = false;
    {
        std::vector<std::uint64_t> hemisphereIds;
        for (const HemisphereLight& light : scene.HemisphereLights())
            hemisphereIds.push_back(light.id);
        for (const std::uint64_t lightId : hemisphereIds) {
            HemisphereLight* stored = scene.FindHemisphereLight(lightId);
            if (stored == nullptr)
                continue;
            anyLight = true;
            HemisphereLight& edit =
                m_editHemisphereLights.try_emplace(lightId, *stored).first->second;
            ImGui::PushID(static_cast<int>(lightId & 0x7fffffffULL));
            if (ImGui::TreeNodeEx(stored->name.c_str())) {
                DrawHemisphereLightFields(edit);
                ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
                if (ImGui::Button("Apply")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    HemisphereLight updated = edit;
                    updated.id = lightId;
                    updated.up = NormalizeOr(updated.up, {0.0F, 1.0F, 0.0F});
                    if (updated.name.empty())
                        updated.name = stored->name;
                    const std::string baseName = updated.name;
                    std::uint32_t suffix = 2;
                    while (std::any_of(
                        scene.HemisphereLights().begin(),
                        scene.HemisphereLights().end(),
                        [&updated, lightId](const HemisphereLight& existing) {
                            return existing.id != lightId &&
                                existing.name == updated.name;
                        })) {
                        updated.name = baseName + " " + std::to_string(suffix++);
                    }
                    if (HemisphereLight* target = scene.FindHemisphereLight(lightId)) {
                        *target = updated;
                        edit = updated;
                        SetStatus("Updated hemisphere light '" + updated.name + "'");
                    }
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                }
                ImGui::SameLine();
                if (ImGui::Button("Delete")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::string deletedName = stored->name;
                    if (scene.RemoveHemisphereLight(lightId)) {
                        m_editHemisphereLights.erase(lightId);
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                        SetStatus("Deleted hemisphere light '" + deletedName + "'");
                    }
                }
                ImGui::EndDisabled();
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    {
        std::vector<std::uint64_t> directionalIds;
        for (const SceneObject& object : scene.Objects()) {
            if (object.type == ObjectType::DirectionalLight)
                directionalIds.push_back(object.id);
        }
        for (const std::uint64_t objectId : directionalIds) {
            SceneObject* object = scene.FindObject(objectId);
            if (object == nullptr)
                continue;
            anyLight = true;
            DirectionalLight& edit = m_editDirectionalLights
                .try_emplace(objectId, object->directionalLight)
                .first->second;
            ImGui::PushID(
                static_cast<int>((objectId ^ 0x40000000ULL) & 0x7fffffffULL));
            if (ImGui::TreeNodeEx(object->name.c_str())) {
                DrawDirectionalLightFields(edit);
                ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
                if (ImGui::Button("Apply")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    if (SceneObject* target = scene.FindObject(objectId)) {
                        target->directionalLight = edit;
                        SetStatus("Updated directional light '" + target->name + "'");
                    }
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                }
                ImGui::SameLine();
                if (ImGui::Button("Delete")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::string deletedName = object->name;
                    if (scene.RemoveObject(objectId)) {
                        m_editDirectionalLights.erase(objectId);
                        if (m_selectedObjectId == objectId)
                            m_selectedObjectId = 0;
                        std::erase(m_selectedObjectIds, objectId);
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                        SetStatus("Deleted directional light '" + deletedName + "'");
                    }
                }
                ImGui::EndDisabled();
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    if (!anyLight)
        ImGui::TextDisabled(
            "No lights yet: the default sun and ambient gradient are used.");

    ImGui::EndPopup();
}

void EditorPanels::SetStatus(std::string message)
{
    m_status = message;
    // Never flood the console with the same line back to back (a repeated
    // action or a per-frame warning would otherwise fill the log).
    if (!m_consoleMessages.empty() && m_consoleMessages.back() == message)
        return;
    m_consoleMessages.push_back(std::move(message));
    if (m_consoleMessages.size() > 100)
        m_consoleMessages.pop_front();
}

void EditorPanels::DrawConsole(const float height)
{
    if (!ImGui::BeginChild("ConsolePanel", ImVec2(0.0F, height), ImGuiChildFlags_Borders)) {
        ImGui::EndChild();
        return;
    }
    ImGui::TextUnformatted("Console / Log");
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) m_consoleMessages.clear();
    ImGui::Separator();
    for (const std::string& message : m_consoleMessages)
        ImGui::TextWrapped("%s", message.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        ImGui::SetScrollHereY(1.0F);
    ImGui::EndChild();
}

void EditorPanels::DrawObjectList(Scene& scene)
{
    ImGui::BeginChild("ObjectsPanel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    if (ImGui::BeginTabBar("ObjectsLibraryTabs")) {
    if (ImGui::BeginTabItem("Objects")) {

    ImGui::TextUnformatted("Objects");
    if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_SCENE_OBJECT");
            payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
            const auto childId = *static_cast<const std::uint64_t*>(payload->Data);
            const SceneSnapshot before = CaptureSceneSnapshot(scene);
            if (scene.SetParent(childId, 0)) m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
        } else if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_LIBRARY_TEMPLATE");
                   payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
            const auto templateId = *static_cast<const std::uint64_t*>(payload->Data);
            const SceneSnapshot before = CaptureSceneSnapshot(scene);
            const std::uint64_t id = scene.Instantiate(templateId);
            if (id != 0) {
                m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                m_selectedObjectId = id;
                m_selectedObjectIds = {id};
            }
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::Separator();
    if (ImGui::BeginPopupContextWindow("ObjectListContext", ImGuiPopupFlags_MouseButtonRight)) {
        if (ImGui::BeginMenu("Add Object")) {
        if (ImGui::BeginMenu("Default Shapes")) {
            const auto addObject = [this, &scene](const ObjectType type) {
                const SceneSnapshot before = CaptureSceneSnapshot(scene);
                const std::uint64_t templateId = scene.FindOrCreateTemplate(type);
                const std::uint64_t id = scene.Instantiate(templateId);
                if (!m_runtimeSession.IsPlaying())
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                m_selectedObjectId = id;
                m_selectedObjectIds = {id};
            };
            if (ImGui::MenuItem("Cube"))
                addObject(ObjectType::Cube);
            if (ImGui::MenuItem("Capsule"))
                addObject(ObjectType::Capsule);
            if (ImGui::MenuItem("Sphere"))
                addObject(ObjectType::Sphere);
            if (ImGui::MenuItem("Plane"))
                addObject(ObjectType::Plane);
            if (ImGui::MenuItem("Cylinder"))
                addObject(ObjectType::Cylinder);
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("3D Model...", nullptr, false,
                            !m_runtimeSession.IsPlaying() && !m_importDialog.IsOpen()))
            QueueFileDialog(FileDialogPurpose::ImportFbx);
        ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }

    ImGui::TextWrapped("Right-click to add an object");
    ImGui::TextWrapped("Ctrl/Shift-click to select multiple");
    ImGui::Separator();
    // One row per Library master here: the first instance (in scene
    // order) stands for the group and carries the copy count; later
    // copies are not listed separately in Objects (they stay in the
    // scene, selectable in the viewport, and counted in the Library).
    std::unordered_map<std::uint64_t, std::uint64_t> masterRepresentative;
    for (const SceneObject& entry : scene.Objects()) {
        if (entry.templateId != 0)
            masterRepresentative.try_emplace(entry.templateId, entry.id);
    }
    const auto drawTree = [this, &scene, &masterRepresentative](auto&& self,
                                                                const std::uint64_t parentId,
                                         const int depth,
                                         std::unordered_set<std::uint64_t>& visited) -> void {
        for (const SceneObject& object : scene.Objects()) {
            if (object.parentId != parentId || !visited.insert(object.id).second)
                continue;
            const bool selected = std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), object.id) !=
                m_selectedObjectIds.end() || object.id == m_selectedObjectId;
            if (object.templateId != 0) {
                const auto representative = masterRepresentative.find(object.templateId);
                if (representative != masterRepresentative.end() &&
                    representative->second != object.id) {
                    // Later copy of a master: no row of its own here, but
                    // keep any children visible at this level.
                    self(self, object.id, depth, visited);
                    continue;
                }
            }
            if (object.type == ObjectType::DirectionalLight &&
                !kShowDirectionalLightsInObjectList) {
                // Hidden by the toggle above; keep any children visible.
                self(self, object.id, depth, visited);
                continue;
            }
            ImGui::PushID(static_cast<int>(object.id & 0x7fffffff));
            ImGui::Indent(14.0F * static_cast<float>(depth));
            if (ImGui::Selectable(object.name.c_str(), selected)) {
                if (ImGui::GetIO().KeyCtrl) {
                    const auto it = std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), object.id);
                    if (it == m_selectedObjectIds.end()) {
                        m_selectedObjectIds.push_back(object.id);
                        m_selectedObjectId = object.id;
                    } else {
                        m_selectedObjectIds.erase(it);
                        if (m_selectedObjectId == object.id)
                            m_selectedObjectId = m_selectedObjectIds.empty() ? 0 : m_selectedObjectIds.back();
                    }
                } else if (ImGui::GetIO().KeyShift && m_selectedObjectId != 0) {
                    auto first = std::find_if(scene.Objects().begin(), scene.Objects().end(),
                        [this](const SceneObject& entry) { return entry.id == m_selectedObjectId; });
                    auto last = std::find_if(scene.Objects().begin(), scene.Objects().end(),
                        [&object](const SceneObject& entry) { return entry.id == object.id; });
                    if (first != scene.Objects().end() && last != scene.Objects().end()) {
                        if (first > last) std::swap(first, last);
                        m_selectedObjectIds.clear();
                        for (auto it = first; it <= last; ++it) m_selectedObjectIds.push_back(it->id);
                    }
                } else {
                    m_selectedObjectId = object.id;
                    m_selectedObjectIds = {object.id};
                }
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                Vec3 boundsCenter{};
                float boundsRadius = 0.5F;
                if (WorldBounds(object, MakeBoundsProvider(), boundsCenter, boundsRadius))
                    m_camera.Focus(boundsCenter, boundsRadius);
                else
                    m_camera.Focus(object.transform.position, 0.5F);
            }
            if (object.templateId != 0) {
                // Show how many copies this master has, right-aligned on
                // the row, so linked instances read as copies of one
                // original instead of unrelated objects.
                const std::size_t instanceCount = static_cast<std::size_t>(std::count_if(
                    scene.Objects().begin(), scene.Objects().end(),
                    [&object](const SceneObject& entry) {
                        return entry.templateId == object.templateId;
                    }));
                const std::string countText = "(" + std::to_string(instanceCount) + ")";
                const float countWidth = ImGui::CalcTextSize(countText.c_str()).x;
                ImGui::SameLine();
                ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - countWidth - 4.0F);
                ImGui::TextUnformatted(countText.c_str());
                if (ImGui::IsItemHovered()) {
                    std::string tip = "Library instance (" +
                        std::to_string(instanceCount) + " copies)";
                    if (const ObjectTemplate* master =
                            scene.FindTemplate(object.templateId);
                        master != nullptr && !master->name.empty())
                        tip = "Instance of '" + master->name + "' (" +
                            std::to_string(instanceCount) + " copies)";
                    ImGui::SetTooltip("%s", tip.c_str());
                }
            }
            if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("EG_SCENE_OBJECT", &object.id, sizeof(object.id));
                ImGui::TextUnformatted(object.name.c_str());
                ImGui::EndDragDropSource();
            }
            if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_SCENE_OBJECT");
                    payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
                    const auto childId = *static_cast<const std::uint64_t*>(payload->Data);
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    if (scene.SetParent(childId, object.id))
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                    else
                        SetStatus("Cannot parent an object to itself or one of its descendants");
                } else if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_LIBRARY_TEMPLATE");
                           payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
                    const auto templateId = *static_cast<const std::uint64_t*>(payload->Data);
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::uint64_t id = scene.Instantiate(templateId);
                    if (id != 0) {
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                        m_selectedObjectId = id;
                        m_selectedObjectIds = {id};
                    }
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::Unindent(14.0F * static_cast<float>(depth));
            ImGui::PopID();
            self(self, object.id, depth + 1, visited);
        }
    };
    std::unordered_set<std::uint64_t> visited;
    drawTree(drawTree, 0, 0, visited);
    ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Library")) {
        ImGui::TextUnformatted("Masters");
        ImGui::Separator();
        for (std::size_t index = 0; index < scene.Templates().size();) {
            const ObjectTemplate item = scene.Templates()[index];
            const std::size_t instanceCount = static_cast<std::size_t>(std::count_if(
                scene.Objects().begin(), scene.Objects().end(), [&item](const SceneObject& object) {
                    return object.templateId == item.id;
                }));
            ImGui::PushID(static_cast<int>(item.id & 0x7fffffff));
            const std::string label = item.name + "  (" + std::to_string(instanceCount) + ")";
            const bool activated = ImGui::Selectable(label.c_str());
            if (activated && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                const SceneSnapshot before = CaptureSceneSnapshot(scene);
                const std::uint64_t id = scene.Instantiate(item.id);
                if (id != 0) {
                    if (!m_runtimeSession.IsPlaying())
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                    m_selectedObjectId = id;
                    m_selectedObjectIds = {id};
                }
            }
            if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropSource()) {
                const std::uint64_t templateId = item.id;
                ImGui::SetDragDropPayload("EG_LIBRARY_TEMPLATE", &templateId,
                                          sizeof(templateId));
                ImGui::TextUnformatted(item.name.c_str());
                ImGui::EndDragDropSource();
            }
            bool removeTemplate = false;
            const std::string popupId = "LibraryTemplateContext" + std::to_string(item.id);
            if (ImGui::BeginPopupContextItem(popupId.c_str(), ImGuiPopupFlags_MouseButtonRight)) {
                if (ImGui::MenuItem("Add to Scene")) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::uint64_t id = scene.Instantiate(item.id);
                    if (id != 0) {
                        if (!m_runtimeSession.IsPlaying())
                            m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                        m_selectedObjectId = id;
                        m_selectedObjectIds = {id};
                    }
                }
                if (ImGui::MenuItem("Remove from Library", nullptr, false,
                                    instanceCount == 0))
                    removeTemplate = true;
                ImGui::EndPopup();
            }
            ImGui::PopID();
            // Individual copies are listed here in the Library (unlike
            // the Objects tab, which aggregates them into one row per
            // master). Clicking a copy selects it; double-click focuses.
            for (const SceneObject& instance : scene.Objects()) {
                if (instance.templateId != item.id) continue;
                ImGui::PushID(
                    static_cast<int>((instance.id ^ 0x40000000ULL) & 0x7fffffffULL));
                ImGui::Indent(14.0F);
                const bool instanceSelected =
                    std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(),
                              instance.id) != m_selectedObjectIds.end() ||
                    instance.id == m_selectedObjectId;
                if (ImGui::Selectable(instance.name.c_str(), instanceSelected)) {
                    m_selectedObjectId = instance.id;
                    m_selectedObjectIds = {instance.id};
                }
                if (ImGui::IsItemHovered() &&
                    ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    Vec3 boundsCenter{};
                    float boundsRadius = 0.5F;
                    if (WorldBounds(instance, MakeBoundsProvider(), boundsCenter,
                                    boundsRadius))
                        m_camera.Focus(boundsCenter, boundsRadius);
                    else
                        m_camera.Focus(instance.transform.position, 0.5F);
                }
                const std::string countText =
                    "(" + std::to_string(instanceCount) + ")";
                const float countWidth = ImGui::CalcTextSize(countText.c_str()).x;
                ImGui::SameLine();
                ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - countWidth - 4.0F);
                ImGui::TextUnformatted(countText.c_str());
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Instance of '%s' (%zu copies)",
                                      item.name.c_str(), instanceCount);
                ImGui::Unindent(14.0F);
                ImGui::PopID();
            }
            if (removeTemplate) {
                scene.Templates().erase(scene.Templates().begin() +
                                        static_cast<std::ptrdiff_t>(index));
                // Masters stay append-only while undo snapshots exist: restoring
                // a snapshot could resurrect instances of the removed master.
                // Removal is therefore not undoable and clears history (as load does).
                m_history.Clear();
                m_propertyEditActive = false;
                continue;
            }
            ++index;
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
    }
    ImGui::EndChild();
}

std::filesystem::path EditorPanels::ResolveModelPath(const SceneObject& object) const
{
    std::filesystem::path modelPath = Utf8Path(object.modelPath);
    if (modelPath.is_absolute()) return modelPath;
    if (m_hasProject && m_openSceneVersion >= 9) {
        if (const auto resolved = ResolveProjectPath(m_project.rootPath, object.modelPath))
            return *resolved;
    }
    const std::filesystem::path sceneDirectory = CurrentSceneDirectory();
    return sceneDirectory.empty() ? modelPath : sceneDirectory / modelPath;
}

void EditorPanels::EnsureModelsUploaded(const Scene& scene,
                                        eg::render::IRenderer& renderer)
{
    for (const SceneObject& object : scene.Objects()) {
        if (object.type != ObjectType::Model) continue;
        std::string error;
        if (m_modelCache.EnsureUploaded(object, ResolveModelPath(object), renderer, &error))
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

    if (m_hasProject)
        EnsureProjectRelativeReferences(scene);
    const std::filesystem::path sceneDirectory =
        m_hasProject ? m_project.rootPath : Utf8Path(m_scenePath).parent_path();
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

void EditorPanels::DrawViewport(Scene& scene, SceneViewportRenderer& viewport,
                                eg::render::IRenderer& renderer)
{
    ImGui::BeginChild("SceneViewportPanel", ImVec2(0.0F, 0.0F));
    ImGui::TextUnformatted("Scene");
    // Directional lights have no meaningful scale: while any light object
    // is in the selection, Scale/Universal are unavailable everywhere
    // (toolbar buttons, R/T shortcuts, gizmo operation, Properties).
    const bool selectionHasDirectionalLight = [&]() {
        const auto isDirectional = [&scene](const std::uint64_t id) {
            const SceneObject* object = scene.FindObject(id);
            return object != nullptr &&
                object->type == ObjectType::DirectionalLight;
        };
        if (isDirectional(m_selectedObjectId))
            return true;
        return std::any_of(m_selectedObjectIds.begin(), m_selectedObjectIds.end(),
                           isDirectional);
    }();
    if (selectionHasDirectionalLight &&
        (m_gizmoMode == GizmoMode::Scale || m_gizmoMode == GizmoMode::Universal))
        m_gizmoMode = GizmoMode::Translate;
    ToolbarFlow tools;
    if (m_hasProject) {
        tools.Place(190.0F);
        ImGui::SetNextItemWidth(180.0F);
        const std::string scenePreview =
            eg::PathToUtf8(Utf8Path(m_currentSceneRelative).stem());
        if (ImGui::BeginCombo("##SceneSwitcher", scenePreview.c_str())) {
            for (const std::string& listed : m_project.scenes) {
                const bool selected = listed == m_currentSceneRelative;
                if (ImGui::Selectable(eg::PathToUtf8(Utf8Path(listed).stem()).c_str(),
                                      selected) &&
                    !selected) {
                    if (const auto absolute =
                            eg::ResolveProjectPath(m_project.rootPath, listed))
                        StageProjectSceneSwitch(*absolute, listed, scene);
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", listed.c_str());
            }
            ImGui::EndCombo();
        }
        tools.Record();
    }
    const auto toolButton = [this, &tools](const char* label, const GizmoMode mode) {
        const float width = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0F;
        tools.Place(width);
        if (ImGui::Selectable(label, m_gizmoMode == mode, ImGuiSelectableFlags_None,
                              ImVec2(width, 0.0F)))
            m_gizmoMode = mode;
        tools.Record();
    };
    toolButton("Q Hand", GizmoMode::Hand);
    toolButton("W Move", GizmoMode::Translate);
    toolButton("E Rotate", GizmoMode::Rotate);
    ImGui::BeginDisabled(selectionHasDirectionalLight);
    toolButton("R Scale", GizmoMode::Scale);
    toolButton("T Universal", GizmoMode::Universal);
    ImGui::EndDisabled();
    if (selectionHasDirectionalLight &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Scale is unavailable while a directional light is selected");
    tools.Place(128.0F);
    if (ImGui::Button("Add 1000 Cubes")) {
        const SceneSnapshot before = CaptureSceneSnapshot(scene);
        for (int index = 0; index < 1000; ++index) {
            SceneObject& object = scene.AddObject(ObjectType::Cube);
            const int x = index % 10;
            const int z = (index / 10) % 10;
            const int y = index / 100;
            object.transform.position = {static_cast<float>(x) * 1.5F,
                static_cast<float>(y) * 1.5F, static_cast<float>(z) * 1.5F};
        }
        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
        SetStatus("Created 1000 cubes for viewport performance profiling");
    }
    tools.Record();
    ToolbarFlow viewOptions;
    viewOptions.Place(64.0F);
    if (ImGui::Button(m_localSpace ? "Local" : "Global")) m_localSpace = !m_localSpace;
    viewOptions.Record();
    viewOptions.Place(64.0F);
    if (ImGui::Button(m_useCenterPivot ? "Center" : "Pivot")) m_useCenterPivot = !m_useCenterPivot;
    viewOptions.Record();
    viewOptions.Place(106.0F);
    if (ImGui::Button(m_camera.Projection() == CameraProjection::Perspective ? "Perspective" : "Orthographic"))
        m_camera.ToggleProjection();
    viewOptions.Record();
    viewOptions.Place(52.0F);
    ImGui::Checkbox("Grid", &m_showViewportGrid);
    viewOptions.Record();
    viewOptions.Place(60.0F);
    ImGui::Checkbox("Stats", &m_showViewportStats);
    viewOptions.Record();
    viewOptions.Place(122.0F);
    if (ImGui::Button("Camera Settings")) ImGui::OpenPopup("CameraSettingsPopup");
    viewOptions.Record();
    if (ImGui::BeginPopup("CameraSettingsPopup")) {
        CameraSettings& settings = m_camera.Settings();
        NumericFloat("Speed", settings.moveSpeed, 0.1F, 0.1F, 500.0F);
        NumericFloat("Acceleration", settings.acceleration, 0.1F, 0.1F, 100.0F);
        ImGui::Checkbox("Smoothing", &settings.smoothing);
        NumericFloat("Field of view", settings.fieldOfViewDegrees, 0.5F, 10.0F, 120.0F);
        NumericFloat("Near clip", settings.nearClip, 0.01F, 0.01F, 10.0F);
        NumericFloat("Far clip", settings.farClip, 1.0F, 10.0F, 10000.0F);
        settings.nearClip = (std::max)(settings.nearClip, 0.01F);
        settings.farClip = (std::max)(settings.farClip, settings.nearClip + 0.01F);
        NumericFloat("Orthographic size", settings.orthographicSize, 0.1F, 0.05F, 10000.0F);
        ImGui::Checkbox("Invert X", &settings.invertX);
        ImGui::Checkbox("Invert Y", &settings.invertY);
        NumericFloat("Orbit sensitivity", settings.orbitSensitivity, 0.001F, 0.001F, 0.1F, "%.4f");
        NumericFloat("Pan sensitivity", settings.panSensitivity, 0.01F, 0.01F, 10.0F);
        if (ImGui::Button("Reset Camera")) m_camera.Reset();
        ImGui::EndPopup();
    }
    viewOptions.Place(80.0F);
    if (ImGui::Button("Snapping")) ImGui::OpenPopup("SnapSettingsPopup");
    viewOptions.Record();
    if (ImGui::BeginPopup("SnapSettingsPopup")) {
        ImGui::Checkbox("Enable snap", &m_snapEnabled);
        NumericFloat("Gizmo size", m_gizmoSettings.screenSize, 0.005F, 0.03F, 0.3F, "%.4f");
        NumericFloat("Move", m_gizmoSettings.moveSnap, 0.05F, 0.01F, 100.0F);
        NumericFloat("Rotate", m_gizmoSettings.rotateSnapDegrees, 1.0F, 1.0F, 180.0F, "%.1f");
        NumericFloat("Scale", m_gizmoSettings.scaleSnap, 0.01F, 0.01F, 10.0F);
        ImGui::EndPopup();
    }
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x > 1.0F && size.y > 1.0F) {
        const ImVec2 viewportPosition = ImGui::GetCursorScreenPos();
        const ImVec2 viewportBottomRight(viewportPosition.x + size.x, viewportPosition.y + size.y);
        const bool viewportHovered = ImGui::IsWindowHovered() &&
            ImGui::IsMouseHoveringRect(viewportPosition, viewportBottomRight) &&
            !ImGui::IsAnyItemActive();
        ImGuiIO& io = ImGui::GetIO();
        const bool cameraInputAllowed = !io.WantTextInput && !m_addLightPopupOpen;
        const bool viewportShortcutsAllowed = eg::editor::AllowViewportShortcuts(
            viewportHovered, io.WantTextInput, ImGui::IsAnyItemActive(), m_camera.IsFlying(),
            ImGuizmo::IsOver() || ImGuizmo::IsUsing()) &&
            !m_addLightPopupOpen;
        const float deltaTime = (std::min)(io.DeltaTime, 0.1F);

        CameraInput input{};
        input.deltaTime = deltaTime;
        input.viewportHeight = size.y;
        input.viewportHovered = viewportHovered;
        input.rightPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        input.rightDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
        input.leftPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        input.leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        input.middlePressed = ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
        input.middleDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
        input.alt = io.KeyAlt;
        input.control = io.KeyCtrl;
        input.shift = io.KeyShift;
        input.gizmoOver = ImGuizmo::IsOver();
        input.gizmoUsing = ImGuizmo::IsUsing();
        input.handTool = m_gizmoMode == GizmoMode::Hand;
        input.scroll = (viewportHovered || m_camera.IsFlying()) ? io.MouseWheel : 0.0F;
        input.mouseDeltaX = m_camera.IsFlying() ? m_rawMouseDeltaX : io.MouseDelta.x;
        input.mouseDeltaY = m_camera.IsFlying() ? m_rawMouseDeltaY : io.MouseDelta.y;
        if (cameraInputAllowed) {
            if (viewportHovered && ImGui::IsKeyPressed(ImGuiKey_F) && m_selectedObjectId != 0) {
                if (const SceneObject* selected = scene.FindObject(m_selectedObjectId)) {
                    Vec3 boundsCenter{};
                    float boundsRadius = 0.5F;
                    if (WorldBounds(*selected, MakeBoundsProvider(), boundsCenter,
                                    boundsRadius))
                        m_camera.Focus(boundsCenter, boundsRadius);
                    else
                        m_camera.Focus(selected->transform.position, 0.5F);
                }
            }
            if (viewportShortcutsAllowed && ImGui::IsKeyPressed(ImGuiKey_P, false))
                m_camera.ToggleProjection();
            input.moveForward = ImGui::IsKeyDown(ImGuiKey_W);
            input.moveBackward = ImGui::IsKeyDown(ImGuiKey_S);
            input.moveLeft = ImGui::IsKeyDown(ImGuiKey_A);
            input.moveRight = ImGui::IsKeyDown(ImGuiKey_D);
            input.moveDown = ImGui::IsKeyDown(ImGuiKey_Q);
            input.moveUp = ImGui::IsKeyDown(ImGuiKey_E);
        }
        m_camera.Update(input);
        if (viewportShortcutsAllowed) {
            const bool command = io.KeyCtrl || io.KeySuper;
            if (command && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
                if (scene.FindObject(m_selectedObjectId) != nullptr) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::uint64_t copyId = scene.DuplicateObject(m_selectedObjectId);
                    if (copyId != 0 && !m_runtimeSession.IsPlaying())
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                    if (copyId != 0) {
                        m_selectedObjectId = copyId;
                        m_selectedObjectIds = {copyId};
                    }
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                const std::vector<std::uint64_t> ids = m_selectedObjectIds.empty()
                    ? std::vector<std::uint64_t>{m_selectedObjectId} : m_selectedObjectIds;
                const SceneSnapshot before = CaptureSceneSnapshot(scene);
                for (const std::uint64_t id : ids) scene.RemoveObject(id);
                if (!m_runtimeSession.IsPlaying())
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                m_selectedObjectId = 0;
                m_selectedObjectIds.clear();
            }
        }
        m_rawMouseDeltaX = 0.0F;
        m_rawMouseDeltaY = 0.0F;

        viewport.UpdateCameraState(m_camera, size.x, size.y);
        renderer.ResizeViewport(static_cast<std::uint32_t>(size.x),
                                static_cast<std::uint32_t>(size.y));
        renderer.SetAssetBasePath(AssetBaseDirectory());
        EnsureModelsUploaded(scene, renderer);
        renderer.RenderScene(scene, m_camera);
        const auto textureId = reinterpret_cast<ImTextureID>(renderer.ViewportTexture());
        ImGui::Image(textureId, size);
        if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_LIBRARY_TEMPLATE");
                payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
                const auto templateId = *static_cast<const std::uint64_t*>(payload->Data);
                const SceneSnapshot before = CaptureSceneSnapshot(scene);
                const std::uint64_t id = scene.Instantiate(templateId);
                if (SceneObject* object = scene.FindObject(id)) {
                    Vec3 groundPosition{};
                    if (viewport.IntersectGroundPlane(io.MousePos.x, io.MousePos.y,
                            viewportPosition.x, viewportPosition.y, size.x, size.y,
                            groundPosition))
                        object->transform.position = groundPosition;
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                    m_selectedObjectId = id;
                    m_selectedObjectIds = {id};
                }
            }
            ImGui::EndDragDropTarget();
        }
        const bool viewportImageHovered = ImGui::IsItemHovered();
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(viewportPosition, viewportBottomRight, true);
        if (m_showViewportGrid) {
            constexpr int gridExtent = 24;
            for (int coordinate = -gridExtent; coordinate <= gridExtent; ++coordinate) {
                Vec3 first{};
                Vec3 second{};
                const float offset = static_cast<float>(coordinate);
                const ImU32 color = coordinate == 0 ? IM_COL32(114, 145, 170, 130)
                                                      : IM_COL32(130, 148, 166, 38);
                if (viewport.ProjectToScreen({offset, 0.0F, -gridExtent}, viewportPosition.x,
                        viewportPosition.y, size.x, size.y, first) &&
                    viewport.ProjectToScreen({offset, 0.0F, gridExtent}, viewportPosition.x,
                        viewportPosition.y, size.x, size.y, second))
                    drawList->AddLine({first.x, first.y}, {second.x, second.y}, color, 1.0F);
                if (viewport.ProjectToScreen({-gridExtent, 0.0F, offset}, viewportPosition.x,
                        viewportPosition.y, size.x, size.y, first) &&
                    viewport.ProjectToScreen({gridExtent, 0.0F, offset}, viewportPosition.x,
                        viewportPosition.y, size.x, size.y, second))
                    drawList->AddLine({first.x, first.y}, {second.x, second.y}, color, 1.0F);
            }
        }
        if (m_showViewportStats) {
            const ImGuiIO& statsIo = ImGui::GetIO();
            const eg::render::RendererStats stats = renderer.Stats();
            char overlay[160]{};
            const FrameTimeSummary timing = m_frameTimeProfiler.Summary();
            std::snprintf(overlay, sizeof(overlay),
                "%.1f FPS | frame %.2f ms (avg %.2f / p95 %.2f) | objects %zu | draws %u | %s",
                statsIo.Framerate, statsIo.DeltaTime * 1000.0F, timing.averageMilliseconds,
                timing.p95Milliseconds, scene.Objects().size(), stats.drawCalls,
                renderer.ActiveBackend());
            const ImVec2 textPosition(viewportPosition.x + 10.0F, viewportPosition.y + 10.0F);
            const ImVec2 textSize = ImGui::CalcTextSize(overlay);
            drawList->AddRectFilled({textPosition.x - 5.0F, textPosition.y - 3.0F},
                {textPosition.x + textSize.x + 5.0F, textPosition.y + textSize.y + 3.0F},
                IM_COL32(12, 14, 18, 190), 3.0F);
            drawList->AddText(textPosition, IM_COL32(235, 240, 245, 255), overlay);
        }
        // Directional light markers: a disc with short rays plus a whisker
        // along the travel direction, drawn in screen space only (no scene
        // geometry, no depth test). Disabled lights render dimmed.
        for (const SceneObject& object : scene.Objects()) {
            if (object.type != ObjectType::DirectionalLight)
                continue;
            Vec3 screen{};
            if (!viewport.ProjectToScreen(object.transform.position, viewportPosition.x,
                                          viewportPosition.y, size.x, size.y, screen))
                continue;
            const ImVec2 center{screen.x, screen.y};
            const bool lightEnabled = object.directionalLight.enabled;
            const ImU32 discColor = lightEnabled ? IM_COL32(255, 214, 64, 255)
                                                 : IM_COL32(140, 140, 140, 255);
            const ImU32 rayColor = lightEnabled ? IM_COL32(255, 214, 64, 220)
                                                : IM_COL32(140, 140, 140, 200);
            constexpr float discRadius = 7.0F;
            constexpr float rayInner = 10.0F;
            constexpr float rayOuter = 14.0F;
            for (int ray = 0; ray < 8; ++ray) {
                const float angle = static_cast<float>(ray) * 0.78539816F;
                const ImVec2 direction{std::cos(angle), std::sin(angle)};
                drawList->AddLine({center.x + direction.x * rayInner,
                                   center.y + direction.y * rayInner},
                                  {center.x + direction.x * rayOuter,
                                   center.y + direction.y * rayOuter},
                                  rayColor, 1.5F);
            }
            drawList->AddCircleFilled(center, discRadius, discColor);
            drawList->AddCircle(center, discRadius, IM_COL32(40, 32, 8, 255), 0, 1.5F);
            // Direction whisker: project a point one unit along the travel
            // direction and draw a short pointer from the disc edge.
            const Vec3& position = object.transform.position;
            const Vec3 travel = DirectionFromEulerDegrees(object.transform.rotation);
            Vec3 endScreen{};
            const Vec3 endWorld{position.x + travel.x, position.y + travel.y,
                                position.z + travel.z};
            if (viewport.ProjectToScreen(endWorld, viewportPosition.x, viewportPosition.y,
                                         size.x, size.y, endScreen)) {
                const float dx = endScreen.x - center.x;
                const float dy = endScreen.y - center.y;
                const float length = std::sqrt(dx * dx + dy * dy);
                if (length > 1.0e-3F) {
                    const float ux = dx / length;
                    const float uy = dy / length;
                    drawList->AddLine({center.x + ux * (discRadius + 2.0F),
                                       center.y + uy * (discRadius + 2.0F)},
                                      {center.x + ux * (rayOuter + 8.0F),
                                       center.y + uy * (rayOuter + 8.0F)},
                                      rayColor, 1.5F);
                }
            }
            // Shadow-volume box: the fitted ortho box this light covers,
            // drawn as a wireframe plus an axis line from the icon through
            // the box center, so the aim direction reads at a glance.
            if (object.directionalLight.showShadowVolume) {
                eg::Vec3 boundsMin{(std::numeric_limits<float>::max)(),
                                   (std::numeric_limits<float>::max)(),
                                   (std::numeric_limits<float>::max)()};
                eg::Vec3 boundsMax{-(std::numeric_limits<float>::max)(),
                                   -(std::numeric_limits<float>::max)(),
                                   -(std::numeric_limits<float>::max)()};
                bool haveBounds = false;
                for (const SceneObject& entry : scene.Objects()) {
                    if (entry.type == ObjectType::DirectionalLight)
                        continue;
                    Vec3 boundsCenter{};
                    float boundsRadius = 0.0F;
                    if (!WorldBounds(entry, MakeBoundsProvider(), boundsCenter,
                                     boundsRadius))
                        continue;
                    haveBounds = true;
                    boundsMin.x = (std::min)(boundsMin.x, boundsCenter.x - boundsRadius);
                    boundsMin.y = (std::min)(boundsMin.y, boundsCenter.y - boundsRadius);
                    boundsMin.z = (std::min)(boundsMin.z, boundsCenter.z - boundsRadius);
                    boundsMax.x = (std::max)(boundsMax.x, boundsCenter.x + boundsRadius);
                    boundsMax.y = (std::max)(boundsMax.y, boundsCenter.y + boundsRadius);
                    boundsMax.z = (std::max)(boundsMax.z, boundsCenter.z + boundsRadius);
                }
                if (!haveBounds) {
                    boundsMin = {-1.0F, -1.0F, -1.0F};
                    boundsMax = {1.0F, 1.0F, 1.0F};
                }
                const ShadowCameraFit fit = FitShadowCamera(
                    boundsMin, boundsMax, travel,
                    ShadowMapSize(object.directionalLight.shadowQuality));
                const auto toByte = [](const float component) {
                    return static_cast<int>(std::clamp(component, 0.0F, 1.0F) * 255.0F);
                };
                const ImU32 boxColor =
                    lightEnabled
                        ? IM_COL32(toByte(object.directionalLight.color.x),
                                   toByte(object.directionalLight.color.y),
                                   toByte(object.directionalLight.color.z), 150)
                        : IM_COL32(140, 140, 140, 90);
                Vec3 boxCenterScreen{};
                if (viewport.ProjectToScreen(fit.center, viewportPosition.x,
                                             viewportPosition.y, size.x, size.y,
                                             boxCenterScreen))
                    drawList->AddLine(center, {boxCenterScreen.x, boxCenterScreen.y},
                                      boxColor, 1.0F);
                const float halfDepth = (fit.farZ - fit.nearZ) * 0.5F;
                ImVec2 projected[8]{};
                bool allVisible = true;
                for (int mask = 0; mask < 8; ++mask) {
                    const float sx = (mask & 1) != 0 ? fit.halfWidth : -fit.halfWidth;
                    const float sy = (mask & 2) != 0 ? fit.halfHeight : -fit.halfHeight;
                    const float sz = (mask & 4) != 0 ? halfDepth : -halfDepth;
                    const Vec3 corner{
                        fit.center.x + fit.right.x * sx + fit.up.x * sy +
                            fit.travelDirection.x * sz,
                        fit.center.y + fit.right.y * sx + fit.up.y * sy +
                            fit.travelDirection.y * sz,
                        fit.center.z + fit.right.z * sx + fit.up.z * sy +
                            fit.travelDirection.z * sz};
                    Vec3 screenPoint{};
                    if (!viewport.ProjectToScreen(corner, viewportPosition.x,
                                                  viewportPosition.y, size.x, size.y,
                                                  screenPoint))
                        allVisible = false;
                    projected[mask] = {screenPoint.x, screenPoint.y};
                }
                if (allVisible) {
                    static constexpr int edges[][2] = {
                        {0, 1}, {0, 2}, {0, 4}, {1, 3}, {1, 5}, {2, 3},
                        {2, 6}, {3, 7}, {4, 5}, {4, 6}, {5, 7}, {6, 7}};
                    for (const auto& edge : edges)
                        drawList->AddLine(projected[edge[0]], projected[edge[1]],
                                          boxColor, 1.0F);
                }
            }
        }
        drawList->PopClipRect();
        const bool selectClick = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        viewport.DrawViewGizmo(m_camera, viewportPosition.x, viewportPosition.y, size.x);
        const bool viewGizmoHovered = viewport.IsViewGizmoHovered();
        if (viewportShortcutsAllowed) {
            const bool command = io.KeyCtrl || io.KeySuper;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_Q)) m_gizmoMode = GizmoMode::Hand;
            if (ImGui::IsKeyPressed(ImGuiKey_W)) m_gizmoMode = GizmoMode::Translate;
            if (ImGui::IsKeyPressed(ImGuiKey_E)) m_gizmoMode = GizmoMode::Rotate;
            if (ImGui::IsKeyPressed(ImGuiKey_R))
                m_gizmoMode = selectionHasDirectionalLight ? GizmoMode::Translate
                                                           : GizmoMode::Scale;
            if (ImGui::IsKeyPressed(ImGuiKey_T))
                m_gizmoMode = selectionHasDirectionalLight ? GizmoMode::Translate
                                                           : GizmoMode::Universal;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_L, false)) m_localSpace = !m_localSpace;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_U, false)) m_useCenterPivot = !m_useCenterPivot;
        }
        if (SceneObject* selected = scene.FindObject(m_selectedObjectId)) {
            if (m_gizmoMode != GizmoMode::Hand) {
                int operation = ImGuizmo::TRANSLATE;
                if (m_gizmoMode == GizmoMode::Rotate) operation = ImGuizmo::ROTATE;
                if (!selectionHasDirectionalLight && m_gizmoMode == GizmoMode::Scale)
                    operation = ImGuizmo::SCALE;
                if (!selectionHasDirectionalLight && m_gizmoMode == GizmoMode::Universal)
                    operation = ImGuizmo::UNIVERSAL;
                ImGuizmo::SetGizmoSizeClipSpace(m_gizmoSettings.screenSize);
                const bool usingGizmo = ImGuizmo::IsUsing();
                const bool startingGizmo = ImGuizmo::IsOver() && io.MouseClicked[ImGuiMouseButton_Left];
                if ((startingGizmo || usingGizmo) && !m_gizmoWasUsing) {
                    m_gizmoBefore.clear();
                    const std::vector<std::uint64_t> ids = m_selectedObjectIds.empty()
                        ? std::vector<std::uint64_t>{m_selectedObjectId} : m_selectedObjectIds;
                    for (const std::uint64_t id : ids) {
                        if (const SceneObject* item = scene.FindObject(id))
                            m_gizmoBefore.push_back({id, item->transform});
                    }
                }
                const bool transformChanged = viewport.Manipulate(*selected, viewportPosition.x,
                    viewportPosition.y, size.x, size.y, operation, m_localSpace,
                    m_snapEnabled || io.KeyCtrl, m_gizmoSettings.moveSnap,
                    m_gizmoSettings.rotateSnapDegrees, m_gizmoSettings.scaleSnap);
                const bool gizmoStillUsing = ImGuizmo::IsUsing();
                if (gizmoStillUsing || transformChanged) {
                    const Transform primaryBefore = [&]() {
                        for (const TransformState& state : m_gizmoBefore)
                            if (state.objectId == selected->id) return state.transform;
                        return selected->transform;
                    }();
                    Vec3 groupPivot = primaryBefore.position;
                    if (m_useCenterPivot && !m_gizmoBefore.empty()) {
                        groupPivot = {};
                        for (const TransformState& state : m_gizmoBefore) {
                            groupPivot.x += state.transform.position.x;
                            groupPivot.y += state.transform.position.y;
                            groupPivot.z += state.transform.position.z;
                        }
                        const float count = static_cast<float>(m_gizmoBefore.size());
                        groupPivot.x /= count;
                        groupPivot.y /= count;
                        groupPivot.z /= count;
                    }
                    for (const std::uint64_t id : m_selectedObjectIds) {
                        if (id == selected->id) continue;
                        const auto before = std::find_if(m_gizmoBefore.begin(), m_gizmoBefore.end(),
                            [id](const TransformState& state) { return state.objectId == id; });
                        if (before != m_gizmoBefore.end()) {
                            if (SceneObject* item = scene.FindObject(id))
                                viewport.ApplySelectionTransform(*item, *selected, primaryBefore,
                                                                 before->transform, groupPivot);
                        }
                    }
                    if (gizmoStillUsing) {
                        const Vec3 current = m_gizmoMode == GizmoMode::Rotate
                            ? Vec3{selected->transform.rotation.x - primaryBefore.rotation.x,
                                   selected->transform.rotation.y - primaryBefore.rotation.y,
                                   selected->transform.rotation.z - primaryBefore.rotation.z}
                            : m_gizmoMode == GizmoMode::Scale
                                ? Vec3{selected->transform.scale.x - primaryBefore.scale.x,
                                       selected->transform.scale.y - primaryBefore.scale.y,
                                       selected->transform.scale.z - primaryBefore.scale.z}
                                : Vec3{selected->transform.position.x - primaryBefore.position.x,
                                       selected->transform.position.y - primaryBefore.position.y,
                                       selected->transform.position.z - primaryBefore.position.z};
                        char deltaText[128]{};
                        std::snprintf(deltaText, sizeof(deltaText), "Delta: X %.2f  Y %.2f  Z %.2f",
                                      current.x, current.y, current.z);
                        ImGui::GetWindowDrawList()->AddText(
                            ImVec2(viewportPosition.x + 12.0F, viewportPosition.y + 46.0F),
                            IM_COL32(240, 244, 248, 255), deltaText);
                    }
                }
                const bool usingGizmoAfter = gizmoStillUsing;
                if (!usingGizmoAfter && m_gizmoWasUsing) {
                    std::vector<TransformState> after;
                    for (const TransformState& before : m_gizmoBefore) {
                        if (const SceneObject* item = scene.FindObject(before.objectId))
                            after.push_back({before.objectId, item->transform});
                    }
                    if (!m_runtimeSession.IsPlaying()) {
                        m_history.Push(m_gizmoBefore, std::move(after));
                        // Gizmo edits are transform-only and stay on this
                        // instance: position, rotation, and scale are
                        // per-instance by design (Update Library Master
                        // publishes them explicitly when wanted).
                    }
                    m_gizmoBefore.clear();
                }
                m_gizmoWasUsing = usingGizmoAfter;
            }
        }
        if (selectClick && viewportImageHovered && !viewGizmoHovered && !input.handTool &&
            !input.alt && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
            m_boxSelecting = true;
            m_boxSelectionAdditive = input.control || io.KeyShift;
            m_selectionStartX = io.MousePos.x;
            m_selectionStartY = io.MousePos.y;
        }
        if (m_boxSelecting) {
            const ImVec2 current = io.MousePos;
            const ImVec2 boxMin((std::min)(m_selectionStartX, current.x),
                                (std::min)(m_selectionStartY, current.y));
            const ImVec2 boxMax((std::max)(m_selectionStartX, current.x),
                                (std::max)(m_selectionStartY, current.y));
            if (io.MouseDown[ImGuiMouseButton_Left]) {
                ImDrawList* drawList = ImGui::GetWindowDrawList();
                drawList->AddRectFilled(boxMin, boxMax, IM_COL32(70, 145, 245, 35));
                drawList->AddRect(boxMin, boxMax, IM_COL32(100, 175, 255, 220));
            } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                const float dragX = std::abs(current.x - m_selectionStartX);
                const float dragY = std::abs(current.y - m_selectionStartY);
                if (dragX > 5.0F || dragY > 5.0F) {
                    if (!m_boxSelectionAdditive) {
                        m_selectedObjectIds.clear();
                        m_selectedObjectId = 0;
                    }
                    for (const std::uint64_t id : viewport.SelectInRectangle(
                             scene, boxMin.x, boxMin.y, boxMax.x, boxMax.y,
                             viewportPosition.x, viewportPosition.y, size.x, size.y,
                             MakeBoundsProvider())) {
                        if (std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), id) ==
                            m_selectedObjectIds.end())
                            m_selectedObjectIds.push_back(id);
                    }
                    // Directional lights have no mesh to ray-test: box
                    // selection takes them when their icon center is inside.
                    for (const SceneObject& object : scene.Objects()) {
                        if (object.type != ObjectType::DirectionalLight)
                            continue;
                        Vec3 screen{};
                        if (!viewport.ProjectToScreen(object.transform.position,
                                                      viewportPosition.x,
                                                      viewportPosition.y, size.x, size.y,
                                                      screen))
                            continue;
                        if (screen.x >= boxMin.x && screen.x <= boxMax.x &&
                            screen.y >= boxMin.y && screen.y <= boxMax.y &&
                            std::find(m_selectedObjectIds.begin(),
                                      m_selectedObjectIds.end(), object.id) ==
                                m_selectedObjectIds.end())
                            m_selectedObjectIds.push_back(object.id);
                    }
                    if (!m_selectedObjectIds.empty())
                        m_selectedObjectId = m_selectedObjectIds.back();
                } else {
                    // Icon picking wins over mesh picking inside its radius.
                    std::uint64_t hit = 0;
                    for (const SceneObject& object : scene.Objects()) {
                        if (object.type != ObjectType::DirectionalLight)
                            continue;
                        Vec3 screen{};
                        if (viewport.ProjectToScreen(object.transform.position,
                                                      viewportPosition.x,
                                                      viewportPosition.y, size.x, size.y,
                                                      screen) &&
                            std::hypot(current.x - screen.x, current.y - screen.y) <=
                                kDirectionalLightIconPickRadius) {
                            hit = object.id;
                            break;
                        }
                    }
                    if (hit == 0)
                        hit = viewport.Pick(scene, current.x, current.y,
                                            viewportPosition.x, viewportPosition.y, size.x,
                                            size.y, MakeBoundsProvider());
                    if (m_boxSelectionAdditive) {
                        const auto it = std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), hit);
                        if (hit != 0 && it == m_selectedObjectIds.end()) {
                            m_selectedObjectIds.push_back(hit);
                            m_selectedObjectId = hit;
                        } else if (it != m_selectedObjectIds.end()) {
                            m_selectedObjectIds.erase(it);
                            if (m_selectedObjectId == hit)
                                m_selectedObjectId = m_selectedObjectIds.empty()
                                    ? 0 : m_selectedObjectIds.back();
                        }
                    } else {
                        m_selectedObjectId = hit;
                        m_selectedObjectIds = hit == 0
                            ? std::vector<std::uint64_t>{} : std::vector<std::uint64_t>{hit};
                    }
                }
                m_boxSelecting = false;
            }
        }

        if (m_camera.SpeedOverlayVisible()) {
            const ImVec2 overlayPosition(viewportPosition.x + 12.0F, viewportPosition.y + 12.0F);
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            drawList->AddRectFilled(overlayPosition, ImVec2(overlayPosition.x + 138.0F,
                                     overlayPosition.y + 28.0F), IM_COL32(20, 24, 30, 210), 5.0F);
            char speedText[48]{};
            std::snprintf(speedText, sizeof(speedText), "Speed: %.1f", m_camera.Speed());
            drawList->AddText(ImVec2(overlayPosition.x + 8.0F, overlayPosition.y + 6.0F),
                              IM_COL32(240, 244, 248, 255), speedText);
        }
    }
    ImGui::EndChild();
}

void EditorPanels::DrawProperties(Scene& scene, eg::render::IRenderer& renderer)
{
    bool editActivated = false;
    bool editCommitted = false;
    ImGui::BeginChild("PropertiesPanel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);

    SceneObject* object = scene.FindObject(m_selectedObjectId);
    if (object == nullptr) {
        ImGui::TextUnformatted("Properties");
        ImGui::Separator();
        ImGui::TextDisabled("Select an object to edit its properties.");
        ImGui::EndChild();
        return;
    }

    const SceneObject frameBefore = *object;
    ImGui::TextUnformatted("Properties");
    ImGui::Separator();
    char name[256]{};
    const auto nameLength = object->name.size() < sizeof(name) - 1 ? object->name.size() : sizeof(name) - 1;
    object->name.copy(name, nameLength);
    if (ImGui::InputText("Name", name, sizeof(name)))
        object->name = name;
    editActivated |= ImGui::IsItemActivated();
    editCommitted |= ImGui::IsItemDeactivatedAfterEdit();

    if (object->type == ObjectType::Model) {
        ImGui::BeginDisabled(m_runtimeSession.IsPlaying() || m_importDialog.IsOpen());
        if (ImGui::Button("Edit Object")) {
            const SceneObject dialogObject = *object;
            m_importDialog.BeginEdit(dialogObject, ResolveModelPath(dialogObject));
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) &&
            m_runtimeSession.IsPlaying())
            ImGui::SetTooltip("Cannot edit objects while playing");
    }

    // Library master actions: instances created from the Library carry
    // the master's settings, so save this object's edited settings back
    // to its master (or create a master from this object) for future
    // copies to match the original.
    if (!m_runtimeSession.IsPlaying() &&
        object->type != ObjectType::DirectionalLight) {
        if (object->templateId != 0 &&
            scene.FindTemplate(object->templateId) != nullptr) {
            if (ImGui::Button("Update Library Master")) {
                if (scene.UpdateTemplateFromObject(object->id)) {
                    // Masters are append-only for undo (snapshots restore
                    // objects and hemisphere lights, not templates),
                    // matching Library removal.
                    m_history.Clear();
                    m_propertyEditActive = false;
                    m_propertyEditObjectId = 0;
                    SetStatus("Updated library master from '" + object->name + "'");
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Apply this object's material, rotation and size "
                                  "to its Library master and copies (material "
                                  "edits also sync automatically; rotation and "
                                  "size only sync from here)");
        } else if (object->templateId == 0) {
            if (ImGui::Button("Add to Library")) {
                const SceneObject before = *object;
                object->templateId = scene.FindOrCreateTemplate(*object);
                if (object->templateId != 0) {
                    m_history.PushObjectEdit(before, *object);
                    SetStatus("Added '" + object->name + "' to the Library");
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Create a Library master from this object's "
                                  "current settings");
        }
    }

    ImGui::SeparatorText("Transform");
    if (ImGui::BeginTable("TransformFields", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed, 72.0F);
        ImGui::TableSetupColumn("Values");
        float position[] = {object->transform.position.x, object->transform.position.y,
                            object->transform.position.z};
        if (DrawVec3("Position", position, editActivated, editCommitted))
            object->transform.position = {position[0], position[1], position[2]};

        float rotation[] = {object->transform.rotation.x, object->transform.rotation.y,
                            object->transform.rotation.z};
        if (DrawVec3("Rotation", rotation, editActivated, editCommitted))
            object->transform.rotation = {rotation[0], rotation[1], rotation[2]};

        if (object->type != ObjectType::DirectionalLight) {
            float scale[] = {object->transform.scale.x, object->transform.scale.y,
                             object->transform.scale.z};
            if (DrawVec3("Size", scale, editActivated, editCommitted))
                object->transform.scale = {scale[0], scale[1], scale[2]};
        }
        ImGui::EndTable();
    }
    if (object->type != ObjectType::DirectionalLight) {
        ImGui::Checkbox("Cast Shadow", &object->castShadow);
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Casts shadows from directional lights");
        ImGui::Checkbox("Receive Shadow", &object->receiveShadow);
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Receives shadows on this object's surfaces");
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(ImGui::GetStyle().ItemSpacing.x, 4.0F));
    if (object->type != ObjectType::DirectionalLight)
        ImGui::SeparatorText("Material");
    bool clearedTexture = false;
    // Place controls after a fixed label column measured from the row's own
    // start (including the TreeNode indent inside open groups). A fixed
    // absolute SameLine(92) ignored that indent, so long labels inside
    // groups ("Detail Albedo", "Normal Strength", ...) overlapped the
    // control that followed them at narrow panel widths.
    const auto alignControlsAfterLabel = [&](const float rowStartX, const float totalAvail,
                                             const char* displayLabel) {
        const float labelWidth = ImGui::CalcTextSize(displayLabel).x;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        float columnWidth = (std::min)(110.0F, (std::max)(totalAvail * 0.45F, 72.0F));
        // Never let the column be narrower than the label itself (up to
        // 55% of the row), so no label can run under its control.
        columnWidth = (std::max)(
            columnWidth,
            (std::min)(labelWidth + spacing, (std::max)(totalAvail * 0.55F, 72.0F)));
        ImGui::SameLine();
        ImGui::SetCursorPosX(rowStartX + columnWidth);
    };
    const auto textureSlot = [this, object, &clearedTexture, &renderer,
                              &alignControlsAfterLabel](
                                 const char* label, const char* id, std::string& path,
                                 const FileDialogPurpose purpose, const int slotIndex,
                                 const std::string& sourceFile, const bool srgb,
                                 const char* tip = nullptr) {
        ImGui::PushID(id);
        const float rowStartX = ImGui::GetCursorPosX();
        const float totalAvail = ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
        alignControlsAfterLabel(rowStartX, totalAvail, label);
        // Responsive row: budget the filename text from the actually
        // available panel width so it truncates instead of overlapping
        // the buttons, which stay anchored to the right edge at any
        // panel width / screen resolution.
        const float availableWidth = ImGui::GetContentRegionAvail().x;
        const float framePaddingX2 = ImGui::GetStyle().FramePadding.x * 2.0F;
        const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
        const float replaceWidth = ImGui::CalcTextSize("...").x + framePaddingX2;
        const float removeWidth =
            path.empty() ? 0.0F
                         : ImGui::CalcTextSize("X").x + framePaddingX2 + itemSpacing;
        const float buttonsWidth = replaceWidth + removeWidth;
        // Small thumbnail preview (loaded once per path/color space and held
        // in the editor-lifetime cache; failures cache as invalid).
        eg::render::NativeTextureViewHandle thumbnailView = nullptr;
        float thumbnailWidth = 0.0F;
        if (!path.empty()) {
            const std::string thumbKey = path + (srgb ? "#srgb" : "#linear");
            auto found = m_textureThumbnails.find(thumbKey);
            if (found == m_textureThumbnails.end()) {
                eg::render::TextureHandle handle = eg::render::InvalidTextureHandle;
                std::filesystem::path texPath = Utf8Path(path);
                if (texPath.is_relative() && !sourceFile.empty())
                    texPath = Utf8Path(sourceFile).parent_path() / texPath;
                else if (texPath.is_relative()) {
                    const std::filesystem::path sceneDir =
                        Utf8Path(m_scenePath).parent_path();
                    if (!sceneDir.empty()) texPath = sceneDir / texPath;
                }
                eg::ImageData image;
                std::string loadError;
                if (eg::LoadImage(texPath, image, &loadError))
                    handle = renderer.UploadTexture(thumbKey, image, srgb);
                found = m_textureThumbnails.emplace(thumbKey, handle).first;
            }
            if (found->second != eg::render::InvalidTextureHandle) {
                thumbnailView = renderer.TextureView(found->second);
                if (thumbnailView != nullptr) thumbnailWidth = 20.0F + itemSpacing;
            }
        }
        const std::size_t separator = path.find_last_of("/\\");
        std::string display = path.empty()
                                  ? "None"
                                  : path.substr(separator == std::string::npos
                                                    ? 0
                                                    : separator + 1);
        const float textBudget =
            (std::max)(availableWidth - buttonsWidth - thumbnailWidth - itemSpacing, 10.0F);
        bool truncated = false;
        while (display.size() > 3 &&
               ImGui::CalcTextSize((".." + display).c_str()).x > textBudget) {
            display.erase(0, 1);
            truncated = true;
        }
        if (truncated) display = ".." + display;
        if (ImGui::CalcTextSize(display.c_str()).x > textBudget) display = "..";
        ImGui::TextDisabled("%s", display.c_str());
        if (!path.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - buttonsWidth -
                             thumbnailWidth);
        if (thumbnailView != nullptr) {
            ImGui::Image(reinterpret_cast<ImTextureID>(thumbnailView), ImVec2(20.0F, 20.0F));
            ImGui::SameLine();
        }
        if (ImGui::SmallButton("...")) {
            m_pendingMaterialObjectId = object->id;
            m_pendingMaterialSlot = slotIndex;
            QueueFileDialog(purpose);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Replace texture");
        if (!path.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) {
                path.clear();
                clearedTexture = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove texture");
        }
        ImGui::PopID();
    };
    // Compact row: fixed label column | slider | numeric box
    // (value shown once). Widths are budgeted from the available panel
    // width so nothing clips at any panel size or resolution.
    const auto sliderNumeric = [&](const char* label, float& value, const float minimum = 0.0F,
                                   const float maximum = 1.0F, const char* tip = nullptr) {
        ImGui::PushID(label);
        const std::string displayLabel =
            std::string(label).substr(0, std::string(label).find("##"));
        const float rowStartX = ImGui::GetCursorPosX();
        const float totalAvail = ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(displayLabel.c_str());
        bool hovered = ImGui::IsItemHovered();
        alignControlsAfterLabel(rowStartX, totalAvail, displayLabel.c_str());
        const float availableWidth = ImGui::GetContentRegionAvail().x;
        const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
        float inputWidth = (std::min)(availableWidth * 0.34F, 76.0F);
        float sliderWidth = availableWidth - inputWidth - itemSpacing;
        if (sliderWidth < 40.0F) {
            sliderWidth = 40.0F;
            inputWidth = (std::max)(availableWidth - sliderWidth - itemSpacing, 24.0F);
        }
        ImGui::SetNextItemWidth(sliderWidth);
        // Blank format: the numeric box beside the slider shows the value.
        ImGui::SliderFloat("##slider", &value, minimum, maximum, " ");
        hovered |= ImGui::IsItemHovered();
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(inputWidth);
        ImGui::InputFloat("##num", &value, 0.0F, 0.0F, "%.2f");
        hovered |= ImGui::IsItemHovered();
        value = (std::clamp)(value, minimum, maximum);
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        if (tip != nullptr && hovered) ImGui::SetTooltip("%s", tip);
        ImGui::PopID();
    };
    // Slider + numeric + texture browse/clear buttons on one row (used for
    // Metallic/Roughness so the scalar and its map live together, once).
    const auto sliderTextureRow = [&](const char* label, float& value, std::string& mapPath,
                                      const FileDialogPurpose purpose, const int slotIndex,
                                      const std::string& sourceFile,
                                      const bool slotDisabled, const char* tip = nullptr) {
        (void)sourceFile;
        ImGui::PushID(label);
        const float rowStartX = ImGui::GetCursorPosX();
        const float totalAvail = ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        bool hovered = ImGui::IsItemHovered();
        alignControlsAfterLabel(rowStartX, totalAvail, label);
        const float availableWidth = ImGui::GetContentRegionAvail().x;
        const float framePaddingX2 = ImGui::GetStyle().FramePadding.x * 2.0F;
        const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
        const float replaceWidth = ImGui::CalcTextSize("...").x + framePaddingX2;
        const float removeWidth =
            mapPath.empty() ? 0.0F
                            : ImGui::CalcTextSize("X").x + framePaddingX2 + itemSpacing;
        const float buttonsWidth = replaceWidth + removeWidth;
        const float controlsWidth =
            (std::max)(availableWidth - buttonsWidth - itemSpacing, 30.0F);
        float inputWidth = (std::min)(controlsWidth * 0.34F, 76.0F);
        float sliderWidth = controlsWidth - inputWidth - itemSpacing;
        if (sliderWidth < 36.0F) {
            sliderWidth = 36.0F;
            inputWidth = (std::max)(controlsWidth - sliderWidth - itemSpacing, 24.0F);
        }
        ImGui::SetNextItemWidth(sliderWidth);
        // Blank format: the numeric box beside the slider shows the value.
        ImGui::SliderFloat("##slider", &value, 0.0F, 1.0F, " ");
        hovered |= ImGui::IsItemHovered();
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(inputWidth);
        ImGui::InputFloat("##num", &value, 0.0F, 0.0F, "%.2f");
        hovered |= ImGui::IsItemHovered();
        value = (std::clamp)(value, 0.0F, 1.0F);
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - buttonsWidth);
        if (slotDisabled) ImGui::BeginDisabled(true);
        if (ImGui::SmallButton("...")) {
            m_pendingMaterialObjectId = object->id;
            m_pendingMaterialSlot = slotIndex;
            QueueFileDialog(purpose);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", slotDisabled ? "Using ORM" : "Replace texture");
        if (!mapPath.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) {
                mapPath.clear();
                clearedTexture = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", slotDisabled ? "Using ORM" : "Remove texture");
        }
        if (slotDisabled) ImGui::EndDisabled();
        if (tip != nullptr && hovered) ImGui::SetTooltip("%s", tip);
        ImGui::PopID();
    };
    // Tracked-control helpers: every widget feeds the same
    // activation/commit history plumbing as the transform fields.
    const auto trackEdit = [&]() {
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
    };
    const auto numericField = [&](const char* label, float& value, const float step,
                                  const float minimum, const float maximum,
                                  const char* format = "%.3f", const char* tip = nullptr) {
        NumericFloat(label, value, step, minimum, maximum, format);
        trackEdit();
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    };
    const auto colorField = [&](const char* label, Vec3& color, const char* tip = nullptr) {
        float values[] = {color.x, color.y, color.z};
        if (ImGui::ColorEdit3(label, values)) color = {values[0], values[1], values[2]};
        trackEdit();
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    };
    const auto checkboxTracked = [&](const char* label, bool& value,
                                     const char* tip = nullptr) {
        ImGui::Checkbox(label, &value);
        trackEdit();
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    };
    const auto comboEnum = [&](const char* label, int& value, const char* const* items,
                               const int count, const char* tip = nullptr) {
        ImGui::PushID(label);
        const float width = (std::max)(ImGui::GetContentRegionAvail().x * 0.55F, 60.0F);
        ImGui::SetNextItemWidth(width);
        const char* preview = value >= 0 && value < count ? items[value] : "?";
        if (ImGui::BeginCombo(label, preview)) {
            for (int index = 0; index < count; ++index) {
                if (ImGui::Selectable(items[index], index == value)) value = index;
            }
            ImGui::EndCombo();
        }
        trackEdit();
        if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
        ImGui::PopID();
    };
    // Collapsible material group with a Reset button (restores the group's
    // fields to Material defaults, one undo step via clearedTexture) and a
    // colored dot when the group holds non-default/active values. Uses
    // TreeNodeEx (not the full-width CollapsingHeader) so the Reset button
    // keeps its own hit area beside the header. Open state persists per
    // session through ImGui's tree storage.
    const auto groupSection = [&](const char* title, const bool active, auto&& resetFn,
                                  auto&& contentFn) {
        ImGui::PushID(title);
        const float avail = ImGui::GetContentRegionAvail().x;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float resetWidth =
            ImGui::CalcTextSize("Reset").x + ImGui::GetStyle().FramePadding.x * 2.0F;
        const float dotWidth = active ? 14.0F : 0.0F;
        ImGui::SetNextItemWidth(
            (std::max)(avail - resetWidth - dotWidth - spacing * 2.0F, 10.0F));
        const bool open = ImGui::TreeNodeEx(title, ImGuiTreeNodeFlags_None);
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset")) {
            resetFn();
            clearedTexture = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Restore group defaults");
        if (active) {
            ImGui::SameLine();
            const ImVec2 dotPos = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled(
                {dotPos.x + 5.0F, dotPos.y + 8.0F}, 4.0F, IM_COL32(80, 180, 255, 255));
            ImGui::Dummy(ImVec2(10.0F, 16.0F));
        }
        if (open) {
            contentFn();
            ImGui::TreePop();
        }
        ImGui::PopID();
        return open;
    };
    const auto drawMaterial = [&](Material& material, const int slotIndex) {
        const Material defaults{};
        const bool separateMapsActive = !material.roughnessMap.empty() ||
            !material.metallicMap.empty() || !material.aoMap.empty();
        const bool usingOrm = !material.ormMap.empty() && !separateMapsActive;

        ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
        if (ImGui::Button("Replace Material...")) {
            m_pendingMaterialObjectId = object->id;
            m_pendingMaterialSlot = slotIndex;
            QueueFileDialog(FileDialogPurpose::ReplaceMaterial);
        }
        ImGui::EndDisabled();

        colorField("Base Color", material.baseColor, "Base albedo tint");
        {
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Albedo", "albedo", material.albedoMap,
                        FileDialogPurpose::ReplaceAlbedoMap, slotIndex,
                        material.sourceFile, true, "Base color map (sRGB)");
            ImGui::EndDisabled();
        }
        // Main-map UV transform directly under the albedo slot: one shared
        // set (UvMain uniform) applied in the shader to the albedo image
        // itself and the other basic maps (normal, ORM/metallic/roughness/
        // AO, specular, clear-coat), so they stay registered with it.
        numericField("Tiling X", material.mainTilingU, 0.1F, -10000.0F, 10000.0F,
                     "%.3f", "Repeats of the main maps (incl. albedo) horizontally");
        numericField("Tiling Y", material.mainTilingV, 0.1F, -10000.0F, 10000.0F,
                     "%.3f", "Repeats of the main maps (incl. albedo) vertically");
        numericField("Offset X", material.mainOffsetU, 0.01F, -10000.0F, 10000.0F,
                     "%.3f", "Main map (incl. albedo) UV shift horizontally");
        numericField("Offset Y", material.mainOffsetV, 0.01F, -10000.0F, 10000.0F,
                     "%.3f", "Main map (incl. albedo) UV shift vertically");
        sliderTextureRow("Metallic", material.metallic, material.metallicMap,
                         FileDialogPurpose::ReplaceMetallicMap, slotIndex,
                         material.sourceFile, usingOrm,
                         "Metalness: 0 = dielectric, 1 = metal");
        sliderTextureRow("Roughness", material.roughness, material.roughnessMap,
                         FileDialogPurpose::ReplaceRoughnessMap, slotIndex,
                         material.sourceFile, usingOrm,
                         "Surface roughness: 0 = mirror, 1 = fully rough");
        {
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Normal", "normal", material.normalMap,
                        FileDialogPurpose::ReplaceNormalMap, slotIndex,
                        material.sourceFile, false, "Tangent-space normal map");
            ImGui::EndDisabled();
        }
        sliderNumeric("Strength##normal", material.normalScale, 0.0F, 2.0F,
                      "Normal map strength");

        const bool surfaceActive = material.surfaceType != defaults.surfaceType ||
            material.renderFace != defaults.renderFace ||
            material.alphaCutoff != defaults.alphaCutoff ||
            material.opacity != defaults.opacity;
        groupSection("Surface", surfaceActive, [&] {
                material.surfaceType = defaults.surfaceType;
                material.renderFace = defaults.renderFace;
                material.alphaCutoff = defaults.alphaCutoff;
                material.opacity = defaults.opacity;
            }, [&] {
            static const char* surfaceItems[] = {"Opaque", "Cutout", "Fade", "Transparent"};
            int surfaceValue = static_cast<int>(material.surfaceType);
            comboEnum("Surface Type", surfaceValue, surfaceItems, 4,
                      "How transparency and depth are handled");
            material.surfaceType = static_cast<SurfaceType>(surfaceValue);
            if (material.surfaceType == SurfaceType::Cutout)
                sliderNumeric("Alpha Cutoff", material.alphaCutoff, 0.0F, 1.0F,
                              "Alpha below this is discarded");
            if (material.surfaceType != SurfaceType::Opaque)
                sliderNumeric("Opacity", material.opacity, 0.0F, 1.0F,
                              "Overall surface opacity");
            static const char* faceItems[] = {"Front", "Back", "Both"};
            int faceValue = static_cast<int>(material.renderFace);
            comboEnum("Render Face", faceValue, faceItems, 3, "Which faces are drawn");
            material.renderFace = static_cast<RenderFace>(faceValue);
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool mapsActive = !material.ormMap.empty() || !material.aoMap.empty() ||
            !material.heightMap.empty() || !material.emissiveMap.empty() ||
            material.occlusionStrength != defaults.occlusionStrength ||
            material.heightScale != defaults.heightScale ||
            material.aoChannel != defaults.aoChannel ||
            material.roughnessChannel != defaults.roughnessChannel ||
            material.metallicChannel != defaults.metallicChannel;
        groupSection("Maps", mapsActive, [&] {
                material.ormMap = defaults.ormMap;
                material.aoMap = defaults.aoMap;
                material.heightMap = defaults.heightMap;
                material.emissiveMap = defaults.emissiveMap;
                material.occlusionStrength = defaults.occlusionStrength;
                material.heightScale = defaults.heightScale;
                material.aoChannel = defaults.aoChannel;
                material.roughnessChannel = defaults.roughnessChannel;
                material.metallicChannel = defaults.metallicChannel;
            }, [&] {
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("ORM", "orm", material.ormMap,
                        FileDialogPurpose::ReplaceOrmMap, slotIndex,
                        material.sourceFile, false,
                        "Packed AO / roughness / metallic map");
            ImGui::EndDisabled();
            if (usingOrm) ImGui::TextDisabled("Using ORM");
            if (usingOrm) ImGui::BeginDisabled(true);
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("AO", "ao", material.aoMap, FileDialogPurpose::ReplaceAoMap,
                        slotIndex, material.sourceFile, false, "Ambient occlusion map");
            ImGui::EndDisabled();
            if (usingOrm) ImGui::EndDisabled();
            sliderNumeric("AO Strength", material.occlusionStrength, 0.0F, 1.0F,
                          "How strongly occlusion darkens the surface");
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Height", "height", material.heightMap,
                        FileDialogPurpose::ReplaceHeightMap, slotIndex,
                        material.sourceFile, false, "Height map for parallax");
            ImGui::EndDisabled();
            sliderNumeric("Height Scale", material.heightScale, 0.0F, 1.0F,
                          "Parallax displacement strength");
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Emissive", "emissive", material.emissiveMap,
                        FileDialogPurpose::ReplaceEmissiveMap, slotIndex,
                        material.sourceFile, true, "Emission color map (sRGB)");
            ImGui::EndDisabled();
            if (!material.ormMap.empty() && !separateMapsActive) {
                static const char* channelItems[] = {"None", "R", "G", "B"};
                int aoValue = material.aoChannel + 1;
                comboEnum("AO Channel", aoValue, channelItems, 4,
                          "Which ORM channel holds occlusion");
                material.aoChannel = static_cast<std::int8_t>(aoValue - 1);
                int roughnessValue = material.roughnessChannel + 1;
                comboEnum("Roughness Channel", roughnessValue, channelItems, 4,
                          "Which ORM channel holds roughness");
                material.roughnessChannel = static_cast<std::int8_t>(roughnessValue - 1);
                int metallicValue = material.metallicChannel + 1;
                comboEnum("Metallic Channel", metallicValue, channelItems, 4,
                          "Which ORM channel holds metalness");
                material.metallicChannel = static_cast<std::int8_t>(metallicValue - 1);
            }
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool emissionActive = material.emissionEnabled &&
            (material.emissive.x + material.emissive.y + material.emissive.z > 0.0F ||
             !material.emissiveMap.empty() ||
             material.emissionIntensity != defaults.emissionIntensity);
        groupSection("Emission", emissionActive, [&] {
                material.emissionEnabled = defaults.emissionEnabled;
                material.emissive = defaults.emissive;
                material.emissionIntensity = defaults.emissionIntensity;
            }, [&] {
            checkboxTracked("Enabled##emission", material.emissionEnabled,
                            "Toggle emission");
            if (material.emissionEnabled) {
                colorField("Emission Color", material.emissive,
                           "Emitted color (HDR via intensity)");
                numericField("Intensity", material.emissionIntensity, 0.1F, 0.0F, 1000.0F,
                             "%.2f", "Emission brightness multiplier");
            }
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool uvActive = material.emissiveTilingU != defaults.emissiveTilingU ||
            material.emissiveTilingV != defaults.emissiveTilingV ||
            material.emissiveOffsetU != defaults.emissiveOffsetU ||
            material.emissiveOffsetV != defaults.emissiveOffsetV || material.triplanar;
        groupSection("UV", uvActive, [&] {
                material.emissiveTilingU = defaults.emissiveTilingU;
                material.emissiveTilingV = defaults.emissiveTilingV;
                material.emissiveOffsetU = defaults.emissiveOffsetU;
                material.emissiveOffsetV = defaults.emissiveOffsetV;
                material.triplanar = defaults.triplanar;
                material.triplanarSharpness = defaults.triplanarSharpness;
            }, [&] {
            // Main-map tiling/offset live in the main block with the basic
            // textures; this group keeps only emissive UV + triplanar.
            numericField("Emissive Tiling X", material.emissiveTilingU, 0.1F, -10000.0F,
                         10000.0F, "%.3f", "Repeats of the emissive map horizontally");
            numericField("Emissive Tiling Y", material.emissiveTilingV, 0.1F, -10000.0F,
                         10000.0F, "%.3f", "Repeats of the emissive map vertically");
            numericField("Emissive Offset X", material.emissiveOffsetU, 0.01F, -10000.0F,
                         10000.0F, "%.3f", "Emissive map UV shift horizontally");
            numericField("Emissive Offset Y", material.emissiveOffsetV, 0.01F, -10000.0F,
                         10000.0F, "%.3f", "Emissive map UV shift vertically");
            checkboxTracked("Triplanar", material.triplanar,
                            "Project maps along world axes (no seams)");
            if (material.triplanar)
                numericField("Blend Sharpness", material.triplanarSharpness, 0.25F, 0.0F, 64.0F,
                             "%.3f", "Triplanar blend sharpness");
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool detailActive = !material.detailMaskMap.empty() ||
            !material.detailAlbedoMap.empty() || !material.detailNormalMap.empty() ||
            material.detailNormalScale != defaults.detailNormalScale ||
            material.detailTilingU != defaults.detailTilingU ||
            material.detailTilingV != defaults.detailTilingV ||
            material.detailOffsetU != defaults.detailOffsetU ||
            material.detailOffsetV != defaults.detailOffsetV;
        groupSection("Detail Maps", detailActive, [&] {
                material.detailMaskMap = defaults.detailMaskMap;
                material.detailAlbedoMap = defaults.detailAlbedoMap;
                material.detailNormalMap = defaults.detailNormalMap;
                material.detailNormalScale = defaults.detailNormalScale;
                material.detailTilingU = defaults.detailTilingU;
                material.detailTilingV = defaults.detailTilingV;
                material.detailOffsetU = defaults.detailOffsetU;
                material.detailOffsetV = defaults.detailOffsetV;
            }, [&] {
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Detail Mask", "detailMask", material.detailMaskMap,
                        FileDialogPurpose::ReplaceDetailMaskMap, slotIndex,
                        material.sourceFile, false,
                        "White = show detail, black = hide");
            textureSlot("Detail Albedo", "detailAlbedo", material.detailAlbedoMap,
                        FileDialogPurpose::ReplaceDetailAlbedoMap, slotIndex,
                        material.sourceFile, true,
                        "Detail color multiplied over the base (x2, 0.5 = neutral)");
            textureSlot("Detail Normal", "detailNormal", material.detailNormalMap,
                        FileDialogPurpose::ReplaceDetailNormalMap, slotIndex,
                        material.sourceFile, false, "Fine surface detail normals");
            ImGui::EndDisabled();
            sliderNumeric("Normal Strength##detail", material.detailNormalScale, 0.0F, 2.0F,
                          "Detail normal strength");
            numericField("Tiling X", material.detailTilingU, 0.1F, -10000.0F, 10000.0F,
                         "%.3f", "Detail map repeats horizontally");
            numericField("Tiling Y", material.detailTilingV, 0.1F, -10000.0F, 10000.0F,
                         "%.3f", "Detail map repeats vertically");
            numericField("Offset X", material.detailOffsetU, 0.01F, -10000.0F, 10000.0F,
                         "%.3f", "Detail map UV shift horizontally");
            numericField("Offset Y", material.detailOffsetV, 0.01F, -10000.0F, 10000.0F,
                         "%.3f", "Detail map UV shift vertically");
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool specularActive = material.workflow != defaults.workflow ||
            !material.specularMap.empty() ||
            !(material.specularColor == defaults.specularColor) ||
            material.ior != defaults.ior ||
            material.smoothnessSource != defaults.smoothnessSource ||
            material.invertSmoothness != defaults.invertSmoothness ||
            !material.specularHighlights || !material.environmentReflections;
        groupSection("Specular", specularActive, [&] {
                material.workflow = defaults.workflow;
                material.specularColor = defaults.specularColor;
                material.specularMap = defaults.specularMap;
                material.ior = defaults.ior;
                material.smoothnessSource = defaults.smoothnessSource;
                material.invertSmoothness = defaults.invertSmoothness;
                material.specularHighlights = defaults.specularHighlights;
                material.environmentReflections = defaults.environmentReflections;
            }, [&] {
            static const char* workflowItems[] = {"Metallic", "Specular"};
            int workflowValue = static_cast<int>(material.workflow);
            comboEnum("Workflow", workflowValue, workflowItems, 2,
                      "Metallic (metalness) or Specular (F0) workflow");
            material.workflow = static_cast<MaterialWorkflow>(workflowValue);
            if (material.workflow == MaterialWorkflow::Specular) {
                colorField("Specular Color", material.specularColor,
                           "Dielectric reflectance (F0)");
                ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
                textureSlot("Specular", "specular", material.specularMap,
                            FileDialogPurpose::ReplaceSpecularMap, slotIndex,
                            material.sourceFile, false,
                            "F0 multiplier map (linear)");
                ImGui::EndDisabled();
            } else {
                numericField("IOR", material.ior, 0.01F, 1.0F, 4.0F, "%.2f",
                             "Index of refraction for dielectrics");
            }
            static const char* smoothnessItems[] = {"Roughness", "Metallic Alpha", "Albedo Alpha"};
            int smoothnessValue = static_cast<int>(material.smoothnessSource);
            comboEnum("Smoothness Source", smoothnessValue, smoothnessItems, 3,
                      "Which channel drives smoothness");
            material.smoothnessSource = static_cast<SmoothnessSource>(smoothnessValue);
            checkboxTracked("Invert Smoothness", material.invertSmoothness,
                            "Flip the smoothness value");
            checkboxTracked("Specular Highlights", material.specularHighlights,
                            "Enable direct specular highlights");
            checkboxTracked("Environment Reflections", material.environmentReflections,
                            "Enable environment specular reflections");
        });
        ImGui::Dummy(ImVec2(0.0F, 2.0F));
        const bool layersActive = material.clearCoat > 0.0F ||
            material.anisotropy != 0.0F ||
            material.sheenColor.x + material.sheenColor.y + material.sheenColor.z > 0.0F ||
            material.transmission > 0.0F;
        groupSection("Advanced Layers", layersActive, [&] {
                material.clearCoat = defaults.clearCoat;
                material.clearCoatSmoothness = defaults.clearCoatSmoothness;
                material.clearCoatMaskMap = defaults.clearCoatMaskMap;
                material.clearCoatRoughnessMap = defaults.clearCoatRoughnessMap;
                material.anisotropy = defaults.anisotropy;
                material.anisotropyRotation = defaults.anisotropyRotation;
                material.sheenColor = defaults.sheenColor;
                material.sheenRoughness = defaults.sheenRoughness;
                material.transmission = defaults.transmission;
                material.thickness = defaults.thickness;
            }, [&] {
            // Each layer's enable state is derived from its amount/strength
            // so no extra serialized fields are needed; parameters appear
            // only while the layer is enabled.
            bool coatEnabled = material.clearCoat > 0.0F;
            checkboxTracked("Clear Coat", coatEnabled,
                            "Glossy clear-coat layer over the surface");
            if (!coatEnabled)
                material.clearCoat = 0.0F;
            else if (material.clearCoat <= 0.0F)
                material.clearCoat = 1.0F;
            if (coatEnabled) {
                sliderNumeric("Amount", material.clearCoat, 0.0F, 1.0F,
                              "Clear-coat coverage strength");
                sliderNumeric("Smoothness##coat", material.clearCoatSmoothness, 0.0F, 1.0F,
                              "Clear-coat smoothness (1 = mirror)");
                ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
                textureSlot("Coat Mask", "coatMask", material.clearCoatMaskMap,
                            FileDialogPurpose::ReplaceClearCoatMaskMap, slotIndex,
                            material.sourceFile, false,
                            "White = coat visible, black = hidden");
                textureSlot("Coat Roughness", "coatRoughness", material.clearCoatRoughnessMap,
                            FileDialogPurpose::ReplaceClearCoatRoughnessMap, slotIndex,
                            material.sourceFile, false, "Clear-coat roughness map");
                ImGui::EndDisabled();
            }
            bool anisotropyEnabled = material.anisotropy != 0.0F;
            checkboxTracked("Anisotropy", anisotropyEnabled,
                            "Directional highlights (brushed metal)");
            if (!anisotropyEnabled)
                material.anisotropy = 0.0F;
            else if (material.anisotropy == 0.0F)
                material.anisotropy = 0.5F;
            if (anisotropyEnabled) {
                sliderNumeric("Strength", material.anisotropy, -1.0F, 1.0F,
                              "Anisotropic highlight stretch");
                numericField("Rotation", material.anisotropyRotation, 1.0F, -360.0F, 360.0F,
                             "%.1f", "Highlight direction in degrees");
            }
            bool sheenEnabled =
                material.sheenColor.x + material.sheenColor.y + material.sheenColor.z > 0.0F;
            checkboxTracked("Sheen", sheenEnabled, "Soft retro-reflective glow (cloth)");
            if (!sheenEnabled)
                material.sheenColor = {0.0F, 0.0F, 0.0F};
            else if (material.sheenColor.x + material.sheenColor.y +
                         material.sheenColor.z <=
                     0.0F)
                material.sheenColor = {0.5F, 0.5F, 0.5F};
            if (sheenEnabled) {
                colorField("Sheen Color", material.sheenColor, "Sheen tint");
                sliderNumeric("Roughness##sheen", material.sheenRoughness, 0.0F, 1.0F,
                              "Sheen falloff softness");
            }
            bool subsurfaceEnabled = material.transmission > 0.0F;
            checkboxTracked("Subsurface", subsurfaceEnabled,
                            "Light bleeding through thin surfaces");
            if (!subsurfaceEnabled)
                material.transmission = 0.0F;
            else if (material.transmission <= 0.0F)
                material.transmission = 0.5F;
            if (subsurfaceEnabled) {
                sliderNumeric("Transmission", material.transmission, 0.0F, 1.0F,
                              "How much light passes through");
                numericField("Thickness", material.thickness, 0.1F, 0.0F, 1000.0F, "%.2f",
                             "Surface thickness (attenuation)");
            }
        });
    };
    if (object->type == ObjectType::Model) {
        ImGui::TextWrapped("Model: %s", object->modelPath.c_str());
        ImGui::TextDisabled("Content hash: %llu",
                            static_cast<unsigned long long>(object->modelHash));
        if (object->materialSlots.empty())
            ImGui::TextDisabled("No material slots.");
        for (std::size_t slotIndex = 0; slotIndex < object->materialSlots.size();
             ++slotIndex) {
            ImGui::PushID(static_cast<int>(slotIndex));
            const std::string slotLabel = "Material " + std::to_string(slotIndex + 1);
            if (ImGui::CollapsingHeader(slotLabel.c_str(),
                                        ImGuiTreeNodeFlags_DefaultOpen))
                drawMaterial(object->materialSlots[slotIndex],
                             static_cast<int>(slotIndex));
            ImGui::PopID();
        }
    } else if (object->type != ObjectType::DirectionalLight) {
        drawMaterial(object->material, -1);
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
    if (clearedTexture) {
        if (!m_runtimeSession.IsPlaying()) {
            m_history.PushObjectEdit(frameBefore, *object);
            scene.SyncTemplateMaterialFromObject(object->id);
        }
        editActivated = false;
        editCommitted = false;
        m_propertyEditActive = false;
        m_propertyEditObjectId = 0;
    }
    if (editActivated && !m_propertyEditActive) {
        m_propertyEditBefore = frameBefore;
        m_propertyEditObjectId = frameBefore.id;
        m_propertyEditActive = true;
    }
    if (editCommitted) {
        if (!m_propertyEditActive) {
            m_propertyEditBefore = frameBefore;
            m_propertyEditObjectId = frameBefore.id;
        }
        if (!m_runtimeSession.IsPlaying() && m_propertyEditObjectId == object->id) {
            const bool materialChanged =
                !(m_propertyEditBefore.material == object->material) ||
                !(m_propertyEditBefore.materialSlots == object->materialSlots) ||
                m_propertyEditBefore.modelPath != object->modelPath ||
                m_propertyEditBefore.modelHash != object->modelHash;
            m_history.PushObjectEdit(std::move(m_propertyEditBefore), *object);
            if (materialChanged) {
                // Material edits to a linked instance update its master and
                // sibling copies. Transform edits (position, rotation,
                // scale) stay on this instance only; Update Library Master
                // publishes them explicitly.
                scene.SyncTemplateMaterialFromObject(object->id);
            }
        }
        m_propertyEditActive = false;
        m_propertyEditObjectId = 0;
    }
}

} // namespace eg::editor
