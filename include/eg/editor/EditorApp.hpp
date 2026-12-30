#pragma once

#include <eg/editor/EditorPanels.hpp>
#include <eg/editor/SceneViewportRenderer.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/render/IRenderer.hpp>

#include <cstdint>

namespace eg::editor {

class IUiBackend;

// Applies the EG Engine editor ImGui theme. The ImGui context must exist.
void ApplyEditorTheme();

// The portable editor state and frame sequence shared by every platform host.
// The host owns the window, the renderer and the platform specifics; this owns
// the scene, the panels and the viewport renderer.
class EditorApp {
public:
    struct FrameInput {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        float deltaSeconds = 0.0F;
    };

    // Starts the renderer and ImGui frames and draws the editor panels.
    // uiBackend may be null when the renderer owns ImGui (the Windows Diligent
    // path); otherwise the host's platform backend starts the frame.
    void DrawFrame(eg::render::IRenderer& renderer, IUiBackend* uiBackend);
    void DrawFrame(eg::render::IRenderer& renderer, IUiBackend* uiBackend,
                   const FrameInput& input);
    // Finalizes the ImGui frame and presents through the renderer.
    void EndFrame(eg::render::IRenderer& renderer, IUiBackend* uiBackend);
    void ProcessPendingActions(std::uintptr_t ownerWindow, eg::render::IRenderer& renderer);
    // Asks before closing (unsaved-changes prompt); the host stops once
    // CloseApproved reports the user confirmed.
    void RequestClose();
    bool CloseApproved() const;

    eg::Scene& Scene() { return m_scene; }
    EditorPanels& Panels() { return m_panels; }
    SceneViewportRenderer& Viewport() { return m_viewport; }

private:
    eg::Scene m_scene;
    EditorPanels m_panels;
    SceneViewportRenderer m_viewport;
};

} // namespace eg::editor
