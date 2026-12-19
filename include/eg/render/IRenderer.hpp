#pragma once

#include <eg/engine/assets/ImageData.hpp>
#include <eg/engine/assets/ModelData.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace eg {
class Scene;
struct Material;
struct CameraView;
}

namespace eg::editor {
class EditorCamera;
}

namespace eg::render {

using NativeWindowHandle = void*;
using ViewportTextureHandle = void*;
using TextureHandle = std::uint64_t;
constexpr TextureHandle InvalidTextureHandle = 0;
using NativeTextureViewHandle = void*;
using MeshHandle = std::uint64_t;
constexpr MeshHandle InvalidMeshHandle = 0;
using RenderTargetHandle = std::uint64_t;
constexpr RenderTargetHandle InvalidRenderTargetHandle = 0;
// The editor's main viewport target; the 2-arg RenderScene renders to it.
constexpr RenderTargetHandle MainViewportTarget = 0;

// Stable cache identity shared by the editor model cache and the renderer
// mesh cache for one scene Model object (project-relative path + content hash).
inline std::string ModelMeshKey(const std::string_view modelPath,
                                const std::uint64_t modelHash)
{
    return std::string(modelPath) + "#" + std::to_string(modelHash);
}

struct RendererStats {
    std::uint32_t drawCalls = 0;
    // Material binding cache: created bindings, reuses, and constant buffer
    // uploads skipped because the previous draw had identical data.
    std::uint32_t bindingCreations = 0;
    std::uint32_t bindingHits = 0;
    std::uint32_t constantUploadsSkipped = 0;
    // Texture cache: real image decodes and binding evictions.
    std::uint32_t textureDecodes = 0;
    std::uint32_t evictions = 0;
};

// One message from the graphics debug layer. Fixed size so draining it never
// allocates; severity follows the backend's own order (0 info, 1 warning,
// 2 error, 3 fatal).
struct RendererDebugMessage {
    std::uint8_t severity = 0;
    char text[256]{};
};

// Graphics abstraction consumed by the editor. Backend API headers stay inside
// the renderer implementation module.
class IRenderer {
public:
    virtual ~IRenderer() = default;

    virtual bool Initialize(NativeWindowHandle window, std::uint32_t width,
                            std::uint32_t height) = 0;
    virtual void Resize(std::uint32_t width, std::uint32_t height) = 0;
    virtual void ResizeViewport(std::uint32_t width, std::uint32_t height) = 0;
    virtual void BeginFrame() = 0;
    // Primary entry point: renders from a plain camera view (pose + lens are
    // the only camera input the renderer knows; the clear color comes from
    // the view).
    virtual void RenderScene(const eg::Scene& scene,
                             const eg::CameraView& cameraView,
                             RenderTargetHandle target) = 0;
    // Convenience wrappers for the editor camera; they convert to a
    // CameraView and call the overload above.
    virtual void RenderScene(const eg::Scene& scene,
                             const eg::editor::EditorCamera& camera) = 0;
    // Renders to an offscreen target created with CreateRenderTarget (or to
    // the main viewport when target == MainViewportTarget).
    virtual void RenderScene(const eg::Scene& scene,
                             const eg::editor::EditorCamera& camera,
                             RenderTargetHandle target) = 0;
    virtual RenderTargetHandle CreateRenderTarget(std::uint32_t width,
                                                  std::uint32_t height) = 0;
    virtual void ResizeRenderTarget(RenderTargetHandle target, std::uint32_t width,
                                    std::uint32_t height) = 0;
    virtual void DestroyRenderTarget(RenderTargetHandle target) = 0;
    virtual ViewportTextureHandle RenderTargetTexture(RenderTargetHandle target) const = 0;
    // Cache keys are caller-stable asset identities (normally normalized paths).
    // The renderer caches the GPU resource for the life of the device.
    virtual TextureHandle UploadTexture(std::string_view cacheKey,
                                        const eg::ImageData& image, bool srgb) = 0;
    virtual NativeTextureViewHandle TextureView(TextureHandle texture) const = 0;
    virtual void ReleaseTexture(TextureHandle texture) = 0;
    // Uploads CPU model data under a caller-stable cache key (see ModelMeshKey).
    // Repeated uploads of the same key return the existing GPU mesh.
    virtual MeshHandle UploadMesh(std::string_view cacheKey,
                                  const eg::ModelData& model) = 0;
    virtual void ReleaseMesh(MeshHandle mesh) = 0;
    virtual bool HasMesh(std::string_view cacheKey) const = 0;
    virtual void EndFrame() = 0;
    virtual void Shutdown() = 0;
    // Directory that relative texture paths without a material source file
    // resolve against (the scene file's directory). Empty clears it.
    virtual void SetAssetBasePath(const std::filesystem::path& path) = 0;
    // Prepares the shader resource bindings for the variants in the mask
    // (bit i = variant i, blend * 3 + cull): decodes and uploads textures and
    // creates the bindings, so Play start does not hitch on first use.
    virtual void PrewarmMaterial(const eg::Material& material,
                                 std::uint32_t variantMask) = 0;
    // Releases every cached material binding and its texture references
    // (Play stop, device recovery).
    virtual void ClearMaterialCache() = 0;

    virtual ViewportTextureHandle ViewportTexture() const = 0;
    virtual const char* ActiveBackend() const = 0;
    virtual RendererStats Stats() const = 0;
    // Copies the debug-layer messages collected since the last call into
    // `out` (oldest first) and clears them. Returns how many were written
    // (at most `capacity`; the rest stay queued for the next call).
    virtual std::size_t DrainDebugMessages(RendererDebugMessage* out,
                                           std::size_t capacity) = 0;
};

} // namespace eg::render
