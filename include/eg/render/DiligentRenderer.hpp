#pragma once

#include <eg/render/IRenderer.hpp>
#include <eg/render/IUiBackend.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace eg::render {

enum class DiligentBackend : std::uint8_t {
    Direct3D11,
    Direct3D12,
};

constexpr const char* DiligentBackendName(DiligentBackend backend)
{
    return backend == DiligentBackend::Direct3D12
        ? "Diligent Engine / Direct3D 12"
        : "Diligent Engine / Direct3D 11";
}

class DiligentRenderer final : public IRenderer, public IUiBackend {
public:
    explicit DiligentRenderer(DiligentBackend backend = DiligentBackend::Direct3D11);
    ~DiligentRenderer() override;

    DiligentRenderer(const DiligentRenderer&) = delete;
    DiligentRenderer& operator=(const DiligentRenderer&) = delete;

    bool Initialize(const eg::platform::NativeWindow& window, std::uint32_t width,
                    std::uint32_t height) override;
    void Resize(std::uint32_t width, std::uint32_t height) override;
    void ResizeViewport(std::uint32_t width, std::uint32_t height) override;
    void BeginFrame() override;
    void SetVSync(bool enabled) override;
    void RenderScene(const eg::Scene& scene,
                     const eg::editor::EditorCamera& camera) override;
    void RenderScene(const eg::Scene& scene,
                     const eg::editor::EditorCamera& camera,
                     RenderTargetHandle target) override;
    RenderTargetHandle CreateRenderTarget(std::uint32_t width,
                                          std::uint32_t height) override;
    void ResizeRenderTarget(RenderTargetHandle target, std::uint32_t width,
                            std::uint32_t height) override;
    void DestroyRenderTarget(RenderTargetHandle target) override;
    ViewportTextureHandle RenderTargetTexture(RenderTargetHandle target) const override;
    TextureHandle UploadTexture(std::string_view cacheKey,
                                const eg::ImageData& image, bool srgb) override;
    NativeTextureViewHandle TextureView(TextureHandle texture) const override;
    void ReleaseTexture(TextureHandle texture) override;
    MeshHandle UploadMesh(std::string_view cacheKey, const eg::ModelData& model) override;
    void ReleaseMesh(MeshHandle mesh) override;
    bool HasMesh(std::string_view cacheKey) const override;
    void EndFrame() override;
    void Shutdown() override;
    void SetAssetBasePath(const std::filesystem::path& path) override;
    void PrewarmMaterial(const eg::Material& material,
                         std::uint32_t variantMask) override;
    void ClearMaterialCache() override;

    void NewUiFrame(std::uint32_t width, std::uint32_t height) override;
    void RenderUi() override;
    void* TextureIdFor(TextureHandle texture) override;
    bool HandleWindowMessage(const eg::platform::NativeWindow& window,
                             std::uint32_t message, std::uintptr_t wParam,
                             std::intptr_t lParam, std::intptr_t& result) override;
    ViewportTextureHandle ViewportTexture() const override;
    const char* ActiveBackend() const override;
    std::string InitializationError() const override;
    RendererStats Stats() const override;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace eg::render
