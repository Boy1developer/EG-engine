#pragma once

#include <eg/render/BackendKind.hpp>
#include <eg/render/IRenderer.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>

namespace eg::render {

// bgfx implementation of IRenderer. Runs bgfx single-threaded (no bgfx
// render thread) and renders the scene view into one main view. D2 covers
// init, resize, clear and shutdown; the scene, materials and the ImGui
// backend arrive in the following steps.
class BgfxRenderer final : public IRenderer {
public:
    explicit BgfxRenderer(BackendKind backend = BackendKind::BgfxAuto);
    ~BgfxRenderer() override;

    BgfxRenderer(const BgfxRenderer&) = delete;
    BgfxRenderer& operator=(const BgfxRenderer&) = delete;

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
    std::uint32_t ResetFlags() const;

    BackendKind m_backend = BackendKind::BgfxAuto;
    bool m_initialized = false;
    bool m_vsync = true;
    std::uint32_t m_width = 0;
    std::uint32_t m_height = 0;
    std::string m_backendName = "bgfx";
    std::string m_error;
    std::unordered_map<std::string, MeshHandle> m_meshes;
    MeshHandle m_nextMesh = 1;
};

} // namespace eg::render
