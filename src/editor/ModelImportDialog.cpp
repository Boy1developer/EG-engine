#include <eg/editor/ModelImportDialog.hpp>
#include <eg/editor/StartupDiagnostics.hpp>

#include <eg/engine/assets/ImageData.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <thread>
#include <utility>

namespace eg::editor {
namespace {

std::string PathToUtf8(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::string LeafName(const std::string& utf8Path)
{
    const std::size_t separator = utf8Path.find_last_of("/\\");
    return separator == std::string::npos ? utf8Path
                                          : utf8Path.substr(separator + 1);
}

std::string LowerExtension(const std::filesystem::path& path)
{
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](const unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    return extension;
}

void SetError(std::string* error, std::string message)
{
    if (error != nullptr) *error = std::move(message);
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

} // namespace

void ModelImportDialog::BeginImport(std::filesystem::path sourcePath)
{
    m_mode = ModelImportMode::Import;
    m_state = ModelImportState::Loading;
    m_targetObjectId = 0;
    m_sourcePath = std::move(sourcePath);
    m_sourceHash = 0;
    m_error.clear();
    m_data = ModelData{};
    m_slots.clear();
    m_importedSlots.clear();
    m_size = {1.0F, 1.0F, 1.0F};
    m_lastSize = m_size;
    m_rotation = {};
    m_uniformSize = false;
    m_spin = false;
    m_focusDone = false;
    m_applyRequested = false;
    m_replaceMaterialRequest.reset();

    const std::string stem = PathToUtf8(m_sourcePath.stem());
    std::snprintf(m_nameBuffer, sizeof(m_nameBuffer), "%s", stem.c_str());

    auto job = std::make_shared<LoadJob>();
    m_job = job;
    const std::filesystem::path path = m_sourcePath;
    std::thread([job, path] {
        ModelData data;
        std::string error;
        const bool ok = ImportFbx(path, data, &error);
        const std::uint64_t hash = ok ? ComputeModelContentHash(path) : 0;
        const std::lock_guard<std::mutex> lock(job->mutex);
        job->data = std::move(data);
        job->error = std::move(error);
        job->hash = hash;
        job->ok = ok;
        job->done = true;
    }).detach();
}

void ModelImportDialog::BeginEdit(const SceneObject& object,
                                  std::filesystem::path absoluteModelPath)
{
    m_mode = ModelImportMode::Edit;
    m_state = ModelImportState::Ready;
    m_targetObjectId = object.id;
    m_sourcePath = std::move(absoluteModelPath);
    m_sourceHash = object.modelHash;
    m_error.clear();
    m_job.reset();
    m_data = ModelData{};
    m_slots = object.materialSlots.empty()
                  ? std::vector<Material>{object.material}
                  : object.materialSlots;
    m_importedSlots = m_slots;
    m_size = object.transform.scale;
    m_lastSize = m_size;
    m_rotation = object.transform.rotation;
    m_uniformSize = false;
    m_spin = false;
    m_focusDone = false;
    m_applyRequested = false;
    m_replaceMaterialRequest.reset();
    std::snprintf(m_nameBuffer, sizeof(m_nameBuffer), "%s", object.name.c_str());
}

void ModelImportDialog::DeferPreviewTargetDestroy()
{
    if (m_previewTarget != eg::render::InvalidRenderTargetHandle)
        m_pendingDestroyTargets.push_back(m_previewTarget);
    m_previewTarget = eg::render::InvalidRenderTargetHandle;
}

void ModelImportDialog::FlushPendingPreviewTargets(eg::render::IRenderer& renderer)
{
    if (m_pendingDestroyTargets.empty()) return;
    for (const eg::render::RenderTargetHandle target : m_pendingDestroyTargets)
        renderer.DestroyRenderTarget(target);
    m_pendingDestroyTargets.clear();
    WriteStartupLog(L"Model import dialog: deferred preview render target destroyed.");
}

void ModelImportDialog::Close()
{
    m_state = ModelImportState::Closed;
    m_job.reset();
    m_applyRequested = false;
    m_replaceMaterialRequest.reset();
    // Deferred: the current frame may already have recorded an ImGui image
    // referencing this target; it is destroyed on the next Draw() instead.
    DeferPreviewTargetDestroy();
}

void ModelImportDialog::PollLoadJob()
{
    if (m_state != ModelImportState::Loading || !m_job) return;
    ModelData data;
    std::string error;
    bool ok = false;
    std::uint64_t hash = 0;
    bool done = false;
    {
        const std::lock_guard<std::mutex> lock(m_job->mutex);
        done = m_job->done;
        if (done) {
            ok = m_job->ok;
            data = std::move(m_job->data);
            error = std::move(m_job->error);
            hash = m_job->hash;
        }
    }
    if (!done) return;
    m_job.reset();
    if (!ok) {
        m_error = error.empty() ? "Failed to import the FBX file." : std::move(error);
        m_state = ModelImportState::Failed;
        return;
    }
    m_data = std::move(data);
    m_sourceHash = hash;
    m_slots = m_data.importedMaterials;
    if (m_slots.empty()) m_slots.push_back(Material{});
    m_importedSlots = m_slots;
    m_state = ModelImportState::Ready;
    m_focusDone = false;
}

bool ModelImportDialog::ConsumeApplyRequest()
{
    const bool requested = m_applyRequested;
    m_applyRequested = false;
    return requested;
}

std::optional<int> ModelImportDialog::TakeReplaceMaterialRequest()
{
    std::optional<int> request = m_replaceMaterialRequest;
    m_replaceMaterialRequest.reset();
    return request;
}

void ModelImportDialog::ResetMaterialSlot(const int slotIndex)
{
    if (slotIndex < 0 ||
        slotIndex >= static_cast<int>(m_importedSlots.size()) ||
        slotIndex >= static_cast<int>(m_slots.size()))
        return;
    m_slots[static_cast<std::size_t>(slotIndex)] =
        m_importedSlots[static_cast<std::size_t>(slotIndex)];
}

bool ModelImportDialog::ApplyMaterialFile(const std::filesystem::path& path,
                                          const int slotIndex, std::string* error)
{
    if (slotIndex < 0 || slotIndex >= static_cast<int>(m_slots.size())) {
        SetError(error, "The material slot no longer exists.");
        return false;
    }
    Material& slot = m_slots[static_cast<std::size_t>(slotIndex)];
    const std::string selectedPath = PathToUtf8(path);
    if (LowerExtension(path) == ".egmat") {
        MaterialDocument document;
        if (!LoadMaterial(path, document, error)) return false;
        document.material.sourceFile = selectedPath;
        slot = std::move(document.material);
        return true;
    }
    ImageData image;
    if (!LoadImage(path, image, error)) return false;
    Material replacement;
    replacement.albedoMap = selectedPath;
    slot = std::move(replacement);
    return true;
}

void ModelImportDialog::FocusPreviewOnModel(const ModelData& data)
{
    const float centerX = (data.boundsMin.x + data.boundsMax.x) * 0.5F * m_size.x;
    const float centerY = (data.boundsMin.y + data.boundsMax.y) * 0.5F * m_size.y;
    const float centerZ = (data.boundsMin.z + data.boundsMax.z) * 0.5F * m_size.z;
    const float dx = (data.boundsMax.x - data.boundsMin.x) * std::abs(m_size.x);
    const float dy = (data.boundsMax.y - data.boundsMin.y) * std::abs(m_size.y);
    const float dz = (data.boundsMax.z - data.boundsMin.z) * std::abs(m_size.z);
    float radius = 0.5F * std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!std::isfinite(radius) || radius <= 0.0F) radius = 1.0F;
    // Preview models can be authored in large or tiny units (e.g.
    // centimeters or meters): keep both clip planes comfortably outside
    // the fit distance so the whole model stays visible, and snap the
    // camera straight to the framed pose (no animation to fight Spin).
    m_previewCamera.Settings().farClip = (std::max)(500.0F, radius * 6.0F);
    m_previewCamera.Settings().nearClip =
        (std::min)(0.05F, (std::max)(radius * 0.02F, 0.0001F));
    m_previewCamera.FocusImmediate({centerX, centerY, centerZ}, radius);
    {
        wchar_t message[256]{};
        std::swprintf(message, std::size(message),
                      L"Preview focus: center=(%.3f, %.3f, %.3f) radius=%.3f "
                      L"distance=%.3f near=%.4f far=%.1f",
                      centerX, centerY, centerZ, radius,
                      m_previewCamera.OrbitDistance(),
                      m_previewCamera.Settings().nearClip,
                      m_previewCamera.Settings().farClip);
        WriteStartupLog(message);
    }
}

void ModelImportDialog::DrawPreview(eg::render::IRenderer& renderer, ModelCache& cache,
                                    const float availableWidth,
                                    const float availableHeight)
{
    ImGui::BeginChild("ImportPreview", ImVec2(availableWidth, availableHeight), true);
    const ImVec2 region = ImGui::GetContentRegionAvail();
    const ImVec2 imageSize((std::max)(region.x, 64.0F),
                           (std::max)(region.y - 30.0F, 64.0F));

    if (m_previewTarget == eg::render::InvalidRenderTargetHandle ||
        renderer.RenderTargetTexture(m_previewTarget) == nullptr) {
        DeferPreviewTargetDestroy();
        m_previewTarget = renderer.CreateRenderTarget(
            static_cast<std::uint32_t>(imageSize.x),
            static_cast<std::uint32_t>(imageSize.y));
    }
    if (m_previewTarget != eg::render::InvalidRenderTargetHandle) {
        renderer.ResizeRenderTarget(m_previewTarget,
                                    static_cast<std::uint32_t>(imageSize.x),
                                    static_cast<std::uint32_t>(imageSize.y));
        SceneObject preview;
        preview.type = ObjectType::Model;
        preview.name = "Preview";
        preview.modelPath = PathToUtf8(m_sourcePath);
        preview.modelHash = m_sourceHash;
        preview.materialSlots = m_slots;
        preview.transform.rotation = m_rotation;
        preview.transform.scale = m_size;
        Scene previewScene;
        previewScene.Objects().push_back(preview);
        std::string uploadError;
        cache.EnsureUploaded(previewScene.Objects().front(), m_sourcePath, renderer,
                             &uploadError);
        if (!m_focusDone) {
            if (const ModelData* cached =
                    cache.Find(previewScene.Objects().front())) {
                FocusPreviewOnModel(*cached);
                m_focusDone = true;
            } else if (m_mode == ModelImportMode::Import && !m_data.indices.empty()) {
                FocusPreviewOnModel(m_data);
                m_focusDone = true;
            }
        }
        renderer.RenderScene(previewScene, m_previewCamera, m_previewTarget);
        const auto texture = reinterpret_cast<ImTextureID>(
            renderer.RenderTargetTexture(m_previewTarget));
        if (texture != nullptr) ImGui::Image(texture, imageSize);

        // Same camera controls as the main editor viewport, wired the
        // same way EditorPanels builds its CameraInput: left-drag (or
        // Alt+left-drag) orbits, middle-drag (or Alt+Ctrl+left) pans,
        // Alt+right-drag dollies, right-drag flies with WASD/QE, wheel
        // zooms (or changes fly speed while flying). Plain left-drag
        // orbits here without Alt for dialog convenience, so the alt
        // flag also counts a held left button -- right-button fly still
        // triggers because alt is false on a right press unless Alt is
        // actually held. Movement keys are ignored while typing in a
        // text field (same guard as the main viewport).
        const ImGuiIO& io = ImGui::GetIO();
        CameraInput input{};
        input.deltaTime = io.DeltaTime;
        input.viewportHeight = imageSize.y;
        input.viewportHovered = ImGui::IsItemHovered();
        input.rightPressed =
            input.viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        input.rightDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
        input.leftPressed =
            input.viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        input.leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        input.middlePressed =
            input.viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
        input.middleDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
        input.alt = io.KeyAlt || io.MouseDown[ImGuiMouseButton_Left];
        input.control = io.KeyCtrl;
        input.shift = io.KeyShift;
        input.scroll = input.viewportHovered ? io.MouseWheel : 0.0F;
        input.mouseDeltaX = io.MouseDelta.x;
        input.mouseDeltaY = io.MouseDelta.y;
        if (!io.WantTextInput) {
            input.moveForward = ImGui::IsKeyDown(ImGuiKey_W);
            input.moveBackward = ImGui::IsKeyDown(ImGuiKey_S);
            input.moveLeft = ImGui::IsKeyDown(ImGuiKey_A);
            input.moveRight = ImGui::IsKeyDown(ImGuiKey_D);
            input.moveDown = ImGui::IsKeyDown(ImGuiKey_Q);
            input.moveUp = ImGui::IsKeyDown(ImGuiKey_E);
        }
        m_previewCamera.Update(input);

        if (m_spin) {
            // Turntable: orbit the preview camera around the focus pivot
            // (the model bounds center) instead of rotating the model
            // around its own origin. Applied after Update so it composes
            // with dragging instead of fighting the camera update.
            constexpr float kDegreesToRadians = 3.14159265358979323846F / 180.0F;
            const float yaw = m_previewCamera.Yaw() +
                io.DeltaTime * 45.0F * kDegreesToRadians;
            const float pitch = m_previewCamera.Pitch();
            const float cosinePitch = std::cos(pitch);
            const Vec3 forward{std::sin(yaw) * cosinePitch, std::sin(pitch),
                               -std::cos(yaw) * cosinePitch};
            const Vec3 pivot = m_previewCamera.Pivot();
            const float distance = m_previewCamera.OrbitDistance();
            m_previewCamera.SetPose({pivot.x - forward.x * distance,
                                     pivot.y - forward.y * distance,
                                     pivot.z - forward.z * distance},
                                    forward);
        }
    }

    if (ImGui::Button("Reset view")) m_focusDone = false;
    ImGui::SameLine();
    ImGui::Checkbox("Spin", &m_spin);
    ImGui::EndChild();
}

void ModelImportDialog::Draw(eg::render::IRenderer& renderer, ModelCache& cache)
{
    // Previous frame is presented by now, so targets deferred during it (for
    // example by Apply) can finally be released without dangling SRVs.
    FlushPendingPreviewTargets(renderer);
    if (m_state == ModelImportState::Closed) return;
    PollLoadJob();

    const char* title = m_mode == ModelImportMode::Edit ? "Edit 3D Model"
                                                         : "Import 3D Model";
    ImGui::SetNextWindowSize(ImVec2(960.0F, 600.0F), ImGuiCond_FirstUseEver);
    bool open = true;
    if (!ImGui::Begin(title, &open)) {
        ImGui::End();
        return;
    }
    const bool focused =
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (!open || (focused && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        ImGui::End();
        Close();
        return;
    }

    if (m_state == ModelImportState::Loading) {
        ImGui::TextUnformatted("Loading model...");
        ImGui::TextUnformatted(PathToUtf8(m_sourcePath).c_str());
        if (ImGui::Button("Cancel")) {
            ImGui::End();
            Close();
        } else {
            ImGui::End();
        }
        return;
    }
    if (m_state == ModelImportState::Failed) {
        ImGui::TextColored(ImVec4(1.0F, 0.4F, 0.4F, 1.0F), "Import failed");
        ImGui::TextWrapped("%s", m_error.c_str());
        if (ImGui::Button("Close")) {
            ImGui::End();
            Close();
        } else {
            ImGui::End();
        }
        return;
    }

    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float bottomHeight = 64.0F;
    const float previewWidth = available.x * 0.55F;
    const float bodyHeight = (std::max)(available.y - bottomHeight, 120.0F);
    DrawPreview(renderer, cache, previewWidth, bodyHeight);
    ImGui::SameLine();
    ImGui::BeginChild("ImportProperties", ImVec2(available.x - previewWidth - 8.0F,
                                                 bodyHeight),
                      true);
    ImGui::InputText("Name", m_nameBuffer, sizeof(m_nameBuffer));
    ImGui::SeparatorText("Default Size");
    {
        float values[3] = {m_size.x, m_size.y, m_size.z};
        if (ImGui::InputFloat3("Size", values)) {
            if (m_uniformSize) {
                const float deltas[3] = {std::abs(values[0] - m_lastSize.x),
                                         std::abs(values[1] - m_lastSize.y),
                                         std::abs(values[2] - m_lastSize.z)};
                const int axis = deltas[1] > deltas[0]
                                     ? (deltas[2] > deltas[1] ? 2 : 1)
                                     : (deltas[2] > deltas[0] ? 2 : 0);
                values[0] = values[1] = values[2] = values[axis];
            }
            m_size = {values[0], values[1], values[2]};
            m_lastSize = m_size;
        }
    }
    ImGui::Checkbox("Uniform size", &m_uniformSize);
    if (ImGui::Button("Fit to 1 unit")) {
        SceneObject previewKey;
        previewKey.type = ObjectType::Model;
        previewKey.modelPath = PathToUtf8(m_sourcePath);
        previewKey.modelHash = m_sourceHash;
        const ModelData* boundsData = cache.Find(previewKey);
        if (boundsData == nullptr && m_mode == ModelImportMode::Import)
            boundsData = &m_data;
        if (boundsData != nullptr) {
            const float dims[3] = {
                std::abs((boundsData->boundsMax.x - boundsData->boundsMin.x) * m_size.x),
                std::abs((boundsData->boundsMax.y - boundsData->boundsMin.y) * m_size.y),
                std::abs((boundsData->boundsMax.z - boundsData->boundsMin.z) * m_size.z)};
            const float largest = (std::max)({dims[0], dims[1], dims[2]});
            if (largest > 0.0F && std::isfinite(largest)) {
                m_size.x /= largest;
                m_size.y /= largest;
                m_size.z /= largest;
                m_lastSize = m_size;
            }
        }
    }
    ImGui::SeparatorText("Rotation");
    {
        float values[3] = {m_rotation.x, m_rotation.y, m_rotation.z};
        if (ImGui::InputFloat3("Rotation", values))
            m_rotation = {values[0], values[1], values[2]};
    }
    if (ImGui::Button("Reset rotation")) m_rotation = {};
    ImGui::SameLine();
    if (ImGui::Button("Z-up to Y-up")) m_rotation = {-90.0F, 0.0F, 0.0F};

    ImGui::SeparatorText("Materials");
    for (std::size_t index = 0; index < m_slots.size(); ++index) {
        Material& slot = m_slots[index];
        ImGui::PushID(static_cast<int>(index));
        std::string label = "Material " + std::to_string(index + 1);
        if (!slot.sourceFile.empty())
            label += " (" + LeafName(slot.sourceFile) + ")";
        else if (!slot.albedoMap.empty())
            label += " (" + LeafName(slot.albedoMap) + ")";
        // Slot actions button on its own right-aligned row above the header
        // bar (at the top-right, clear of the header), so the full-width
        // CollapsingHeader cannot claim clicks meant for the button.
        const float slotButtonWidth = ImGui::CalcTextSize("...").x +
                                      ImGui::GetStyle().FramePadding.x * 2.0F;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                             (std::max)(ImGui::GetContentRegionAvail().x -
                                            slotButtonWidth,
                                        0.0F));
        if (ImGui::SmallButton("...")) ImGui::OpenPopup("SlotActions");
        if (ImGui::BeginPopup("SlotActions")) {
            if (ImGui::MenuItem("Replace Material..."))
                m_replaceMaterialRequest = static_cast<int>(index);
            if (ImGui::MenuItem("Reset to Imported"))
                ResetMaterialSlot(static_cast<int>(index));
            if (ImGui::MenuItem("Clear Texture Maps")) {
                slot.albedoMap.clear();
                slot.normalMap.clear();
                slot.ormMap.clear();
                slot.roughnessMap.clear();
                slot.metallicMap.clear();
                slot.aoMap.clear();
                slot.emissiveMap.clear();
                slot.heightMap.clear();
                slot.specularMap.clear();
                slot.detailMaskMap.clear();
                slot.detailAlbedoMap.clear();
                slot.detailNormalMap.clear();
                slot.clearCoatMaskMap.clear();
                slot.clearCoatRoughnessMap.clear();
            }
            ImGui::EndPopup();
        }
        const bool sectionOpen =
            ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        if (sectionOpen) {
            float color[3] = {slot.baseColor.x, slot.baseColor.y, slot.baseColor.z};
            if (ImGui::ColorEdit3("Base Color", color))
                slot.baseColor = {color[0], color[1], color[2]};
            NumericFloat("Metallic", slot.metallic, 0.01F, 0.0F, 1.0F);
            NumericFloat("Roughness", slot.roughness, 0.01F, 0.0F, 1.0F);
            if (!slot.albedoMap.empty())
                ImGui::TextWrapped("Albedo: %s", LeafName(slot.albedoMap).c_str());
            if (!slot.normalMap.empty())
                ImGui::TextWrapped("Normal: %s", LeafName(slot.normalMap).c_str());
        }
        ImGui::PopID();
    }
    ImGui::EndChild();

    const float buttonWidth = 120.0F;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(
        available.x - buttonWidth * 2.0F - 16.0F, 0.0F));
    if (ImGui::Button("Cancel", ImVec2(buttonWidth, 0.0F))) {
        ImGui::End();
        Close();
        return;
    }
    ImGui::SameLine();
    if (ImGui::Button("Apply", ImVec2(buttonWidth, 0.0F))) m_applyRequested = true;
    ImGui::End();
}

} // namespace eg::editor
