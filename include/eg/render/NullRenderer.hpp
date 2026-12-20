#pragma once

#include <eg/render/IRenderer.hpp>
#include <eg/render/IUiBackend.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>

namespace eg::render {

// Renderer that draws nothing: it validates the editor on platforms and CI
// jobs without a GPU (the ImGui frame protocol is still driven, the draw
// data is discarded) and returns placeholder handles.
class NullRenderer final : public IRenderer, public IUiBackend {
public:
    bool Initialize(const eg::platform::NativeWindow& window, std::uint32_t width,
                    std::uint32_t height) override;
    void Resize(std::uint32_t width, std::uint32_t height) override;
    void ResizeViewport(std::uint32_t width, std::uint32_t height) override;
    void BeginFrame() override;
    void NewUiFrame(std::uint32_t width, std::uint32_t height) override;
    void RenderUi() override;
    void* TextureIdFor(TextureHandle texture) override;
    bool HandleWindowMessage(const eg::platform::NativeWindow& window,
                             std::uint32_t message, std::uintptr_t wParam,
                             std::intptr_t lParam, std::intptr_t& result) override;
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
    MeshHandle UploadMesh(std::string_view cacheKey,
                          const eg::ModelData& model) override;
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
    std::string InitializationError() const override;

private:
    std::uint32_t m_width = 0;
    std::uint32_t m_height = 0;
    bool m_initialized = false;
    TextureHandle m_nextTexture = 1;
    MeshHandle m_nextMesh = 1;
    RenderTargetHandle m_nextTarget = 1;
    std::unordered_map<std::string, MeshHandle> m_meshes;
};

} // namespace eg::render
