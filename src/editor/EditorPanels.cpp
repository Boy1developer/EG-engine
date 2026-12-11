#include <eg/editor/EditorPanels.hpp>
#include <eg/editor/EditorInputGuards.hpp>
#include <eg/editor/NativeFileDialog.hpp>
#include <eg/editor/StartupDiagnostics.hpp>
#include <eg/engine/SceneSerializer.hpp>
#include <eg/engine/assets/ImageData.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#include <imgui.h>
#include <ImGuizmo.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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
        // Unity-style colored axis letter before a plain numeric field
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

void EditorPanels::ProcessPendingActions(const std::uintptr_t ownerWindow, Scene& scene)
{
    ProcessOnePendingAction(ownerWindow);
    ApplyMaterialDialogResults(scene);
    ApplyImportMaterialResults();
}

void EditorPanels::ProcessOnePendingAction(const std::uintptr_t ownerWindow)
{
    if (m_pendingFileDialogs.empty())
        return;
    const FileDialogPurpose purpose = m_pendingFileDialogs.front();
    m_pendingFileDialogs.pop_front();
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
        const SceneObject before = *object;
        std::string error;
        const std::string selectedPath = PathToUtf8(*result->path);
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
            std::string extension = result->path->extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](const unsigned char character) { return static_cast<char>(std::tolower(character)); });
            if (extension == ".egmat") {
                MaterialDocument document;
                if (!LoadMaterial(*result->path, document, &error)) {
                    SetStatus("Could not replace material: " + error);
                    continue;
                }
                document.material.sourceFile = selectedPath;
                *target = std::move(document.material);
            } else {
                ImageData image;
                if (!LoadImage(*result->path, image, &error)) {
                    SetStatus("Could not use image as an albedo texture: " + error);
                    continue;
                }
                Material material;
                material.albedoMap = selectedPath;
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
                target->albedoMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceNormalMap:
                target->normalMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceOrmMap:
                target->ormMap = selectedPath;
                target->roughnessMap.clear();
                target->metallicMap.clear();
                target->aoMap.clear();
                break;
            case FileDialogPurpose::ReplaceRoughnessMap:
                target->ormMap.clear();
                target->roughnessMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceMetallicMap:
                target->ormMap.clear();
                target->metallicMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceAoMap:
                target->ormMap.clear();
                target->aoMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceEmissiveMap:
                target->emissiveMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceHeightMap:
                target->heightMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceSpecularMap:
                target->specularMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceDetailMaskMap:
                target->detailMaskMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceDetailAlbedoMap:
                target->detailAlbedoMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceDetailNormalMap:
                target->detailNormalMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceClearCoatMaskMap:
                target->clearCoatMaskMap = selectedPath;
                break;
            case FileDialogPurpose::ReplaceClearCoatRoughnessMap:
                target->clearCoatRoughnessMap = selectedPath;
                break;
            default: break;
            }
            changed = true;
        }
        if (changed) {
            if (!m_runtimeSession.IsPlaying()) m_history.PushObjectEdit(before, *object);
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

    DrawSceneToolbar(scene);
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
    const auto recordRecentScene = [this]() {
        const auto storage = RecentScenesStoragePath();
        if (!storage.empty()) m_recentScenes.Record(m_scenePath, storage);
    };
    const bool command = io.KeyCtrl || io.KeySuper;
    const bool shortcutAllowed = !m_runtimeSession.IsPlaying() && !io.WantTextInput &&
        !ImGui::IsAnyItemActive() && !ImGuizmo::IsUsing();
    const bool saveShortcut = shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_S);
    const bool loadShortcut = shortcutAllowed && command && ImGui::IsKeyPressed(ImGuiKey_O);

    const float scenePathWidth = std::clamp(ImGui::GetContentRegionAvail().x * 0.24F,
                                             128.0F, 250.0F);
    ToolbarFlow toolbar;
    ImGui::SetNextItemWidth(scenePathWidth);
    ImGui::InputText("Scene file", m_scenePath, sizeof(m_scenePath));
    toolbar.Record();
    ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
    toolbar.Place(52.0F);
    if (ImGui::Button("Save") || saveShortcut) {
        if (SaveScene(scene, m_scenePath, &m_status)) {
            recordRecentScene();
            SetStatus(std::string("Saved ") + m_scenePath);
        } else {
            SetStatus(m_status);
        }
    }
    toolbar.Record();
    toolbar.Place(52.0F);
    if ((ImGui::Button("Load") || loadShortcut) && m_scenePath[0] != '\0') {
        if (LoadScene(m_scenePath, scene, &m_status)) {
            recordRecentScene();
            m_history.Clear();
            m_propertyEditActive = false;
            m_propertyEditObjectId = 0;
            m_selectedObjectId = 0;
            m_selectedObjectIds.clear();
            SetStatus(std::string("Loaded ") + m_scenePath);
        } else {
            SetStatus(m_status);
        }
    }
    toolbar.Record();
    toolbar.Place(96.0F);
    if (ImGui::Button("New Scene")) {
        const SceneSnapshot before = scene.Objects();
        scene.ReplaceObjects({});
        m_propertyEditActive = false;
        m_propertyEditObjectId = 0;
        m_history.PushSceneSnapshot(before, scene.Objects());
        m_selectedObjectId = 0;
        m_selectedObjectIds.clear();
        SetStatus("New scene");
    }
    toolbar.Record();
    toolbar.Place(132.0F);
    const bool recentScenesOpen = ImGui::BeginCombo("Recent", "Recent scenes");
    toolbar.Record();
    if (recentScenesOpen) {
        for (const std::string& path : m_recentScenes.Paths()) {
            const bool selected = path == m_scenePath;
            if (ImGui::Selectable(path.c_str(), selected)) {
                std::snprintf(m_scenePath, sizeof(m_scenePath), "%s", path.c_str());
                if (LoadScene(m_scenePath, scene, &m_status)) {
                    m_history.Clear();
                    m_selectedObjectId = 0;
                    m_selectedObjectIds.clear();
                    SetStatus(std::string("Loaded ") + m_scenePath);
                } else {
                    SetStatus(m_status);
                }
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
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
    if (!m_status.empty()) {
        const float statusWidth = ImGui::CalcTextSize(m_status.c_str()).x;
        toolbar.Place(statusWidth);
        ImGui::TextDisabled("%s", m_status.c_str());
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
}

void EditorPanels::SetStatus(std::string message)
{
    m_status = std::move(message);
    m_consoleMessages.push_back(m_status);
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
            const SceneSnapshot before = scene.Objects();
            if (scene.SetParent(childId, 0)) m_history.PushSceneSnapshot(before, scene.Objects());
        } else if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_LIBRARY_TEMPLATE");
                   payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
            const auto templateId = *static_cast<const std::uint64_t*>(payload->Data);
            const SceneSnapshot before = scene.Objects();
            const std::uint64_t id = scene.Instantiate(templateId);
            if (id != 0) {
                m_history.PushSceneSnapshot(before, scene.Objects());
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
                const SceneSnapshot before = scene.Objects();
                const std::uint64_t templateId = scene.FindOrCreateTemplate(type);
                const std::uint64_t id = scene.Instantiate(templateId);
                if (!m_runtimeSession.IsPlaying())
                    m_history.PushSceneSnapshot(before, scene.Objects());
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
    const auto drawTree = [this, &scene](auto&& self, const std::uint64_t parentId,
                                         const int depth,
                                         std::unordered_set<std::uint64_t>& visited) -> void {
        for (const SceneObject& object : scene.Objects()) {
            if (object.parentId != parentId || !visited.insert(object.id).second)
                continue;
            const bool selected = std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), object.id) !=
                m_selectedObjectIds.end() || object.id == m_selectedObjectId;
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
            if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("EG_SCENE_OBJECT", &object.id, sizeof(object.id));
                ImGui::TextUnformatted(object.name.c_str());
                ImGui::EndDragDropSource();
            }
            if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_SCENE_OBJECT");
                    payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
                    const auto childId = *static_cast<const std::uint64_t*>(payload->Data);
                    const SceneSnapshot before = scene.Objects();
                    if (scene.SetParent(childId, object.id))
                        m_history.PushSceneSnapshot(before, scene.Objects());
                    else
                        SetStatus("Cannot parent an object to itself or one of its descendants");
                } else if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_LIBRARY_TEMPLATE");
                           payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
                    const auto templateId = *static_cast<const std::uint64_t*>(payload->Data);
                    const SceneSnapshot before = scene.Objects();
                    const std::uint64_t id = scene.Instantiate(templateId);
                    if (id != 0) {
                        m_history.PushSceneSnapshot(before, scene.Objects());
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
                const SceneSnapshot before = scene.Objects();
                const std::uint64_t id = scene.Instantiate(item.id);
                if (id != 0) {
                    if (!m_runtimeSession.IsPlaying())
                        m_history.PushSceneSnapshot(before, scene.Objects());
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
                    const SceneSnapshot before = scene.Objects();
                    const std::uint64_t id = scene.Instantiate(item.id);
                    if (id != 0) {
                        if (!m_runtimeSession.IsPlaying())
                            m_history.PushSceneSnapshot(before, scene.Objects());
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
    const std::filesystem::path sceneDirectory =
        std::filesystem::path(std::string(m_scenePath)).parent_path();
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
        const std::string editedName = object->name;
        dialog.Close();
        WriteStartupLog(L"Model edit apply: finished.");
        SetStatus("Updated model '" + editedName + "'");
        return;
    }

    const std::filesystem::path sceneDirectory =
        std::filesystem::path(std::string(m_scenePath)).parent_path();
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
    const std::uint64_t templateId = scene.FindOrCreateTemplate(prototype);

    const SceneSnapshot before = scene.Objects();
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
    m_history.PushSceneSnapshot(before, scene.Objects());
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
    toolButton("R Scale", GizmoMode::Scale);
    toolButton("T Universal", GizmoMode::Universal);
    tools.Place(128.0F);
    if (ImGui::Button("Add 1000 Cubes")) {
        const SceneSnapshot before = scene.Objects();
        for (int index = 0; index < 1000; ++index) {
            SceneObject& object = scene.AddObject(ObjectType::Cube);
            const int x = index % 10;
            const int z = (index / 10) % 10;
            const int y = index / 100;
            object.transform.position = {static_cast<float>(x) * 1.5F,
                static_cast<float>(y) * 1.5F, static_cast<float>(z) * 1.5F};
        }
        m_history.PushSceneSnapshot(before, scene.Objects());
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
        const bool cameraInputAllowed = !io.WantTextInput;
        const bool viewportShortcutsAllowed = eg::editor::AllowViewportShortcuts(
            viewportHovered, io.WantTextInput, ImGui::IsAnyItemActive(), m_camera.IsFlying(),
            ImGuizmo::IsOver() || ImGuizmo::IsUsing());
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
            if (viewportShortcutsAllowed && ImGui::IsKeyPressed(ImGuiKey_P))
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
            if (command && ImGui::IsKeyPressed(ImGuiKey_D)) {
                if (scene.FindObject(m_selectedObjectId) != nullptr) {
                    const SceneSnapshot before = scene.Objects();
                    const std::uint64_t copyId = scene.DuplicateObject(m_selectedObjectId);
                    if (copyId != 0 && !m_runtimeSession.IsPlaying())
                        m_history.PushSceneSnapshot(before, scene.Objects());
                    if (copyId != 0) {
                        m_selectedObjectId = copyId;
                        m_selectedObjectIds = {copyId};
                    }
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                const std::vector<std::uint64_t> ids = m_selectedObjectIds.empty()
                    ? std::vector<std::uint64_t>{m_selectedObjectId} : m_selectedObjectIds;
                const SceneSnapshot before = scene.Objects();
                for (const std::uint64_t id : ids) scene.RemoveObject(id);
                if (!m_runtimeSession.IsPlaying())
                    m_history.PushSceneSnapshot(before, scene.Objects());
                m_selectedObjectId = 0;
                m_selectedObjectIds.clear();
            }
        }
        m_rawMouseDeltaX = 0.0F;
        m_rawMouseDeltaY = 0.0F;

        viewport.UpdateCameraState(m_camera, size.x, size.y);
        renderer.ResizeViewport(static_cast<std::uint32_t>(size.x),
                                static_cast<std::uint32_t>(size.y));
        renderer.SetAssetBasePath(
            std::filesystem::path(std::string(m_scenePath)).parent_path());
        EnsureModelsUploaded(scene, renderer);
        renderer.RenderScene(scene, m_camera);
        const auto textureId = reinterpret_cast<ImTextureID>(renderer.ViewportTexture());
        ImGui::Image(textureId, size);
        if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_LIBRARY_TEMPLATE");
                payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
                const auto templateId = *static_cast<const std::uint64_t*>(payload->Data);
                const SceneSnapshot before = scene.Objects();
                const std::uint64_t id = scene.Instantiate(templateId);
                if (SceneObject* object = scene.FindObject(id)) {
                    Vec3 groundPosition{};
                    if (viewport.IntersectGroundPlane(io.MousePos.x, io.MousePos.y,
                            viewportPosition.x, viewportPosition.y, size.x, size.y,
                            groundPosition))
                        object->transform.position = groundPosition;
                    m_history.PushSceneSnapshot(before, scene.Objects());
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
        drawList->PopClipRect();
        const bool selectClick = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        viewport.DrawViewGizmo(m_camera, viewportPosition.x, viewportPosition.y, size.x);
        const bool viewGizmoHovered = viewport.IsViewGizmoHovered();
        if (viewportShortcutsAllowed) {
            const bool command = io.KeyCtrl || io.KeySuper;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_Q)) m_gizmoMode = GizmoMode::Hand;
            if (ImGui::IsKeyPressed(ImGuiKey_W)) m_gizmoMode = GizmoMode::Translate;
            if (ImGui::IsKeyPressed(ImGuiKey_E)) m_gizmoMode = GizmoMode::Rotate;
            if (ImGui::IsKeyPressed(ImGuiKey_R)) m_gizmoMode = GizmoMode::Scale;
            if (ImGui::IsKeyPressed(ImGuiKey_T)) m_gizmoMode = GizmoMode::Universal;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_L)) m_localSpace = !m_localSpace;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_U)) m_useCenterPivot = !m_useCenterPivot;
        }
        if (SceneObject* selected = scene.FindObject(m_selectedObjectId)) {
            if (m_gizmoMode != GizmoMode::Hand) {
                int operation = ImGuizmo::TRANSLATE;
                if (m_gizmoMode == GizmoMode::Rotate) operation = ImGuizmo::ROTATE;
                if (m_gizmoMode == GizmoMode::Scale) operation = ImGuizmo::SCALE;
                if (m_gizmoMode == GizmoMode::Universal) operation = ImGuizmo::UNIVERSAL;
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
                    if (!m_runtimeSession.IsPlaying())
                        m_history.Push(m_gizmoBefore, std::move(after));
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
                    if (!m_selectedObjectIds.empty())
                        m_selectedObjectId = m_selectedObjectIds.back();
                } else {
                    const std::uint64_t hit = viewport.Pick(scene, current.x, current.y,
                        viewportPosition.x, viewportPosition.y, size.x, size.y,
                        MakeBoundsProvider());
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

        float scale[] = {object->transform.scale.x, object->transform.scale.y,
                         object->transform.scale.z};
        if (DrawVec3("Size", scale, editActivated, editCommitted))
            object->transform.scale = {scale[0], scale[1], scale[2]};
        ImGui::EndTable();
    }
    ImGui::SeparatorText("Material");
    bool clearedTexture = false;
    const auto textureSlot = [this, object, &clearedTexture, &renderer](
                                 const char* label, const char* id, std::string& path,
                                 const FileDialogPurpose purpose, const int slotIndex,
                                 const std::string& sourceFile, const bool srgb) {
        ImGui::PushID(id);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine(92.0F);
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
                        std::filesystem::path(std::string(m_scenePath)).parent_path();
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
                if (thumbnailView != nullptr) thumbnailWidth = 28.0F + itemSpacing;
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
            ImGui::Image(reinterpret_cast<ImTextureID>(thumbnailView), ImVec2(28.0F, 28.0F));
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
    // Unity-style slider + numeric box on one row for 0..1 material values.
    const auto sliderNumeric = [&](const char* label, float& value, const float minimum = 0.0F,
                                   const float maximum = 1.0F) {
        ImGui::PushID(label);
        // Responsive split of the actually available width between the
        // slider, the numeric field, and its label, so nothing is clipped
        // at any panel width or screen resolution.
        const float availableWidth = ImGui::GetContentRegionAvail().x;
        const float itemSpacing = ImGui::GetStyle().ItemSpacing.x;
        const float labelWidth = ImGui::CalcTextSize(label).x;
        float inputWidth = (std::min)(availableWidth * 0.30F, 84.0F);
        float sliderWidth =
            availableWidth - inputWidth - labelWidth - itemSpacing * 2.0F;
        if (sliderWidth < 40.0F) {
            sliderWidth = 40.0F;
            inputWidth = (std::max)(availableWidth - sliderWidth - labelWidth -
                                        itemSpacing * 2.0F,
                                    24.0F);
        }
        ImGui::SetNextItemWidth(sliderWidth);
        ImGui::SliderFloat("##slider", &value, minimum, maximum, "%.2f");
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(inputWidth);
        ImGui::InputFloat(label, &value, 0.0F, 0.0F, "%.2f");
        value = (std::clamp)(value, minimum, maximum);
        editActivated |= ImGui::IsItemActivated();
        editCommitted |= ImGui::IsItemDeactivatedAfterEdit();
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
                                  const char* format = "%.3f") {
        NumericFloat(label, value, step, minimum, maximum, format);
        trackEdit();
    };
    const auto colorField = [&](const char* label, Vec3& color) {
        float values[] = {color.x, color.y, color.z};
        if (ImGui::ColorEdit3(label, values)) color = {values[0], values[1], values[2]};
        trackEdit();
    };
    const auto checkboxTracked = [&](const char* label, bool& value) {
        ImGui::Checkbox(label, &value);
        trackEdit();
    };
    const auto comboEnum = [&](const char* label, int& value, const char* const* items,
                               const int count) {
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
        ImGui::PopID();
    };
    const auto drawMaterial = [&](Material& material, const int slotIndex) {
        ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
        if (ImGui::Button("Replace Material...")) {
            m_pendingMaterialObjectId = object->id;
            m_pendingMaterialSlot = slotIndex;
            QueueFileDialog(FileDialogPurpose::ReplaceMaterial);
        }
        textureSlot("Albedo", "albedo", material.albedoMap,
                    FileDialogPurpose::ReplaceAlbedoMap, slotIndex,
                    material.sourceFile, true);
        textureSlot("Normal", "normal", material.normalMap,
                    FileDialogPurpose::ReplaceNormalMap, slotIndex,
                    material.sourceFile, false);
        textureSlot("ORM", "orm", material.ormMap,
                    FileDialogPurpose::ReplaceOrmMap, slotIndex,
                    material.sourceFile, false);
        textureSlot("Roughness", "roughness", material.roughnessMap,
                    FileDialogPurpose::ReplaceRoughnessMap, slotIndex,
                    material.sourceFile, false);
        textureSlot("Metallic", "metallic", material.metallicMap,
                    FileDialogPurpose::ReplaceMetallicMap, slotIndex,
                    material.sourceFile, false);
        textureSlot("AO", "ao", material.aoMap,
                    FileDialogPurpose::ReplaceAoMap, slotIndex,
                    material.sourceFile, false);
        textureSlot("Emissive", "emissive", material.emissiveMap,
                    FileDialogPurpose::ReplaceEmissiveMap, slotIndex,
                    material.sourceFile, true);
        ImGui::EndDisabled();
        colorField("Base Color", material.baseColor);
        sliderNumeric("Metallic", material.metallic);
        sliderNumeric("Roughness", material.roughness);

        if (ImGui::CollapsingHeader("Surface")) {
            static const char* surfaceItems[] = {"Opaque", "Cutout", "Fade", "Transparent"};
            int surfaceValue = static_cast<int>(material.surfaceType);
            comboEnum("Surface Type", surfaceValue, surfaceItems, 4);
            material.surfaceType = static_cast<SurfaceType>(surfaceValue);
            if (material.surfaceType == SurfaceType::Cutout)
                sliderNumeric("Alpha Cutoff", material.alphaCutoff);
            if (material.surfaceType != SurfaceType::Opaque)
                sliderNumeric("Opacity", material.opacity);
            static const char* faceItems[] = {"Front", "Back", "Both"};
            int faceValue = static_cast<int>(material.renderFace);
            comboEnum("Render Face", faceValue, faceItems, 3);
            material.renderFace = static_cast<RenderFace>(faceValue);
            checkboxTracked("Cast Shadows", material.castShadows);
            checkboxTracked("Receive Shadows", material.receiveShadows);
        }
        if (ImGui::CollapsingHeader("Emission")) {
            checkboxTracked("Enabled##emission", material.emissionEnabled);
            colorField("Emission Color", material.emissive);
            numericField("Intensity", material.emissionIntensity, 0.1F, 0.0F, 1000.0F, "%.2f");
        }
        if (ImGui::CollapsingHeader("UV")) {
            numericField("Main Tiling X", material.mainTilingU, 0.1F, -10000.0F, 10000.0F);
            numericField("Main Tiling Y", material.mainTilingV, 0.1F, -10000.0F, 10000.0F);
            numericField("Main Offset X", material.mainOffsetU, 0.01F, -10000.0F, 10000.0F);
            numericField("Main Offset Y", material.mainOffsetV, 0.01F, -10000.0F, 10000.0F);
            numericField("Emissive Tiling X", material.emissiveTilingU, 0.1F, -10000.0F, 10000.0F);
            numericField("Emissive Tiling Y", material.emissiveTilingV, 0.1F, -10000.0F, 10000.0F);
            numericField("Emissive Offset X", material.emissiveOffsetU, 0.01F, -10000.0F, 10000.0F);
            numericField("Emissive Offset Y", material.emissiveOffsetV, 0.01F, -10000.0F, 10000.0F);
            checkboxTracked("Triplanar", material.triplanar);
            if (material.triplanar)
                numericField("Blend Sharpness", material.triplanarSharpness, 0.25F, 0.0F, 64.0F);
        }
        if (ImGui::CollapsingHeader("Detail Maps")) {
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Detail Mask", "detailMask", material.detailMaskMap,
                        FileDialogPurpose::ReplaceDetailMaskMap, slotIndex,
                        material.sourceFile, false);
            textureSlot("Detail Albedo", "detailAlbedo", material.detailAlbedoMap,
                        FileDialogPurpose::ReplaceDetailAlbedoMap, slotIndex,
                        material.sourceFile, true);
            textureSlot("Detail Normal", "detailNormal", material.detailNormalMap,
                        FileDialogPurpose::ReplaceDetailNormalMap, slotIndex,
                        material.sourceFile, false);
            ImGui::EndDisabled();
            numericField("Detail Normal Scale", material.detailNormalScale, 0.05F, 0.0F, 10.0F);
            numericField("Detail Tiling X", material.detailTilingU, 0.1F, -10000.0F, 10000.0F);
            numericField("Detail Tiling Y", material.detailTilingV, 0.1F, -10000.0F, 10000.0F);
            numericField("Detail Offset X", material.detailOffsetU, 0.01F, -10000.0F, 10000.0F);
            numericField("Detail Offset Y", material.detailOffsetV, 0.01F, -10000.0F, 10000.0F);
        }
        if (ImGui::CollapsingHeader("Advanced")) {
            static const char* workflowItems[] = {"Metallic", "Specular"};
            int workflowValue = static_cast<int>(material.workflow);
            comboEnum("Workflow", workflowValue, workflowItems, 2);
            material.workflow = static_cast<MaterialWorkflow>(workflowValue);
            if (material.workflow == MaterialWorkflow::Specular) {
                colorField("Specular Color", material.specularColor);
                ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
                textureSlot("Specular", "specular", material.specularMap,
                            FileDialogPurpose::ReplaceSpecularMap, slotIndex,
                            material.sourceFile, false);
                ImGui::EndDisabled();
            } else {
                numericField("IOR", material.ior, 0.01F, 1.0F, 4.0F, "%.2f");
            }
            numericField("Normal Scale", material.normalScale, 0.05F, 0.0F, 10.0F, "%.2f");
            numericField("Occlusion Strength", material.occlusionStrength, 0.01F, 0.0F, 1.0F,
                         "%.2f");
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Height", "height", material.heightMap,
                        FileDialogPurpose::ReplaceHeightMap, slotIndex,
                        material.sourceFile, false);
            ImGui::EndDisabled();
            numericField("Height Scale", material.heightScale, 0.005F, 0.0F, 1.0F, "%.3f");
            static const char* smoothnessItems[] = {"Roughness", "Metallic Alpha", "Albedo Alpha"};
            int smoothnessValue = static_cast<int>(material.smoothnessSource);
            comboEnum("Smoothness Source", smoothnessValue, smoothnessItems, 3);
            material.smoothnessSource = static_cast<SmoothnessSource>(smoothnessValue);
            checkboxTracked("Invert Smoothness", material.invertSmoothness);
            if (!material.ormMap.empty()) {
                static const char* channelItems[] = {"None", "R", "G", "B"};
                int aoValue = material.aoChannel + 1;
                comboEnum("AO Channel", aoValue, channelItems, 4);
                material.aoChannel = static_cast<std::int8_t>(aoValue - 1);
                int roughnessValue = material.roughnessChannel + 1;
                comboEnum("Roughness Channel", roughnessValue, channelItems, 4);
                material.roughnessChannel = static_cast<std::int8_t>(roughnessValue - 1);
                int metallicValue = material.metallicChannel + 1;
                comboEnum("Metallic Channel", metallicValue, channelItems, 4);
                material.metallicChannel = static_cast<std::int8_t>(metallicValue - 1);
            }
            checkboxTracked("Specular Highlights", material.specularHighlights);
            checkboxTracked("Environment Reflections", material.environmentReflections);
            numericField("Transmission", material.transmission, 0.01F, 0.0F, 1.0F, "%.2f");
            numericField("Thickness", material.thickness, 0.1F, 0.0F, 1000.0F, "%.2f");
        }
        if (ImGui::CollapsingHeader("Clear Coat")) {
            sliderNumeric("Amount", material.clearCoat);
            sliderNumeric("Smoothness##coat", material.clearCoatSmoothness);
            ImGui::BeginDisabled(m_runtimeSession.IsPlaying());
            textureSlot("Coat Mask", "coatMask", material.clearCoatMaskMap,
                        FileDialogPurpose::ReplaceClearCoatMaskMap, slotIndex,
                        material.sourceFile, false);
            textureSlot("Coat Roughness", "coatRoughness", material.clearCoatRoughnessMap,
                        FileDialogPurpose::ReplaceClearCoatRoughnessMap, slotIndex,
                        material.sourceFile, false);
            ImGui::EndDisabled();
        }
        if (ImGui::CollapsingHeader("Anisotropy")) {
            sliderNumeric("Strength", material.anisotropy, -1.0F, 1.0F);
            numericField("Rotation", material.anisotropyRotation, 1.0F, -360.0F, 360.0F, "%.1f");
        }
        if (ImGui::CollapsingHeader("Sheen")) {
            colorField("Sheen Color", material.sheenColor);
            sliderNumeric("Roughness##sheen", material.sheenRoughness);
        }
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
    } else {
        drawMaterial(object->material, -1);
    }
    ImGui::EndChild();
    if (clearedTexture) {
        if (!m_runtimeSession.IsPlaying())
            m_history.PushObjectEdit(frameBefore, *object);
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
        if (!m_runtimeSession.IsPlaying() && m_propertyEditObjectId == object->id)
            m_history.PushObjectEdit(std::move(m_propertyEditBefore), *object);
        m_propertyEditActive = false;
        m_propertyEditObjectId = 0;
    }
}

} // namespace eg::editor
