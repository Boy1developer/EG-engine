#include <eg/render/NullRenderer.hpp>

namespace eg::render {

bool NullRenderer::Initialize(NativeWindowHandle, std::uint32_t, std::uint32_t)
{
    return true;
}

void NullRenderer::Resize(std::uint32_t, std::uint32_t) {}

void NullRenderer::ResizeViewport(std::uint32_t, std::uint32_t) {}

void NullRenderer::BeginFrame() {}

void NullRenderer::RenderScene(const eg::Scene&, const eg::editor::EditorCamera&) {}

void NullRenderer::RenderScene(const eg::Scene&, const eg::editor::EditorCamera&,
                               RenderTargetHandle) {}

RenderTargetHandle NullRenderer::CreateRenderTarget(std::uint32_t, std::uint32_t)
{
    return InvalidRenderTargetHandle;
}

void NullRenderer::ResizeRenderTarget(RenderTargetHandle, std::uint32_t, std::uint32_t) {}

void NullRenderer::DestroyRenderTarget(RenderTargetHandle) {}

ViewportTextureHandle NullRenderer::RenderTargetTexture(RenderTargetHandle) const
{
    return nullptr;
}

TextureHandle NullRenderer::UploadTexture(std::string_view, const eg::ImageData&, bool)
{
    return InvalidTextureHandle;
}

NativeTextureViewHandle NullRenderer::TextureView(TextureHandle) const
{
    return nullptr;
}

void NullRenderer::ReleaseTexture(TextureHandle) {}

MeshHandle NullRenderer::UploadMesh(std::string_view, const eg::ModelData&)
{
    return InvalidMeshHandle;
}

void NullRenderer::ReleaseMesh(MeshHandle) {}

bool NullRenderer::HasMesh(std::string_view) const
{
    return false;
}

void NullRenderer::EndFrame() {}

void NullRenderer::Shutdown() {}

void NullRenderer::SetAssetBasePath(const std::filesystem::path&) {}

void NullRenderer::PrewarmMaterial(const eg::Material&, std::uint32_t) {}

void NullRenderer::ClearMaterialCache() {}

ViewportTextureHandle NullRenderer::ViewportTexture() const
{
    return nullptr;
}

const char* NullRenderer::ActiveBackend() const
{
    return "Null";
}

RendererStats NullRenderer::Stats() const
{
    return {};
}

} // namespace eg::render
