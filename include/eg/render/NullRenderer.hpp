#pragma once

#include <eg/render/IRenderer.hpp>

namespace eg::render {

// A renderer that draws nothing. It keeps the editor host loop and the editor
// UI code running on machines and CI jobs without a GPU, and on platforms
// before a real backend is wired.
class NullRenderer final : public IRenderer {
public:
    bool Initialize(NativeWindowHandle window, std::uint32_t width,
                    std::uint32_t height) override;
    void Resize(std::uint32_t width, std::uint32_t height) override;
    void ResizeViewport(std::uint32_t width, std::uint32_t height) override;
    void BeginFrame() override;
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

    ViewportTextureHandle ViewportTexture() const override;
    const char* ActiveBackend() const override;
    RendererStats Stats() const override;
};

} // namespace eg::render
