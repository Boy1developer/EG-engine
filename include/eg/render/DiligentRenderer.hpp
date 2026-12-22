#pragma once

#include <eg/render/IRenderer.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace eg::render {

enum class DiligentBackend : std::uint8_t {
    Direct3D11,
    Direct3D12,
    Vulkan,
};

constexpr const char* DiligentBackendName(DiligentBackend backend)
{
    switch (backend) {
    case DiligentBackend::Direct3D12: return "Diligent Engine / Direct3D 12";
    case DiligentBackend::Vulkan: return "Diligent Engine / Vulkan";
    case DiligentBackend::Direct3D11: break;
    }
    return "Diligent Engine / Direct3D 11";
}

class DiligentRenderer final : public IRenderer {
public:
    explicit DiligentRenderer(DiligentBackend backend = DiligentBackend::Direct3D11);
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

    bool BeginUiFrame() override;
    bool HandleWindowMessage(NativeWindowHandle window, std::uint32_t message,
                             std::uintptr_t wParam, std::intptr_t lParam,
                             std::intptr_t& result);
    ViewportTextureHandle ViewportTexture() const override;
    // Copies the render target image to the CPU as tightly packed 8-bit RGBA
    // rows (debug and tests). Returns false when the target is invalid.
    bool ReadRenderTargetImage(RenderTargetHandle target, std::vector<std::uint8_t>& rgba);
    const char* ActiveBackend() const override;
    const wchar_t* InitializationError() const;
    RendererStats Stats() const override;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace eg::render
