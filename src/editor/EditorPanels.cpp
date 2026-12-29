#ifndef EG_ENGINE_BUILD_COMMIT
#define EG_ENGINE_BUILD_COMMIT "unknown"
#endif

#include <eg/editor/EditorPanels.hpp>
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

// Applies interpolated transforms for the duration of one render call and
// restores the simulated transforms immediately after, so picking, events
// and the next tick capture only ever see real values.
struct InterpolatedRenderScope {
    InterpolatedRenderScope(eg::TransformInterpolator& interpolator, Scene& scene,
                            const float alpha)
        : m_interpolator(interpolator), m_scene(scene)
    {
        m_interpolator.Apply(m_scene, alpha);
    }
    ~InterpolatedRenderScope() { m_interpolator.Restore(m_scene); }
    InterpolatedRenderScope(const InterpolatedRenderScope&) = delete;
    InterpolatedRenderScope& operator=(const InterpolatedRenderScope&) = delete;

private:
    eg::TransformInterpolator& m_interpolator;
    Scene& m_scene;
};

// Adapters for the event runtime: model bounds come from the editor cache and
// runtime diagnostics go to the Console panel.
bool RuntimeModelBounds(void* context, const SceneObject& object, Vec3& minimum, Vec3& maximum)
{
    return static_cast<const ModelCache*>(context)->BoundsFor(object, minimum, maximum);
}

const CollisionMesh* RuntimeCollisionMesh(void* context, const SceneObject& object)
{
    return static_cast<ModelCache*>(context)->CollisionFor(object);
}

void RuntimeLogSink(void* context, const EventLogEntry& entry)
{
    auto& messages = *static_cast<std::deque<std::string>*>(context);
    if (entry.kind == EventLogKind::DroppedRow) {
        messages.push_back("Event row " + std::to_string(entry.rowId) +
                           " not run (invalid expression)");
        return;
    }
    const char* reason = "unsupported write";
    switch (entry.kind) {
    case EventLogKind::DivideByZero: reason = "divide by zero"; break;
    case EventLogKind::NonFiniteResult: reason = "invalid math result"; break;
    case EventLogKind::UnsupportedWrite: reason = "unsupported write"; break;
    case EventLogKind::InvalidCondition: reason = "invalid condition value"; break;
    case EventLogKind::InvalidWrite: reason = "invalid size or scale"; break;
    case EventLogKind::OutOfRange: reason = "value out of range"; break;
    case EventLogKind::DroppedRow: break; // handled above
    default: break;
    }
    messages.push_back("Event row " + std::to_string(entry.rowId) + " skipped (" + reason + ")");
}

// Whether directional light objects appear in the Objects list. Flip to
// hide their rows (lights stay editable from the Add Light window and the
// viewport icon either way).
constexpr bool kShowDirectionalLightsInObjectList = true;

// Screen-space picking radius for directional light icons in the viewport.
constexpr float kDirectionalLightIconPickRadius = 14.0F;

bool IsTextureSlot(const FileDialogPurpose purpose)
{
    if (purpose == FileDialogPurpose::EventTexturePath)
        return true;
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

#ifdef _WIN32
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
#endif

bool HasProjectManifestExtension(const std::filesystem::path& path)
{
    std::string extension = PathToUtf8(path.extension());
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".egproj";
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

// Copies an image picked outside the project into assets/textures and returns
// its project-relative path, so event texture rows stay portable.
bool CopyTextureIntoProject(const std::filesystem::path& source,
                            const eg::Project& project, std::string& storedPath)
{
    const std::filesystem::path texturesDir = project.rootPath / "assets" / "textures";
    const auto destination = eg::CopyAssetKeepExisting(source, texturesDir, nullptr);
    if (!destination)
        return false;
    storedPath = PathToUtf8(std::filesystem::path("assets") / "textures" /
                            destination->filename());
    return true;
}

// Scene names may not start or end with whitespace (the manifest writer
// rejects them), so trim what the rename box returns before validating.
std::string TrimmedName(const std::string& text)
{
    const auto notSpace = [](const unsigned char c) { return std::isspace(c) == 0; };
    std::string trimmed = text;
    trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), notSpace));
    trimmed.erase(std::find_if(trimmed.rbegin(), trimmed.rend(), notSpace).base(), trimmed.end());
    return trimmed;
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

// Per-user configuration directory: %APPDATA%\EGEngine on Windows, the XDG
// config location on Linux ($XDG_CONFIG_HOME or ~/.config).
std::filesystem::path UserConfigDirectory()
{
#ifdef _WIN32
    const char* appData = std::getenv("APPDATA");
    if (appData == nullptr || appData[0] == '\0')
        return {};
    return std::filesystem::path(appData) / "EGEngine";
#else
    if (const char* configHome = std::getenv("XDG_CONFIG_HOME");
        configHome != nullptr && configHome[0] != '\0')
        return std::filesystem::path(configHome) / "EGEngine";
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0')
        return {};
    return std::filesystem::path(home) / ".config" / "EGEngine";
#endif
}

std::filesystem::path RecentScenesStoragePath()
{
    const std::filesystem::path directory = UserConfigDirectory();
    if (directory.empty())
        return {};
    return directory / "recent-scenes.txt";
}

std::filesystem::path RecentProjectsStoragePath()
{
    const std::filesystem::path directory = UserConfigDirectory();
    if (directory.empty())
        return {};
    return directory / "recent-projects.txt";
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
    return {scene.Objects(), scene.HemisphereLights(), scene.Events()};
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
    if (m_projectDialogResult.has_value() || !m_fileDialogResults.empty())
        m_dirtyCacheValid = false;
    ApplyMaterialDialogResults(scene);
    // An image picked for the event picker goes to the next Events draw.
    while (!m_fileDialogResults.empty() &&
           m_fileDialogResults.front().purpose == FileDialogPurpose::EventTexturePath) {
        const auto result = TakeFileDialogResult();
        if (!result || !result->path)
            continue;
        std::string stored = PathToUtf8(*result->path);
        if (m_hasProject) {
            if (const auto relative =
                    eg::MakeProjectRelativePath(m_project.rootPath, *result->path)) {
                stored = *relative;
            } else if (CopyTextureIntoProject(*result->path, m_project, stored)) {
                SetStatus("Texture copied into the project: " + stored);
            } else {
                SetStatus("Could not copy the texture into the project folder");
                continue;
            }
        }
        m_pendingEventTexturePath = stored;
    }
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
    if (purpose == FileDialogPurpose::SaveProjectFile) {
        m_projectDialogResult = FileDialogResult{
            purpose,
            SaveFileDialog(ownerWindow, L"Save EG Engine Project",
                           std::span<const FileDialogFilter>(kProjectFilters),
                           L"New project")};
        return;
    }
    if (purpose == FileDialogPurpose::OpenProjectFile) {
        m_projectDialogResult = FileDialogResult{
            purpose, OpenFileDialog(ownerWindow, L"Open EG Engine Project",
                                    std::span<const FileDialogFilter>(kProjectFilters))};
        return;
    }
    if (purpose == FileDialogPurpose::SaveAsFolder) {
        m_projectDialogResult = FileDialogResult{
            purpose, PickFolderDialog(ownerWindow, L"Save project copy to folder")};
        return;
    }
    const bool importingModel = purpose == FileDialogPurpose::ImportFbx;
    const auto filters = importingModel ? std::span<const FileDialogFilter>(kModelFilters)
        : IsTextureSlot(purpose) ? std::span<const FileDialogFilter>(kTextureFilters)
                                 : std::span<const FileDialogFilter>(kMaterialFilters);
    const std::wstring_view title = purpose == FileDialogPurpose::EventTexturePath
        ? L"Choose Event Texture"
        : importingModel ? L"Import FBX Model"
                         : L"Choose Material or Texture";
    m_fileDialogResults.push_back({purpose, OpenFileDialog(ownerWindow, title, filters)});
}

