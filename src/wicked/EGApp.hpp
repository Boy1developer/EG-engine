#pragma once

#include "WickedEngine.h"

namespace eg::wicked {

// 3D render path that also owns the editor shell: starter scene, orbit camera,
// menu bar, dockspace and the Scene / Inspector / FileSystem / Output panels.
class EditorRenderPath : public wi::RenderPath3D {
public:
    void Load() override;
    void Update(float dt) override;
    void PreRender() override;
    void Render() const override;
    void Compose(wi::graphics::CommandList cmd) const override;

    // ImGui::NewFrame() is called from Update() and ImGui::Render() must be called before the
    // frame ends. The frame is only closed when it was actually opened, so a frame in which
    // this path was not updated (just activated, for example) cannot break Dear ImGui.
    void RenderImGui(wi::graphics::CommandList cmd);

private:
    enum class NewEntity { Cube, Plane, Light };

    void BuildStarterScene();
    void AddEntity(NewEntity kind);
    void UpdateCamera();

    void DrawEditorUI();
    void DrawMenuBar();
    void DrawDockSpace();
    void BuildDefaultLayout();
    void DrawScenePanel();
    void DrawInspectorPanel();
    void DrawFileSystemPanel();
    void DrawOutputPanel();
    void DrawStatsPanel();

    float yaw_ = 0.6F;      // radians, rotation around +Y
    float pitch_ = 0.35F;   // radians, positive looks down
    float distance_ = 9.0F;
    wi::ecs::Entity selected_ = wi::ecs::INVALID_ENTITY;
    wi::ecs::Entity rename_entity_ = wi::ecs::INVALID_ENTITY;
    char rename_buffer_[128] = {};

    unsigned int dockspace_id_ = 0;
    bool rebuild_layout_ = true;
    bool imgui_frame_open_ = false;
    // Diagnostic switch (ui-only argument): skip the 3D render path and draw the editor shell on
    // a plain 2D path, so the side that breaks the device can be told apart.
    bool ui_only_ = false;
    bool show_scene_ = true;
    bool show_inspector_ = true;
    bool show_filesystem_ = true;
    bool show_output_ = true;
    bool show_stats_ = false;
    char scene_filter_[128] = {};
};

class EditorApp : public wi::Application {
public:
    ~EditorApp() override;
    void Initialize() override;
    void Update(float dt) override;
    void Compose(wi::graphics::CommandList cmd) override;

private:
    // Creating GPU resources and the render path while Wicked is still initializing its systems
    // on worker threads races with them, so that work is deferred until the engine reports
    // that initialization finished.
    void StartEditor();

    EditorRenderPath renderer_;
    bool imguiReady_ = false;
    bool editorStarted_ = false;
    bool start_reported_ = false;
    int frame_count_ = 0;
};

}  // namespace eg::wicked
