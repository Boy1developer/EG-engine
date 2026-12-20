#pragma once

#include <eg/editor/BenchMode.hpp>
#include <eg/editor/EditorPanels.hpp>
#include <eg/editor/SceneViewportRenderer.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/platform/IPlatform.hpp>
#include <eg/render/IRenderer.hpp>
#include <eg/render/IUiBackend.hpp>

#include <cstdint>
#include <functional>

namespace eg::editor {

// Per-frame input handed to the app by whichever window loop drives it:
// the Win32 loop in WinMain today, the GLFW loop from B6.
struct EditorFrameInput {
    float rawMouseDeltaX = 0.0F;
    float rawMouseDeltaY = 0.0F;
    std::uint64_t rawEvents = 0;
    std::uint64_t rawBatches = 0;
    std::uint64_t cursorCalls = 0;
};

// The portable editor application: one scene, the panels and the viewport,
// with a frame body shared by every window loop and renderer.
class EditorApp {
public:
    void BeginFrame(const EditorFrameInput& input);
    void ProcessActions(std::uintptr_t ownerWindow, eg::render::IRenderer& renderer);
    void DrawUi(eg::render::IRenderer& renderer);
    eg::CursorMode WantedCursorMode() const;
    bool HasPendingFileDialog() const;

    eg::Scene& Scene() { return m_scene; }
    eg::editor::EditorPanels& Panels() { return m_panels; }
    eg::editor::SceneViewportRenderer& Viewport() { return m_viewport; }

private:
    eg::Scene m_scene;
    eg::editor::EditorPanels m_panels;
    eg::editor::SceneViewportRenderer m_viewport;
};

// Applies the shared dark editor theme to the current ImGui context.
void ApplyEditorTheme();

struct EditorRunOptions {
    bool benchMode = false;
    BenchOptions benchOptions;
    // Exits after this many rendered frames (0 = run until the window
    // closes). The CI smoke run uses a small number.
    int maxFrames = 0;
};

// Portable editor loop over a platform window and a renderer. Used by the
// bgfx editor path once it exists; the Windows/Diligent entry keeps its
// Win32 message loop until the swap. platformUiFrame runs the ImGui
// platform backend's frame (the backend belongs to the caller); it may be
// empty. Returns the process exit code.
int RunEditorLoop(eg::platform::IPlatform& platform, eg::render::IRenderer& renderer,
                  eg::render::IUiBackend& ui, const EditorRunOptions& options,
                  const std::function<void()>& platformUiFrame = {});

} // namespace eg::editor