void EditorPanels::ApplyMaterialDialogResults(Scene& scene)
{
    while (!m_fileDialogResults.empty() &&
           m_fileDialogResults.front().purpose != FileDialogPurpose::ImportFbx &&
           m_fileDialogResults.front().purpose !=
               FileDialogPurpose::ReplaceImportMaterial &&
           m_fileDialogResults.front().purpose != FileDialogPurpose::EventTexturePath) {
        const auto result = TakeFileDialogResult();
        if (!result || !result->path) continue;
        SceneObject* object = scene.FindObject(m_pendingMaterialObjectId);
        if (object == nullptr) {
            SetStatus("Material change cancelled because the target object no longer exists");
            continue;
        }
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
    if (!result.path.has_value()) {
        if (result.purpose == FileDialogPurpose::SaveProjectFile) {
            if (m_saveDialogForSwitch) {
                m_saveDialogForSwitch = false;
                m_pendingSwitch.reset();
                m_switchDecision = SwitchDecision::Pending;
                m_unsavedPromptRequested = false;
                m_unsavedPromptShown = false;
                SetStatus("Save cancelled - switch cancelled");
            } else {
                SetStatus("Save cancelled");
            }
        }
        return;
    }
    switch (result.purpose) {
    case FileDialogPurpose::OpenProjectFile:
        StageOpenProject(*result.path, scene);
        break;
    case FileDialogPurpose::SaveProjectFile:
        FirstSaveToProjectFile(*result.path, scene, renderer, ownerWindow);
        break;
    case FileDialogPurpose::SaveAsFolder:
        PerformSaveAs(*result.path, scene, renderer, ownerWindow);
        break;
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
        SetStatus("Cancelled");
        return;
    }
    if (decision == SwitchDecision::Save) {
        if (!m_hasProject) {
            // First save: choose where the project lives, then resume the switch.
            m_saveDialogForSwitch = true;
            m_switchDecision = SwitchDecision::Pending;
            QueueFileDialog(FileDialogPurpose::SaveProjectFile);
            return;
        }
        if (!SaveCurrentSceneAndProject(scene)) {
            // The save already reported why it failed; stay on the current scene.
            m_pendingSwitch.reset();
            return;
        }
    }
    if (decision == SwitchDecision::Discard)
        DiscardRecovery(CurrentRecoveryPath());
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
        ImGui::TextUnformatted("Save changes to the current scene?");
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

std::filesystem::path EditorPanels::CurrentRecoveryPath() const
{
    if (m_hasProject && !m_project.rootPath.empty()) {
        std::string sceneName;
        if (m_currentSceneIndex < m_project.scenes.size())
            sceneName = m_project.scenes[m_currentSceneIndex].name;
        return RecoveryPath(m_project.rootPath, sceneName, UserConfigDirectory());
    }
    return RecoveryPath({}, {}, UserConfigDirectory());
}

void EditorPanels::CheckForRecovery()
{
    if (m_suppressRestorePrompt || m_restorePromptPending || m_pendingSwitch.has_value())
        return;
    const std::filesystem::path manifest =
        m_hasProject ? m_project.manifestPath : std::filesystem::path{};
    if (HasNewerRecovery(CurrentRecoveryPath(), manifest))
        m_restorePromptPending = true;
}

void EditorPanels::DrawRestorePrompt(Scene& scene)
{
    if (!m_restorePromptPending || m_pendingSwitch.has_value())
        return;
    if (!m_restorePromptRequested) {
        ImGui::OpenPopup("RestoreRecovery");
        m_restorePromptRequested = true;
    }
    if (ImGui::BeginPopupModal("RestoreRecovery", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        m_restorePromptShown = true;
        ImGui::TextUnformatted("Restore unsaved changes?");
        if (ImGui::Button("Restore")) {
            RestoreRecovery(scene);
            ImGui::CloseCurrentPopup();
            m_restorePromptPending = false;
            m_restorePromptRequested = false;
            m_restorePromptShown = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Delete")) {
            DiscardRecovery(CurrentRecoveryPath());
            ImGui::CloseCurrentPopup();
            m_restorePromptPending = false;
            m_restorePromptRequested = false;
            m_restorePromptShown = false;
        }
        ImGui::EndPopup();
    } else if (m_restorePromptShown) {
        // Dismissed without a choice: keep the file, stop asking this session.
        m_restorePromptPending = false;
        m_restorePromptRequested = false;
        m_restorePromptShown = false;
    }
}

void EditorPanels::RestoreRecovery(Scene& scene)
{
    Scene restored;
    std::string error;
    if (!LoadScene(CurrentRecoveryPath(), restored, &error)) {
        SetStatus("Could not restore unsaved changes: " + error);
        return;
    }
    if (m_runtimeSession.IsPlaying()) {
        m_runtimeSession.Stop();
        m_sceneRuntime.Stop();
        m_untitledPlayScene.reset();
        m_interpolator.Clear();
        m_inputLatch.ReleaseAll();
    }
    m_eventSheetPanel.Reset();
    m_dirtyCacheValid = false;
    m_selectedObjectId = 0;
    m_selectedObjectIds.clear();
    m_history.Clear();
    scene = std::move(restored);
    // The saved baseline (m_savedScene) is intentionally left unchanged, so
    // the restored work shows as unsaved changes.
    SetStatus("Restored unsaved changes");
}

void EditorPanels::EmergencySave(const Scene& scene) noexcept
{
    try {
        const std::filesystem::path recovery = CurrentRecoveryPath();
        if (recovery.empty())
            return;
        std::filesystem::path crashPath = recovery;
        crashPath += ".crash";
        std::string error;
        if (!WriteRecovery(scene, crashPath, &error))
            return;
        std::error_code ec;
        std::filesystem::remove(recovery, ec);
        ec.clear();
        std::filesystem::rename(crashPath, recovery, ec);
    } catch (...) {
    }
}

bool EditorPanels::IsSceneDirty(const Scene& scene)
{
    if (!m_hasSavedScene)
        return false;
    // Serializing two scenes every frame is wasteful (it dominates frame
    // time on large scenes while the mouse merely moves). Recheck only
    // after real input - mouse releases, key edges, a widget deactivating -
    // which the policy defers by one frame because widgets apply their
    // edits later in this frame, or after structure/history changes.
    const ImGuiIO& io = ImGui::GetIO();
    bool inputEvent = false;
    for (int button = 0; button < ImGuiMouseButton_COUNT; ++button)
        inputEvent = inputEvent || io.MouseReleased[button];
    if (m_prevKeysDown.size() != static_cast<std::size_t>(ImGuiKey_NamedKey_COUNT))
        m_prevKeysDown.assign(static_cast<std::size_t>(ImGuiKey_NamedKey_COUNT), false);
    // Only named keys are valid for IsKeyDown (unnamed indices trip an ImGui
    // debug assertion; 0..511 are not keys).
    for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
        const std::size_t index = static_cast<std::size_t>(key - ImGuiKey_NamedKey_BEGIN);
        const bool downNow = ImGui::IsKeyDown(static_cast<ImGuiKey>(key));
        inputEvent = inputEvent || (downNow != static_cast<bool>(m_prevKeysDown[index]));
        m_prevKeysDown[index] = downNow;
    }
    const bool itemActiveNow = ImGui::IsAnyItemActive();
    inputEvent = inputEvent || (m_itemWasActive && !itemActiveNow);
    m_itemWasActive = itemActiveNow;
    const bool stateChanged = scene.StructureRevision() != m_dirtyCacheStructureRevision ||
        m_history.Generation() != m_dirtyCacheHistoryGeneration;
    if (m_dirtyCheckPolicy.Update(inputEvent, stateChanged, m_dirtyCacheValid)) {
        if (m_savedSceneText.empty() && !SerializeScene(m_savedScene, m_savedSceneText))
            return true;
        std::string current;
        if (!SerializeScene(scene, current))
            return true;
        m_dirtyCacheResult = current != m_savedSceneText;
        m_dirtyCacheValid = true;
        m_dirtyCacheStructureRevision = scene.StructureRevision();
        m_dirtyCacheHistoryGeneration = m_history.Generation();
    }
    return m_dirtyCacheResult;
}

void EditorPanels::NoteSceneSaved(const Scene& scene)
{
    m_savedScene = scene;
    m_hasSavedScene = true;
    m_savedSceneText.clear();
    m_dirtyCacheValid = false;
}

bool EditorPanels::SaveCurrentSceneAndProject(Scene& scene)
{
    if (!m_hasProject) {
        SetStatus("Choose where to save the project first.");
        return false;
    }
    if (m_currentSceneIndex >= m_project.scenes.size()) {
        SetStatus("No scene is open.");
        return false;
    }
    std::string document;
    std::string error;
    if (!SerializeScene(scene, document, &error)) {
        SetStatus(error);
        return false;
    }
    m_project.scenes[m_currentSceneIndex].document = std::move(document);
    m_project.activeScene = m_currentSceneIndex;
    m_project.modified = eg::CurrentUtcTimestamp();
    if (!SaveProject(m_project, &error)) {
        SetStatus(error);
        return false;
    }
    WriteCurrentProjectSettings();
    NoteSceneSaved(scene);
    DiscardRecovery(CurrentRecoveryPath());
    SetStatus("Saved project '" + m_project.DisplayName() + "'");
    return true;
}

void EditorPanels::RequestSwitch(PendingProjectSwitch&& pending, const Scene& scene)
{
    m_dirtyCacheValid = false;
    m_pendingSwitch = std::move(pending);
    m_switchDecision = IsSceneDirty(scene) ? SwitchDecision::Pending : SwitchDecision::Discard;
    m_unsavedPromptRequested = false;
    m_unsavedPromptShown = false;
}

void EditorPanels::RequestClose(const Scene& scene)
{
    if (m_pendingSwitch.has_value())
        return;
    PendingProjectSwitch pending;
    pending.kind = PendingProjectSwitch::Kind::Quit;
    RequestSwitch(std::move(pending), scene);
}

bool EditorPanels::CloseApproved() const
{
    return m_closeApproved;
}

void EditorPanels::StageOpenProject(const std::filesystem::path& manifestPath, const Scene& scene)
{
    eg::Project project;
    std::string error;
    bool usedBackup = false;
    if (!LoadProjectWithRecovery(manifestPath, project, usedBackup, &error)) {
        SetStatus("Could not open project: " + error);
        return;
    }
    if (usedBackup) {
        SetStatus("The project file '" + PathToUtf8(manifestPath) +
                  "' is damaged; opened its backup instead.");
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

    if (project.scenes.empty()) {
        // A manifest without scenes still opens: start it with an empty one
        // so the editor has something to show and the next save keeps it.
        std::string document;
        std::string error;
        if (!SerializeScene(Scene{}, document, &error)) {
            SetStatus(error);
            return;
        }
        project.scenes.push_back({"Scene 1", std::move(document), {}});
        project.activeScene = 0;
        project.modified = eg::CurrentUtcTimestamp();
    }
    std::size_t index = project.activeScene < project.scenes.size() ? project.activeScene : 0;
    if (hasSettings) {
        std::string wanted = settings.lastSceneName;
        if (wanted.empty() && !settings.lastScene.empty())
            wanted = eg::PathToUtf8(Utf8Path(settings.lastScene).stem());
        for (std::size_t i = 0; i < project.scenes.size() && !wanted.empty(); ++i) {
            if (project.scenes[i].name == wanted) {
                index = i;
                break;
            }
        }
    }
    Scene loaded;
    std::string error;
    if (!DeserializeScene(project.scenes[index].document, loaded, &error)) {
        SetStatus("Could not load the project scene '" + project.scenes[index].name +
                  "': " + error);
        return;
    }
    PendingProjectSwitch pending;
    pending.kind = PendingProjectSwitch::Kind::OpenProject;
    pending.project = std::move(project);
    pending.scene = std::move(loaded);
    pending.sceneIndex = index;
    if (hasSettings)
        pending.editorSettings = std::move(settings);
    RequestSwitch(std::move(pending), scene);
}

void EditorPanels::StageProjectSceneSwitch(const std::size_t sceneIndex, const Scene& scene)
{
    if (!m_hasProject || sceneIndex >= m_project.scenes.size() ||
        sceneIndex == m_currentSceneIndex)
        return;
    Scene loaded;
    std::string error;
    if (!DeserializeScene(m_project.scenes[sceneIndex].document, loaded, &error)) {
        SetStatus("Could not load scene: " + error);
        return;
    }
    PendingProjectSwitch pending;
    pending.kind = PendingProjectSwitch::Kind::SwitchScene;
    pending.scene = std::move(loaded);
    pending.sceneIndex = sceneIndex;
    RequestSwitch(std::move(pending), scene);
}

void EditorPanels::FinalizeSwitch(PendingProjectSwitch&& pending, Scene& scene,
                                  eg::render::IRenderer& renderer,
                                  const std::uintptr_t ownerWindow)
{
    switch (pending.kind) {
    case PendingProjectSwitch::Kind::OpenProject:
        ApplyProjectSwitch(std::move(pending.project), std::move(pending.scene),
                           pending.sceneIndex, scene, renderer, ownerWindow,
                           pending.editorSettings);
        break;
    case PendingProjectSwitch::Kind::SwitchScene:
        // Use the live project: a "Save" decision may have rewritten it
        // after the switch was staged.
        ApplyProjectSwitch(m_project, std::move(pending.scene), pending.sceneIndex, scene,
                           renderer, ownerWindow, std::nullopt);
        break;
    case PendingProjectSwitch::Kind::NewProject: {
        // Drop the project association; the next Save asks where it lives.
        ResetSceneState(Scene{}, scene, renderer);
        m_project = {};
        m_hasProject = false;
        m_currentSceneIndex = 0;
        m_savedScene = Scene{};
        m_hasSavedScene = true;
        ImGui::GetIO().IniFilename = m_defaultIniPath.c_str();
        UpdateWindowTitle(ownerWindow, false);
        SetStatus("New project");
        break;
    }
    case PendingProjectSwitch::Kind::NewSceneInProject: {
        if (!m_hasProject)
            return;
        eg::Project project = m_project;
        std::string document;
        std::string error;
        if (!SerializeScene(Scene{}, document, &error)) {
            SetStatus(error);
            return;
        }
        ProjectScene entry;
        entry.name = NextSceneName();
        entry.document = std::move(document);
        project.scenes.push_back(std::move(entry));
        const std::size_t index = project.scenes.size() - 1;
        project.activeScene = index;
        project.modified = eg::CurrentUtcTimestamp();
        if (!SaveProject(project, &error)) {
            SetStatus("Could not save the project: " + error);
            return;
        }
        ApplyProjectSwitch(std::move(project), Scene{}, index, scene, renderer, ownerWindow,
                           std::nullopt);
        break;
    }
    case PendingProjectSwitch::Kind::Quit:
        m_closeApproved = true;
        break;
    }
}

void EditorPanels::ResetSceneState(Scene&& loadedScene, Scene& scene,
                                   eg::render::IRenderer& renderer)
{
    if (m_runtimeSession.IsPlaying()) {
        m_runtimeSession.Stop();
        m_sceneRuntime.Stop();
        m_untitledPlayScene.reset();
        m_interpolator.Clear();
        m_inputLatch.ReleaseAll();
    }
    m_eventSheetPanel.Reset();
    m_dirtyCacheValid = false;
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
}

void EditorPanels::SetProjectIniPath()
{
    std::error_code ec;
    std::filesystem::create_directories(m_project.rootPath / "settings", ec);
    m_projectIniPath = eg::PathToUtf8(m_project.rootPath / "settings" / "imgui.ini");
    ImGui::GetIO().IniFilename = m_projectIniPath.c_str();
}

void EditorPanels::ApplyProjectSwitch(
    eg::Project project, Scene&& loadedScene, const std::size_t sceneIndex, Scene& scene,
    eg::render::IRenderer& renderer, const std::uintptr_t ownerWindow,
    const std::optional<eg::EditorSettings>& editorSettings)
{
    WriteCurrentProjectSettings();
    ResetSceneState(std::move(loadedScene), scene, renderer);
    m_project = std::move(project);
    m_hasProject = true;
    m_currentSceneIndex = m_project.scenes.empty()
                              ? 0
                              : (std::min)(sceneIndex, m_project.scenes.size() - 1);
    m_project.activeScene = m_currentSceneIndex;
    NoteSceneSaved(scene);
    if (editorSettings.has_value())
        ApplyEditorSettings(*editorSettings);
    SetProjectIniPath();
    RecordRecentProject(m_project.manifestPath);
    UpdateWindowTitle(ownerWindow, false);
    // Persist lastScene for the scene we just opened, not the previous one.
    WriteCurrentProjectSettings();
    SetStatus("Opened project '" + m_project.DisplayName() + "'");
    CheckForRecovery();
}

void EditorPanels::FirstSaveToProjectFile(const std::filesystem::path& picked, Scene& scene,
                                          eg::render::IRenderer& renderer,
                                          const std::uintptr_t ownerWindow)
{
    std::filesystem::path manifest = picked;
    if (!HasProjectManifestExtension(manifest))
        manifest += ".egproj";
    const std::filesystem::path folder = manifest.parent_path();
    const auto cancelSaveDialogForSwitch = [&]() {
        m_saveDialogForSwitch = false;
        m_pendingSwitch.reset();
        m_switchDecision = SwitchDecision::Pending;
        m_unsavedPromptRequested = false;
        m_unsavedPromptShown = false;
    };
    std::string error;
    // The project folder keeps its assets beside the .egproj; make the
    // standard subfolders even when the scene references nothing yet.
    std::error_code folderError;
    std::filesystem::create_directories(folder / "assets" / "models", folderError);
    std::filesystem::create_directories(folder / "assets" / "materials", folderError);
    // Bring the models and textures the scene references beside the project.
    if (!eg::CopySceneAssetsToDirectory(scene, AssetBaseDirectory(), folder, &error)) {
        SetStatus(error);
        if (m_saveDialogForSwitch)
            cancelSaveDialogForSwitch();
        return;
    }
    std::string document;
    if (!eg::SerializeScene(scene, document, &error)) {
        SetStatus(error);
        if (m_saveDialogForSwitch)
            cancelSaveDialogForSwitch();
        return;
    }
    eg::Project created;
    created.rootPath = folder;
    created.manifestPath = manifest;
    created.name = eg::PathToUtf8(manifest.stem());
    created.engineVersion = std::string(eg::kEngineVersion);
    created.created = eg::CurrentUtcTimestamp();
    created.modified = created.created;
    created.activeScene = 0;
    created.scenes = {{"Scene 1", std::move(document), {}}};
    if (!eg::SaveProject(created, &error)) {
        SetStatus("Could not save the project: " + error);
        if (m_saveDialogForSwitch)
            cancelSaveDialogForSwitch();
        return;
    }
    m_project = std::move(created);
    m_hasProject = true;
    m_currentSceneIndex = 0;
    SetProjectIniPath();
    RecordRecentProject(m_project.manifestPath);
    NoteSceneSaved(scene);
    DiscardRecovery(RecoveryPath({}, {}, UserConfigDirectory()));
    DiscardRecovery(CurrentRecoveryPath());
    WriteCurrentProjectSettings();
    UpdateWindowTitle(ownerWindow, false);
    SetStatus("Saved project '" + m_project.DisplayName() + "'");
    if (m_saveDialogForSwitch) {
        m_saveDialogForSwitch = false;
        PendingProjectSwitch pending = std::move(*m_pendingSwitch);
        m_pendingSwitch.reset();
        m_switchDecision = SwitchDecision::Pending;
        m_unsavedPromptRequested = false;
        m_unsavedPromptShown = false;
        FinalizeSwitch(std::move(pending), scene, renderer, ownerWindow);
    }
}

void EditorPanels::SaveProjectStructure()
{
    if (!m_hasProject)
        return;
    m_project.activeScene = m_currentSceneIndex;
    m_project.modified = eg::CurrentUtcTimestamp();
    std::string error;
    if (!eg::SaveProject(m_project, &error)) {
        SetStatus("Could not save the project: " + error);
        return;
    }
    WriteCurrentProjectSettings();
}

std::string EditorPanels::CurrentSceneName() const
{
    if (m_hasProject && m_currentSceneIndex < m_project.scenes.size())
        return m_project.scenes[m_currentSceneIndex].name;
    return {};
}

std::string EditorPanels::NextSceneName() const
{
    for (int number = 1; number < 10000; ++number) {
        const std::string candidate = "Scene " + std::to_string(number);
        bool used = false;
        for (const ProjectScene& entry : m_project.scenes)
            used = used || entry.name == candidate;
        if (!used)
            return candidate;
    }
    return "Scene";
}

void EditorPanels::DrawSceneSwitcher(Scene& scene)
{
    ImGui::SetNextItemWidth(190.0F);
    const std::string preview = m_hasProject ? CurrentSceneName() : "Untitled";
    ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
    if (ImGui::BeginCombo("##SceneBar", preview.c_str())) {
        if (m_hasProject) {
            for (std::size_t index = 0; index < m_project.scenes.size(); ++index) {
                ImGui::PushID(static_cast<int>(index));
                const bool selected = index == m_currentSceneIndex;
                if (ImGui::Selectable(m_project.scenes[index].name.c_str(), selected) &&
                    !selected)
                    StageProjectSceneSwitch(index, scene);
                if (ImGui::BeginPopupContextItem("##SceneContext")) {
                    if (ImGui::MenuItem("Rename")) {
                        m_renameSceneRequested = true;
                        m_renameSceneIndex = index;
                        m_renameSceneBuffer = m_project.scenes[index].name;
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
        } else {
            ImGui::TextDisabled("No project open");
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    const bool canMove = m_hasProject && !m_runtimeSession.IsPlaying();
    ImGui::SameLine();
    ImGui::BeginDisabled(!canMove || m_currentSceneIndex == 0);
    if (ImGui::ArrowButton("##SceneUp", ImGuiDir_Up)) {
        std::swap(m_project.scenes[m_currentSceneIndex],
                  m_project.scenes[m_currentSceneIndex - 1]);
        --m_currentSceneIndex;
        SaveProjectStructure();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!canMove || !m_hasProject ||
                         m_currentSceneIndex + 1 >= m_project.scenes.size());
    if (ImGui::ArrowButton("##SceneDown", ImGuiDir_Down)) {
        std::swap(m_project.scenes[m_currentSceneIndex],
                  m_project.scenes[m_currentSceneIndex + 1]);
        ++m_currentSceneIndex;
        SaveProjectStructure();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!canMove);
    if (ImGui::Button("Rename")) {
        m_renameSceneRequested = true;
        m_renameSceneIndex = m_currentSceneIndex;
        m_renameSceneBuffer = CurrentSceneName();
    }
    ImGui::EndDisabled();
}

void EditorPanels::DrawSceneRenamePopup(Scene& scene)
{
    if (m_renameSceneRequested) {
        ImGui::OpenPopup("Rename Scene");
        m_renameSceneRequested = false;
    }
    if (!ImGui::BeginPopupModal("Rename Scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    char buffer[256]{};
    std::snprintf(buffer, sizeof(buffer), "%s", m_renameSceneBuffer.c_str());
    ImGui::TextUnformatted("Scene name");
    ImGui::SetNextItemWidth(280.0F);
    if (ImGui::InputText("##SceneName", buffer, sizeof(buffer)))
        m_renameSceneBuffer = buffer;
    const std::string candidate = TrimmedName(m_renameSceneBuffer);
    bool duplicate = false;
    if (m_hasProject) {
        for (std::size_t index = 0; index < m_project.scenes.size(); ++index) {
            if (index != m_renameSceneIndex &&
                m_project.scenes[index].name == candidate)
                duplicate = true;
        }
    }
    const bool valid = !candidate.empty() && !duplicate;
    if (!valid) {
        ImGui::TextColored(ImVec4(1.0F, 0.4F, 0.4F, 1.0F),
                           duplicate ? "That name is already used."
                                     : "The name cannot be empty.");
    }
    ImGui::BeginDisabled(!valid);
    if (ImGui::Button("Rename")) {
        if (m_hasProject && m_renameSceneIndex < m_project.scenes.size()) {
            const std::string oldName = m_project.scenes[m_renameSceneIndex].name;
            if (candidate != oldName) {
                // All or nothing: rewrite every document first, and only
                // commit (documents, name, live sheets) when all read back.
                std::vector<std::pair<std::size_t, std::string>> rewritten;
                std::size_t changed = 0;
                std::string error;
                bool ok = true;
                for (std::size_t index = 0; index < m_project.scenes.size() && ok; ++index) {
                    eg::Scene documentScene;
                    std::string readError;
                    if (!eg::DeserializeScene(m_project.scenes[index].document, documentScene,
                                              &readError)) {
                        ok = false;
                        error = readError;
                        break;
                    }
                    const std::size_t fields =
                        eg::RenameSceneReferences(documentScene.Events(), oldName, candidate);
                    if (fields > 0) {
                        std::string document;
                        std::string writeError;
                        if (!eg::SerializeScene(documentScene, document, &writeError)) {
                            ok = false;
                            error = writeError;
                            break;
                        }
                        rewritten.emplace_back(index, std::move(document));
                        changed += fields;
                    }
                }
                if (!ok) {
                    SetStatus("Rename failed: a scene document could not be processed (" +
                              error + "). Nothing was renamed.");
                } else {
                    for (const auto& entry : rewritten)
                        m_project.scenes[entry.first].document = entry.second;
                    m_project.scenes[m_renameSceneIndex].name = candidate;
                    changed += eg::RenameSceneReferences(scene.Events(), oldName, candidate);
                    changed +=
                        eg::RenameSceneReferences(m_savedScene.Events(), oldName, candidate);
                    if (changed > 0) {
                        // Undo must not bring the old name back.
                        m_savedSceneText.clear();
                        m_dirtyCacheValid = false;
                        m_history.Clear();
                    }
                    SaveProjectStructure();
                }
            }
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel"))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void EditorPanels::PerformSaveAs(const std::filesystem::path& folder, Scene& scene,
                                 eg::render::IRenderer& renderer,
                                 const std::uintptr_t ownerWindow)
{
    m_dirtyCacheValid = false;
    (void)renderer; // Relative references stay identical in the copy; caches remain valid.
    if (!m_hasProject) {
        // Nothing to copy yet: the first save asks for the project file.
        QueueFileDialog(FileDialogPurpose::SaveProjectFile);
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
    m_currentSceneIndex = m_project.scenes.empty()
                              ? 0
                              : (std::min)(m_project.activeScene, m_project.scenes.size() - 1);
    SetProjectIniPath();
    RecordRecentProject(m_project.manifestPath);
    UpdateWindowTitle(ownerWindow, false);
    SetStatus("Saved project copy to " + eg::PathToUtf8(folder));
}

void EditorPanels::UpdateWindowTitle(const std::uintptr_t ownerWindow, const bool dirty)
{
    std::string title =
        m_hasProject ? ("EG Engine - " + m_project.DisplayName()) : "EG Engine";
    title += " [";
    title += EG_ENGINE_BUILD_COMMIT;
    title += "]";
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
    settings.mouseToEvents = m_playMouseToEvents;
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
    m_playMouseToEvents = settings.mouseToEvents;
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
    settings.lastSceneName = CurrentSceneName();
    std::string error;
    // Best effort: losing view state must never block saving or switching.
    SaveEditorSettings(settings, m_project.rootPath / "settings" / "editor.json", &error);
}

std::filesystem::path EditorPanels::CurrentSceneDirectory() const
{
    return m_hasProject ? m_project.rootPath : std::filesystem::path{};
}

std::filesystem::path EditorPanels::AssetBaseDirectory() const
{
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

void EditorPanels::SetMouseDebugCounters(const std::uint64_t rawEvents,
                                         const std::uint64_t rawBatches,
                                         const std::uint64_t cursorCalls)
{
    m_debugRawEvents = rawEvents;
    m_debugRawBatches = rawBatches;
    m_debugCursorCalls = cursorCalls;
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
    DrawSceneToolbar(scene, renderer);
    DrawUnsavedChangesPrompt();
    DrawRestorePrompt(scene);
    if (!m_startupRecoveryChecked) {
        m_startupRecoveryChecked = true;
        if (!m_hasProject)
            CheckForRecovery();
    }
    m_autosaveTimer += ImGui::GetIO().DeltaTime;
    if (m_autosaveTimer >= 60.0F) {
        m_autosaveTimer = 0.0F;
        if (m_frameDirty && !m_runtimeSession.IsPlaying() && !ImGui::IsAnyItemActive() &&
            !m_pendingSwitch.has_value()) {
            std::string autosaveError;
            if (!WriteRecovery(scene, CurrentRecoveryPath(), &autosaveError))
                SetStatus("Autosave failed: " + autosaveError);
        }
    }
    const ImGuiIO& inputIo = ImGui::GetIO();
    m_playRayComputedThisFrame = false;
    // Regaining focus counts as a resume for the event sheets (one tick).
    if (!m_appFocused && !inputIo.AppFocusLost && m_runtimeSession.IsPlaying())
        m_sceneRuntime.NotifyResumed();
    m_appFocused = !inputIo.AppFocusLost;
    const bool anyPopupOpen = ImGui::IsPopupOpen(
        nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    const bool samplingInput = m_runtimeSession.IsPlaying() &&
        !m_runtimeSession.IsPaused() && !inputIo.WantTextInput && !inputIo.AppFocusLost &&
        !anyPopupOpen;
    if (samplingInput) {
        // The hover conditions need this frame's ray: compute it now (with
        // the size drawn so far) so the first tick of the frame already
        // picks. In Events view the viewport is not drawn, so the last
        // drawn size/position is all there is.
        if (!m_playRayComputedThisFrame && m_playViewportWidth > 1.0F &&
            m_playViewportHeight > 1.0F && PlayRuntime() != nullptr &&
            (PlayRuntime()->Sheet().mouse.objectPick ||
             PlayRuntime()->Sheet().mouse.ground)) {
            Vec3 rayOrigin{};
            Vec3 rayDirection{};
            const float rayScreenX = m_cursorLockDecision.lockedByGame
                ? m_playViewportX + m_playViewportWidth * 0.5F
                : inputIo.MousePos.x;
            const float rayScreenY = m_cursorLockDecision.lockedByGame
                ? m_playViewportY + m_playViewportHeight * 0.5F
                : inputIo.MousePos.y;
            if (viewport.MakeRay(rayScreenX, rayScreenY, m_playViewportX, m_playViewportY,
                                 m_playViewportWidth, m_playViewportHeight, rayOrigin,
                                 rayDirection)) {
                m_playRayOrigin[0] = rayOrigin.x;
                m_playRayOrigin[1] = rayOrigin.y;
                m_playRayOrigin[2] = rayOrigin.z;
                m_playRayDirection[0] = rayDirection.x;
                m_playRayDirection[1] = rayDirection.y;
                m_playRayDirection[2] = rayDirection.z;
                m_playRayValid = true;
                m_playRayComputedThisFrame = true;
            } else {
                m_playRayValid = false;
            }
        }
        InputSnapshot frameInput = eg::editor::SampleKeyboard();
        if (inputIo.KeyAlt) {
            // Alt hands the mouse back to the editor: the events see none of
            // it, and a held button stays ignored until it is released.
            m_inputLatch.ReleaseMouse();
            m_playMouseHeld = 0;
        } else {
            // The events see a mouse button only when its press started in
            // the viewport (D4); releases always pass so nothing stays stuck.
            eg::editor::MouseSampleContext mouseContext;
            mouseContext.viewportX = m_playViewportX;
            mouseContext.viewportY = m_playViewportY;
            mouseContext.viewportWidth = m_playViewportWidth;
            mouseContext.viewportHeight = m_playViewportHeight;
            mouseContext.captureAllowed = m_playMouseToEvents &&
                PlayUsesMouse() && m_playViewportHovered &&
                !m_playViewGizmoHovered && !anyPopupOpen && !inputIo.WantTextInput &&
                !ImGuizmo::IsOver() && !ImGuizmo::IsUsing();
            mouseContext.locked = m_cursorLockDecision.lockedByGame;
            mouseContext.rayFromCenter = m_cursorLockDecision.lockedByGame;
            mouseContext.rayValid = m_playRayValid;
            for (std::size_t axis = 0; axis < 3; ++axis) {
                mouseContext.rayOrigin[axis] = m_playRayOrigin[axis];
                mouseContext.rayDirection[axis] = m_playRayDirection[axis];
            }
            frameInput.mouse = eg::editor::SampleMouse(mouseContext);
            if (m_cursorLockDecision.discardNextDelta) {
                // The cursor jumped because the mode changed: drop that delta.
                frameInput.mouse.deltaX = 0.0F;
                frameInput.mouse.deltaY = 0.0F;
            } else if (m_cursorLockDecision.effective == eg::CursorMode::Locked) {
                // The clipped cursor cannot move; use the raw device delta.
                frameInput.mouse.deltaX = std::clamp(m_rawMouseDeltaX,
                    -eg::kMaxMouseDeltaPerFrame, eg::kMaxMouseDeltaPerFrame);
                frameInput.mouse.deltaY = std::clamp(m_rawMouseDeltaY,
                    -eg::kMaxMouseDeltaPerFrame, eg::kMaxMouseDeltaPerFrame);
            }
            m_playMouseHeld |= frameInput.mouse.pressedEdge;
            m_playMouseHeld &=
                static_cast<std::uint8_t>(~frameInput.mouse.releasedEdge);
            frameInput.mouse.down &= m_playMouseHeld;
        }
        m_inputLatch.BeginFrame(frameInput);
    } else if (m_runtimeSession.IsPlaying()) {
        m_playMouseHeld = 0;
        m_inputLatch.ReleaseAll(); // no stuck keys while unfocused, typing or in a dialog
    }
    if (eg::EventRuntime* playRuntime = PlayRuntime())
        playRuntime->SetDebugTrace(m_runtimeSession.IsPlaying() &&
                                   m_centerView == CenterView::Events);
    m_runtimeSession.AdvanceClock(ImGui::GetIO().DeltaTime,
                                  [this](double fixedDelta) {
                                      if (Scene* active = m_sceneRuntime.ActiveScene())
                                          m_interpolator.Capture(*active);
                                      m_sceneRuntime.Tick(static_cast<float>(fixedDelta),
                                                          m_inputLatch.ConsumeForTick());
                                  });
    if (m_playSceneSwitched) {
        // A tick switched scenes: prewarm the new top scene once per frame.
        m_playSceneSwitched = false;
        NotePlaySceneStarted(renderer);
    }
    // Cursor decision once per frame: the events ask, the policy decides.
    {
        eg::CursorLockInputs lockInputs;
        lockInputs.requested = PlayRuntime() != nullptr
            ? PlayRuntime()->RequestedCursorMode()
            : eg::CursorMode::Normal;
        lockInputs.playing = m_runtimeSession.IsPlaying();
        lockInputs.paused = m_runtimeSession.IsPaused();
        lockInputs.windowFocused = !inputIo.AppFocusLost;
        lockInputs.altHeld = inputIo.KeyAlt;
        lockInputs.blockedByUi = anyPopupOpen || inputIo.WantTextInput;
        lockInputs.cameraFlying = m_camera.IsFlying();
        m_cursorLockDecision =
            eg::ResolveCursorLock(lockInputs, m_cursorLockDecision.effective);
    }
    Scene& frameScene = m_sceneRuntime.ActiveScene() != nullptr
        ? *m_sceneRuntime.ActiveScene() : scene;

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
    if (m_centerView == CenterView::Events)
        DrawEventSheet(frameScene);
    else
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
    // Raw mouse delta is collected for the whole frame (events and camera);
    // clear it here so it cannot pile up when the viewport is not drawn.
    m_rawMouseDeltaX = 0.0F;
    m_rawMouseDeltaY = 0.0F;
}

void EditorPanels::NotePlaySceneStarted(eg::render::IRenderer& renderer)
{
    const eg::EventRuntime* runtime = PlayRuntime();
    if (runtime == nullptr)
        return;
    for (const eg::MaterialPrewarmRequest& request : runtime->PrewarmRequests())
        renderer.PrewarmMaterial(request.material, request.variantMask);
    if (runtime->PrewarmOverflowed())
        m_consoleMessages.push_back(
            "Some texture swap combinations are not prewarmed; they will load on first use");
    if (runtime->DroppedRowCount() > 0) {
        m_consoleMessages.push_back(
            std::to_string(runtime->DroppedRowCount()) +
            " rows will not run because of invalid expressions");
    }
}

bool EditorPanels::LoadPlayScene(void* context, const std::string& name, Scene& outScene)
{
    EditorPanels& self = *static_cast<EditorPanels*>(context);
    if (!self.m_hasProject) {
        // Without a project only the scene that started Play exists (its
        // name is empty), reloadable from the copy taken at Play start.
        if (name.empty() && self.m_untitledPlayScene.has_value()) {
            outScene = *self.m_untitledPlayScene;
            return true;
        }
        return false;
    }
    for (const ProjectScene& entry : self.m_project.scenes) {
        if (entry.name != name)
            continue;
        std::string error;
        if (!DeserializeScene(entry.document, outScene, &error)) {
            self.m_consoleMessages.push_back(
                "Could not load scene '" + name + "': " + error);
            return false;
        }
        return true;
    }
    return false;
}

void EditorPanels::PlaySceneSwitch(void* context, SceneRuntime& runtime)
{
    (void)runtime;
    EditorPanels* panels = static_cast<EditorPanels*>(context);
    panels->m_interpolator.Clear();
    panels->m_playSceneSwitched = true;
}

void EditorPanels::DrawSceneToolbar(Scene& scene, eg::render::IRenderer& renderer)
{
    ImGuiIO& io = ImGui::GetIO();
    EnsureRecentProjectsLoaded();
    constexpr float kToggleWidth = 72.0F;
    constexpr float kAddLightWidth = 96.0F;
    const float toolbarSpacing = ImGui::GetStyle().ItemSpacing.x;
    const float rightButtonsWidth = kAddLightWidth + kToggleWidth * 2.0F + toolbarSpacing * 2.0F;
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
        // Save always saves the project. The first save asks where the
        // project file lives; later saves write straight back to it.
        if (!m_hasProject) {
            QueueFileDialog(FileDialogPurpose::SaveProjectFile);
            SetStatus("Choose where to save the project");
            return;
        }
        SaveCurrentSceneAndProject(scene);
    };
    const auto doSaveAs = [&]() {
        if (!m_hasProject) {
            QueueFileDialog(FileDialogPurpose::SaveProjectFile);
            return;
        }
        QueueFileDialog(FileDialogPurpose::SaveAsFolder);
    };
    const auto doOpenProject = [&]() { QueueFileDialog(FileDialogPurpose::OpenProjectFile); };
    const auto doNewProject = [&]() {
        PendingProjectSwitch pending;
        pending.kind = PendingProjectSwitch::Kind::NewProject;
        RequestSwitch(std::move(pending), scene);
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
    const float arrowWidth = ImGui::GetFrameHeight();
    const float wLoad = buttonWidth("Load");
    const float wRenameBtn = buttonWidth("Rename");
    const float wNewSceneBtn = buttonWidth("New Scene");
    const float wNewProjectBtn = buttonWidth("New Project");
    const float wSaveAsBtn = buttonWidth("Save As");
    const float wSaveBtn = buttonWidth("Save");
    const float rightGroupWidth =
        wNewSceneBtn + wNewProjectBtn + wSaveAsBtn + wSaveBtn + spacing * 3.0F;
    const float available = ImGui::GetContentRegionAvail().x;
    const float sceneBarWidth =
        190.0F + arrowWidth * 2.0F + wRenameBtn + spacing * 3.0F;
    float comboWidth = std::clamp(available * 0.23F, 160.0F, 300.0F);
    bool collapseRightGroup = false;
    if (sceneBarWidth + spacing + wLoad + spacing + comboWidth + spacing + rightGroupWidth >
        available) {
        comboWidth = (std::max)(140.0F,
                                available - sceneBarWidth - wLoad - spacing * 3.0F -
                                    rightGroupWidth);
        if (sceneBarWidth + spacing + wLoad + spacing + comboWidth + spacing + rightGroupWidth >
            available)
            collapseRightGroup = true;
    }
    const float rightWidth = collapseRightGroup ? buttonWidth("...") : rightGroupWidth;
    DrawSceneSwitcher(scene);
    ImGui::SameLine();
    ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
    if (ImGui::Button("Load", ImVec2(wLoad, 0.0F)))
        doOpenProject();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(comboWidth);
    const std::string comboPreview = m_hasProject ? m_project.DisplayName() : "Recent projects";
    if (ImGui::BeginCombo("##ProjectSwitcher", comboPreview.c_str())) {
        // Two projects can share a display name (same .egproj name in
        // different folders): give each row its own ID and show the parent
        // folder when the plain name would be ambiguous.
        std::unordered_map<std::string, int> stemCounts;
        for (const std::filesystem::path& recent : m_recentProjects.Paths())
            ++stemCounts[eg::PathToUtf8(recent.stem())];
        for (const std::filesystem::path& recent : m_recentProjects.Paths()) {
            const std::string fullPath = eg::PathToUtf8(recent);
            std::string label = eg::PathToUtf8(recent.stem());
            if (stemCounts[label] > 1) {
                const std::string parent = eg::PathToUtf8(recent.parent_path().filename());
                if (!parent.empty())
                    label += "  (" + parent + ")";
            }
            const bool selected = m_hasProject && recent == m_project.manifestPath;
            ImGui::PushID(fullPath.c_str());
            if (ImGui::Selectable(label.c_str(), selected))
                StageOpenProject(recent, scene);
            ImGui::PopID();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", fullPath.c_str());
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
            EnsureModelsUploaded(scene, renderer);
            if (m_modelCache.HasPending()) {
                SetStatus("Models are still loading");
            } else {
                // Refresh the stored document of the open scene so a switch back
                // to it loads the current edits, not the last save.
                if (m_hasProject && m_currentSceneIndex < m_project.scenes.size()) {
                    std::string document;
                    std::string error;
                    if (SerializeScene(scene, document, &error))
                        m_project.scenes[m_currentSceneIndex].document = std::move(document);
                }
                if (m_hasProject)
                    m_untitledPlayScene.reset();
                else
                    m_untitledPlayScene = scene;
                m_runtimeSession.StartClockOnly();
                m_interpolator.Clear();
                m_sceneRuntime.SetSwitchSink(&EditorPanels::PlaySceneSwitch, this);
                m_inputLatch.ReleaseAll();
                EventRuntimeSettings runtimeSettings;
                runtimeSettings.bounds = {&m_modelCache, RuntimeModelBounds};
                runtimeSettings.mesh = {&m_modelCache, RuntimeCollisionMesh};
                runtimeSettings.sceneProvider = {this, &EditorPanels::LoadPlayScene};
                runtimeSettings.logSink = RuntimeLogSink;
                runtimeSettings.logContext = &m_consoleMessages;
                runtimeSettings.projectRoot = m_project.rootPath;
                runtimeSettings.sceneName = CurrentSceneName();
                if (m_hasProject) {
                    for (const ProjectScene& entry : m_project.scenes)
                        runtimeSettings.sceneNames.push_back(entry.name);
                }
                m_sceneRuntime.Start(CurrentSceneName(), Scene(scene), runtimeSettings);
                m_playSceneSwitched = false;
                NotePlaySceneStarted(renderer);
                SetStatus("Play mode (fixed 60 Hz)");
            }
        }
        toolbar.Record();
    } else {
        if (m_runtimeSession.IsPaused()) {
            toolbar.Place(76.0F);
            if (ImGui::Button("Resume")) {
                m_runtimeSession.Resume();
                m_sceneRuntime.NotifyResumed();
                m_inputLatch.ReleaseAll();
                SetStatus("Runtime resumed");
            }
            toolbar.Record();
        } else {
            toolbar.Place(68.0F);
            if (ImGui::Button("Pause")) {
                m_runtimeSession.Pause();
                m_inputLatch.ReleaseAll();
                SetStatus("Runtime paused");
            }
            toolbar.Record();
        }
        toolbar.Place(60.0F);
        if (ImGui::Button("Stop")) {
            m_runtimeSession.Stop();
            m_sceneRuntime.Stop();
            m_untitledPlayScene.reset();
            m_interpolator.Clear();
            renderer.ClearMaterialCache();
            m_inputLatch.ReleaseAll();
            SetStatus("Edit mode");
        }
        toolbar.Record();
        toolbar.Place(112.0F);
        ImGui::TextDisabled("%llu fixed ticks",
                            static_cast<unsigned long long>(m_runtimeSession.TickCount()));
        toolbar.Record();
        toolbar.Place(190.0F);
        ImGui::Checkbox("Mouse to events", &m_playMouseToEvents);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Hand the viewport mouse to the event sheets during Play.\n"
                              "Hold Alt to use the editor mouse temporarily.");
        toolbar.Record();
    }
    if (!m_hasProject && !m_runtimeSession.IsPlaying()) {
        constexpr const char* untitledHint =
            "Untitled project - press Save to choose where it lives";
        toolbar.Place(ImGui::CalcTextSize(untitledHint).x);
        ImGui::TextDisabled("%s", untitledHint);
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
            // Keep the status clear of the right-aligned buttons: ellipsis-
            // truncate it to the space left before them.
            const float rightGroupStart =
                ImGui::GetWindowContentRegionMax().x - rightButtonsWidth;
            const float available = rightGroupStart - ImGui::GetCursorPosX() -
                ImGui::GetStyle().ItemSpacing.x * 2.0F;
            std::string shown = statusText;
            if (ImGui::CalcTextSize(shown.c_str()).x > available) {
                while (!shown.empty() &&
                       ImGui::CalcTextSize((shown + "...").c_str()).x > available) {
                    shown.pop_back();
                    while (!shown.empty() &&
                           (static_cast<unsigned char>(shown.back()) & 0xc0U) == 0x80U)
                        shown.pop_back(); // keep UTF-8 sequences whole
                }
                shown += "...";
            }
            if (!shown.empty() && available > 0.0F &&
                ImGui::CalcTextSize(shown.c_str()).x <= available) {
                toolbar.Place(ImGui::CalcTextSize(shown.c_str()).x);
                ImGui::TextDisabled("%s", shown.c_str());
            }
        }
    }
    // Add Light sits at the far right of the toolbar row, past the status.
    // Events/Scene toggles sit just to its left.
    {
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - kAddLightWidth -
                             toolbarSpacing - kToggleWidth * 2.0F - toolbarSpacing);
        const auto toggle = [this](const char* label, const CenterView view) {
            const bool active = m_centerView == view;
            if (active)
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (ImGui::Button(label, ImVec2(kToggleWidth, 0.0F)) && !active)
                SwitchCenterView(view);
            if (active)
                ImGui::PopStyleColor();
        };
        toggle("Events", CenterView::Events);
        ImGui::SameLine();
        toggle("Scene", CenterView::Scene);
    }
    {
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - kAddLightWidth);
        ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
        if (ImGui::Button("Add Light", ImVec2(kAddLightWidth, 0.0F))) {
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
        m_eventSheetPanel.RefreshAfterHistory(scene.Events());
    } else if (shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_Y)) {
        m_history.Redo(scene);
        m_eventSheetPanel.RefreshAfterHistory(scene.Events());
    }
    // During Play the panels show the runtime scene: a created (or deleted)
    // instance must not clear the selection against the edit scene.
    const Scene* selectionScene = &scene;
    if (m_sceneRuntime.ActiveScene() != nullptr)
        selectionScene = m_sceneRuntime.ActiveScene();
    if (selectionScene->FindObject(m_selectedObjectId) == nullptr) {
        m_selectedObjectId = 0;
        m_selectedObjectIds.clear();
    }
    DrawSceneRenamePopup(scene);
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
        if (entry.runtimeDead)
            continue; // deleted runtime instance: no row
        if (entry.templateId != 0)
            masterRepresentative.try_emplace(entry.templateId, entry.id);
    }
    const auto drawTree = [this, &scene, &masterRepresentative](auto&& self,
                                                                const std::uint64_t parentId,
                                         const int depth,
                                         std::unordered_set<std::uint64_t>& visited) -> void {
        for (const SceneObject& object : scene.Objects()) {
            if (object.runtimeDead)
                continue; // deleted runtime instance: no row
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

void EditorPanels::SwitchCenterView(const CenterView view)
{
    if (m_centerView == view)
        return;
    m_centerView = view;
    if (view == CenterView::Events) {
        // Drop viewport drag state and any latched keys; camera, selection
        // and gizmo mode stay.
        m_boxSelecting = false;
        m_boxSelectionAdditive = false;
        m_gizmoWasUsing = false;
        m_inputLatch.ReleaseAll();
    }
}

void EditorPanels::DrawEventSheet(Scene& scene)
{
    ImGui::BeginChild("EventSheetPanel", ImVec2(0.0F, 0.0F));
    const bool readOnly = m_runtimeSession.IsPlaying();
    if (readOnly)
        ImGui::TextDisabled("Event sheet is read-only while playing");
    if (scene.Events().events.empty()) {
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const char* label = "Add your first event";
        const ImVec2 labelSize = ImGui::CalcTextSize(label);
        ImGui::SetCursorPos(ImVec2((available.x - labelSize.x) * 0.5F,
                                  (available.y - labelSize.y) * 0.5F));
        ImGui::BeginDisabled(readOnly);
        if (ImGui::Button(label)) {
            const EventSheet before = scene.Events();
            scene.Events().AddEvent();
            m_history.PushEventSheetEdit(before, scene.Events());
        }
        ImGui::EndDisabled();
    } else {
        EventSheetPanelContext context;
        context.readOnly = readOnly;
        if (m_hasProject) {
            bool unchanged = m_projectSceneNames.size() == m_project.scenes.size();
            for (std::size_t index = 0; unchanged && index < m_project.scenes.size(); ++index)
                unchanged = m_projectSceneNames[index] == m_project.scenes[index].name;
            if (!unchanged) {
                m_projectSceneNames.clear();
                m_projectSceneNames.reserve(m_project.scenes.size());
                for (const eg::ProjectScene& projectScene : m_project.scenes)
                    m_projectSceneNames.push_back(projectScene.name);
            }
        } else if (!m_projectSceneNames.empty()) {
            m_projectSceneNames.clear();
        }
        context.sceneNames =
            m_projectSceneNames.empty() ? nullptr : &m_projectSceneNames;
        context.firedEvents = PlayRuntime() != nullptr
            ? &PlayRuntime()->FiredEvents()
            : nullptr;
        context.sceneOrigin = m_hasProject
            ? eg::PathToUtf8(m_project.rootPath) + "|" + CurrentSceneName()
            : "unsaved:" + CurrentSceneName();
        if (m_pendingEventTexturePath)
            context.browsedTexturePath = &*m_pendingEventTexturePath;
        const EventSheetPanelOutput output = m_eventSheetPanel.Draw(scene, context);
        m_pendingEventTexturePath.reset();
        if (!output.statusMessage.empty())
            SetStatus(output.statusMessage);
        if (output.textureBrowseRequested)
            QueueFileDialog(FileDialogPurpose::EventTexturePath);
        if (output.changed)
            m_history.PushEventSheetEdit(output.before, output.after);
    }
    ImGui::EndChild();
}

void EditorPanels::DrawViewport(Scene& scene, SceneViewportRenderer& viewport,
                                eg::render::IRenderer& renderer)
{
    // Decided in Draw (after the ticks): the ray comes from the center and
    // the editor mouse is suspended while the game holds the lock.
    const bool lockedByGame = m_cursorLockDecision.lockedByGame;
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
    if (selectionHasDirectionalLight && m_gizmoMode == GizmoMode::Scale)
        m_gizmoMode = GizmoMode::Translate;
    ToolbarFlow tools;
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
    ImGui::EndDisabled();
    toolButton("T Universal", GizmoMode::Universal);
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
    if (size.x <= 1.0F || size.y <= 1.0F) {
        m_playViewportWidth = 0.0F;
        m_playViewportHeight = 0.0F;
        m_playViewportHovered = false;
        m_playRayValid = false;
    }
    if (size.x > 1.0F && size.y > 1.0F) {
        const ImVec2 viewportPosition = ImGui::GetCursorScreenPos();
        const ImVec2 viewportBottomRight(viewportPosition.x + size.x, viewportPosition.y + size.y);
        const bool viewportHovered = ImGui::IsWindowHovered() &&
            ImGui::IsMouseHoveringRect(viewportPosition, viewportBottomRight) &&
            !ImGui::IsAnyItemActive();
        ImGuiIO& io = ImGui::GetIO();
        // Play Input Capture: while it is on, the viewport mouse belongs to
        // the events; Alt gives it back to the editor for a moment.
        const bool playMouseCapture = m_runtimeSession.IsPlaying() &&
            !m_runtimeSession.IsPaused() && m_playMouseToEvents &&
            PlayUsesMouse() && !io.KeyAlt;
        const bool editorMouse = !playMouseCapture;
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
        input.rightPressed = editorMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        input.rightDown = editorMouse && ImGui::IsMouseDown(ImGuiMouseButton_Right);
        input.leftPressed = editorMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        input.leftDown = editorMouse && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        input.middlePressed = editorMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
        input.middleDown = editorMouse && ImGui::IsMouseDown(ImGuiMouseButton_Middle);
        input.alt = io.KeyAlt;
        input.control = io.KeyCtrl;
        input.shift = io.KeyShift;
        input.gizmoOver = ImGuizmo::IsOver();
        input.gizmoUsing = ImGuizmo::IsUsing();
        input.handTool = m_gizmoMode == GizmoMode::Hand;
        input.scroll = editorMouse && (viewportHovered || m_camera.IsFlying()) ? io.MouseWheel : 0.0F;
        input.mouseDeltaX = editorMouse
            ? (m_camera.IsFlying() ? m_rawMouseDeltaX : io.MouseDelta.x) : 0.0F;
        input.mouseDeltaY = editorMouse
            ? (m_camera.IsFlying() ? m_rawMouseDeltaY : io.MouseDelta.y) : 0.0F;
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

        viewport.UpdateCameraState(m_camera, size.x, size.y);
        // Remember the rectangle and the ray for the next frame's early
        // sampling (the tick sampling above runs before the viewport is
        // drawn, so it uses this frame's size with last frame's camera).
        m_playViewportX = viewportPosition.x;
        m_playViewportY = viewportPosition.y;
        m_playViewportWidth = size.x;
        m_playViewportHeight = size.y;
        m_playViewportHovered = viewportHovered;
        Vec3 playRayOrigin{};
        Vec3 playRayDirection{};
        const float rayScreenX = lockedByGame
            ? viewportPosition.x + size.x * 0.5F
            : io.MousePos.x;
        const float rayScreenY = lockedByGame
            ? viewportPosition.y + size.y * 0.5F
            : io.MousePos.y;
        m_playRayValid = m_runtimeSession.IsPlaying() && PlayRuntime() != nullptr &&
            (PlayRuntime()->Sheet().mouse.objectPick ||
             PlayRuntime()->Sheet().mouse.ground) &&
            viewport.MakeRay(rayScreenX, rayScreenY, viewportPosition.x,
                             viewportPosition.y, size.x, size.y, playRayOrigin,
                             playRayDirection);
        m_playRayOrigin[0] = playRayOrigin.x;
        m_playRayOrigin[1] = playRayOrigin.y;
        m_playRayOrigin[2] = playRayOrigin.z;
        m_playRayDirection[0] = playRayDirection.x;
        m_playRayDirection[1] = playRayDirection.y;
        m_playRayDirection[2] = playRayDirection.z;
        m_playRayComputedThisFrame = true;
        renderer.ResizeViewport(static_cast<std::uint32_t>(size.x),
                                static_cast<std::uint32_t>(size.y));
        renderer.SetAssetBasePath(AssetBaseDirectory());
        EnsureModelsUploaded(scene, renderer);
        // Between fixed ticks, draw interpolated transforms; the scope
        // restores the real ones immediately after rendering.
        std::optional<InterpolatedRenderScope> interpolated;
        if (m_runtimeSession.IsPlaying() && !m_runtimeSession.IsPaused()) {
            interpolated.emplace(m_interpolator, scene,
                                 static_cast<float>(m_runtimeSession.InterpolationAlpha()));
        }
        renderer.RenderScene(scene, m_camera);
        interpolated.reset();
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
            static const eg::EventRuntimeStats kEmptyEventStats{};
            const eg::EventRuntimeStats& eventStats = PlayRuntime() != nullptr
                ? PlayRuntime()->Stats()
                : kEmptyEventStats;
            char overlay[400]{};
            const FrameTimeSummary timing = m_frameTimeProfiler.Summary();
            std::snprintf(overlay, sizeof(overlay),
                "%.1f FPS | frame %.2f ms (avg %.2f / p95 %.2f) | objects %zu | draws %u | %s | "
                "mouse tests %llu broad %llu frames %llu | raw %llu batches %llu cursor %llu",
                statsIo.Framerate, statsIo.DeltaTime * 1000.0F, timing.averageMilliseconds,
                timing.p95Milliseconds, scene.Objects().size(), stats.drawCalls,
                renderer.ActiveBackend(),
                static_cast<unsigned long long>(eventStats.mousePickTests),
                static_cast<unsigned long long>(eventStats.mousePickBroadReject),
                static_cast<unsigned long long>(eventStats.mousePickFrames),
                static_cast<unsigned long long>(m_debugRawEvents),
                static_cast<unsigned long long>(m_debugRawBatches),
                static_cast<unsigned long long>(m_debugCursorCalls));
            const ImVec2 textPosition(viewportPosition.x + 10.0F, viewportPosition.y + 10.0F);
            const ImVec2 textSize = ImGui::CalcTextSize(overlay);
            drawList->AddRectFilled({textPosition.x - 5.0F, textPosition.y - 3.0F},
                {textPosition.x + textSize.x + 5.0F, textPosition.y + textSize.y + 3.0F},
                IM_COL32(12, 14, 18, 190), 3.0F);
            drawList->AddText(textPosition, IM_COL32(235, 240, 245, 255), overlay);
        }
        if (playMouseCapture) {
            constexpr const char* badge = "Mouse -> Events (Alt: editor)";
            const ImVec2 badgeSize = ImGui::CalcTextSize(badge);
            const ImVec2 badgePosition(viewportPosition.x + size.x - badgeSize.x - 18.0F,
                                       viewportPosition.y + 10.0F);
            drawList->AddRectFilled({badgePosition.x - 5.0F, badgePosition.y - 3.0F},
                {badgePosition.x + badgeSize.x + 5.0F, badgePosition.y + badgeSize.y + 3.0F},
                IM_COL32(12, 14, 18, 190), 3.0F);
            drawList->AddText(badgePosition, IM_COL32(235, 240, 245, 255), badge);
        }
        if (lockedByGame) {
            constexpr const char* badge = "Cursor locked - hold Alt to release";
            const ImVec2 badgeSize = ImGui::CalcTextSize(badge);
            const ImVec2 badgePosition(viewportPosition.x + size.x - badgeSize.x - 18.0F,
                                       viewportPosition.y + 32.0F);
            drawList->AddRectFilled({badgePosition.x - 5.0F, badgePosition.y - 3.0F},
                {badgePosition.x + badgeSize.x + 5.0F, badgePosition.y + badgeSize.y + 3.0F},
                IM_COL32(12, 14, 18, 190), 3.0F);
            drawList->AddText(badgePosition, IM_COL32(255, 214, 64, 255), badge);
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
                    if (entry.runtimeDead || entry.type == ObjectType::DirectionalLight)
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
        const bool selectClick = !playMouseCapture &&
            ImGui::IsItemClicked(ImGuiMouseButton_Left);
        viewport.DrawViewGizmo(m_camera, viewportPosition.x, viewportPosition.y, size.x);
        const bool viewGizmoHovered = viewport.IsViewGizmoHovered();
        m_playViewGizmoHovered = viewGizmoHovered;
        if (viewportShortcutsAllowed) {
            const bool command = io.KeyCtrl || io.KeySuper;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_Q)) m_gizmoMode = GizmoMode::Hand;
            if (ImGui::IsKeyPressed(ImGuiKey_W)) m_gizmoMode = GizmoMode::Translate;
            if (ImGui::IsKeyPressed(ImGuiKey_E)) m_gizmoMode = GizmoMode::Rotate;
            if (ImGui::IsKeyPressed(ImGuiKey_R))
                m_gizmoMode = selectionHasDirectionalLight ? GizmoMode::Translate
                                                           : GizmoMode::Scale;
            if (ImGui::IsKeyPressed(ImGuiKey_T))
                m_gizmoMode = GizmoMode::Universal;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_L, false)) m_localSpace = !m_localSpace;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_U, false)) m_useCenterPivot = !m_useCenterPivot;
        }
        if (SceneObject* selected = scene.FindObject(m_selectedObjectId)) {
            if (!playMouseCapture && m_gizmoMode != GizmoMode::Hand) {
                int operation = ImGuizmo::TRANSLATE;
                if (m_gizmoMode == GizmoMode::Rotate) operation = ImGuizmo::ROTATE;
                if (!selectionHasDirectionalLight && m_gizmoMode == GizmoMode::Scale)
                    operation = ImGuizmo::SCALE;
                if (m_gizmoMode == GizmoMode::Universal)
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
                    // The runtime caches bounds and collision pairs by
                    // transform stamp; an external edit must invalidate them
                    // or the event sheet keeps seeing the old transform.
                    if (m_runtimeSession.IsPlaying())
                        if (eg::EventRuntime* playRuntime = PlayRuntime())
                            playRuntime->InvalidateTransforms();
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
    if (editCommitted && m_runtimeSession.IsPlaying())
        if (eg::EventRuntime* playRuntime = PlayRuntime())
            playRuntime->InvalidateTransforms();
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
                    const std::filesystem::path sceneDir = CurrentSceneDirectory();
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
