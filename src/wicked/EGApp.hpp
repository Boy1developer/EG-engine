#pragma once

#include "WickedEngine.h"

namespace eg::wicked {

// 3D render path: owns the starter scene, the orbit camera and the ImGui editor panels.
class EditorRenderPath : public wi::RenderPath3D {
public:
    void Load() override;
    void Update(float dt) override;

private:
    void BuildStarterScene();
    void UpdateCamera();
    void DrawPanels();

    float yaw_ = 0.6F;      // radians, rotation around +Y
    float pitch_ = 0.35F;   // radians, positive looks down
    float distance_ = 9.0F;
    wi::ecs::Entity selected_ = wi::ecs::INVALID_ENTITY;
};

class EditorApp : public wi::Application {
public:
    ~EditorApp() override;
    void Initialize() override;
    void Compose(wi::graphics::CommandList cmd) override;

private:
    EditorRenderPath renderer_;
    bool imguiReady_ = false;
};

}  // namespace eg::wicked
