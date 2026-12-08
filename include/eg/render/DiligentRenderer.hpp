#pragma once

#include <eg/render/IRenderer.hpp>

#include <cstdint>
#include <memory>

namespace eg::render {

class DiligentRenderer final : public IRenderer {
public:
    DiligentRenderer();
    ~DiligentRenderer() override;

    DiligentRenderer(const DiligentRenderer&) = delete;
    DiligentRenderer& operator=(const DiligentRenderer&) = delete;

    bool Initialize(NativeWindowHandle window, std::uint32_t width,
                    std::uint32_t height) override;
    void Resize(std::uint32_t width, std::uint32_t height) override;
    void ResizeViewport(std::uint32_t width, std::uint32_t height) override;
    void BeginFrame() override;
    void RenderScene(const eg::Scene& scene,
                     const eg::editor::EditorCamera& camera) override;
    void EndFrame() override;
    void Shutdown() override;

    void BeginUiFrame();
    bool HandleWindowMessage(NativeWindowHandle window, std::uint32_t message,
                             std::uintptr_t wParam, std::intptr_t lParam,
                             std::intptr_t& result);
    ViewportTextureHandle ViewportTexture() const override;
    const char* ActiveBackend() const override;
    RendererStats Stats() const override;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace eg::render
