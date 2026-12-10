#pragma once

#include <eg/editor/EditorCamera.hpp>
#include <eg/editor/ModelCache.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/assets/ModelData.hpp>
#include <eg/render/IRenderer.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace eg::editor {

enum class ModelImportMode { Import, Edit };
enum class ModelImportState { Closed, Loading, Ready, Failed };

// Import/Edit dialog for 3D models: background FBX loading, live PBR preview
// on a private render target, Name/Default Size/Rotation editing, and
// per-slot material replacement. The owner (EditorPanels) supplies the
// scene, history, file-dialog queue, and asset copying on Apply.
class ModelImportDialog {
public:
    bool IsOpen() const { return m_state != ModelImportState::Closed; }
    ModelImportState State() const { return m_state; }
    ModelImportMode Mode() const { return m_mode; }
    std::uint64_t TargetObjectId() const { return m_targetObjectId; }
    const std::filesystem::path& SourcePath() const { return m_sourcePath; }
    std::uint64_t SourceHash() const { return m_sourceHash; }
    const ModelData& Data() const { return m_data; }
    const std::vector<Material>& MaterialSlots() const { return m_slots; }
    Vec3 Size() const { return m_size; }
    Vec3 Rotation() const { return m_rotation; }
    std::string Name() const { return m_nameBuffer; }

    void BeginImport(std::filesystem::path sourcePath);
    void BeginEdit(const SceneObject& object, std::filesystem::path absoluteModelPath);
    // Marks the dialog closed. The preview render target is destroyed lazily
    // at the start of the next Draw(): the current frame's ImGui draw list may
    // still reference its shader resource view (the editor renders the UI
    // after Draw returns), so destroying it here would be a use-after-free.
    void Close();

    void Draw(eg::render::IRenderer& renderer, ModelCache& cache);

    bool ConsumeApplyRequest();
    std::optional<int> TakeReplaceMaterialRequest();
    bool ApplyMaterialFile(const std::filesystem::path& path, int slotIndex,
                           std::string* error = nullptr);
    void ResetMaterialSlot(int slotIndex);

private:
    struct LoadJob {
        std::mutex mutex;
        bool done = false;
        bool ok = false;
        ModelData data;
        std::string error;
        std::uint64_t hash = 0;
    };

    void PollLoadJob();
    void DrawPreview(eg::render::IRenderer& renderer, ModelCache& cache,
                     float availableWidth, float availableHeight);
    void FocusPreviewOnModel(const ModelData& data);
    void DeferPreviewTargetDestroy();
    void FlushPendingPreviewTargets(eg::render::IRenderer& renderer);

    ModelImportState m_state = ModelImportState::Closed;
    ModelImportMode m_mode = ModelImportMode::Import;
    std::uint64_t m_targetObjectId = 0;
    std::filesystem::path m_sourcePath;
    std::uint64_t m_sourceHash = 0;
    std::shared_ptr<LoadJob> m_job;
    std::string m_error;
    ModelData m_data;
    std::vector<Material> m_slots;
    std::vector<Material> m_importedSlots;
    char m_nameBuffer[128]{};
    Vec3 m_size{1.0F, 1.0F, 1.0F};
    Vec3 m_rotation{};
    Vec3 m_lastSize{1.0F, 1.0F, 1.0F};
    bool m_uniformSize = false;
    bool m_spin = false;
    float m_spinAngleDegrees = 0.0F;
    bool m_previewDragging = false;
    bool m_focusDone = false;
    bool m_applyRequested = false;
    std::optional<int> m_replaceMaterialRequest;
    EditorCamera m_previewCamera;
    eg::render::RenderTargetHandle m_previewTarget =
        eg::render::InvalidRenderTargetHandle;
    // Preview targets released by DeferPreviewTargetDestroy; destroyed at the
    // start of the next Draw(), after the previous frame was presented.
    std::vector<eg::render::RenderTargetHandle> m_pendingDestroyTargets;
};

} // namespace eg::editor
