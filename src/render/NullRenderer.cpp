#include <eg/render/NullRenderer.hpp>

#include <imgui.h>

namespace eg::render {

bool NullRenderer::Initialize(const eg::platform::NativeWindow& window,
                              const std::uint32_t width, const std::uint32_t height)
{
    (void)window;
    m_width = width;
    m_height = height;
    m_initialized = true;
    return true;
}

void NullRenderer::Resize(const std::uint32_t width, const std::uint32_t height)
{
    m_width = width;
    m_height = height;
}

void NullRenderer::ResizeViewport(const std::uint32_t width, const std::uint32_t height)
{
    m_width = width;
    m_height = height;
}

void NullRenderer::BeginFrame() {}

void NullRenderer::NewUiFrame(const std::uint32_t width, const std::uint32_t height)
{
    (void)width;
    (void)height;
    // Keep the ImGui frame protocol valid for the editor even though the
    // draw data is thrown away.
    if (ImGui::GetCurrentContext() != nullptr)
        ImGui::NewFrame();
}

void NullRenderer::RenderUi()
{
    if (ImGui::GetCurrentContext() != nullptr)
        ImGui::Render();
}

void* NullRenderer::TextureIdFor(const TextureHandle texture)
{
    (void)texture;
    return nullptr;
}

bool NullRenderer::HandleWindowMessage(const eg::platform::NativeWindow& window,
                                       const std::uint32_t message,
                                       const std::uintptr_t wParam,
                                       const std::intptr_t lParam,
                                       std::intptr_t& result)
{
    (void)window;
    (void)message;
    (void)wParam;
    (void)lParam;
    (void)result;
    return false;
}

void NullRenderer::SetVSync(const bool enabled) { (void)enabled; }

void NullRenderer::RenderScene(const eg::Scene& scene,
                               const eg::editor::EditorCamera& camera)
{
    (void)scene;
    (void)camera;
}

void NullRenderer::RenderScene(const eg::Scene& scene,
                               const eg::editor::EditorCamera& camera,
                               const RenderTargetHandle target)
{
    (void)scene;
    (void)camera;
    (void)target;
}

RenderTargetHandle NullRenderer::CreateRenderTarget(const std::uint32_t width,
                                                    const std::uint32_t height)
{
    (void)width;
    (void)height;
    return m_nextTarget++;
}

void NullRenderer::ResizeRenderTarget(const RenderTargetHandle target,
                                      const std::uint32_t width,
                                      const std::uint32_t height)
{
    (void)target;
    (void)width;
    (void)height;
}

void NullRenderer::DestroyRenderTarget(const RenderTargetHandle target)
{
    (void)target;
}

ViewportTextureHandle NullRenderer::RenderTargetTexture(const RenderTargetHandle target) const
{
    (void)target;
    return nullptr;
}

TextureHandle NullRenderer::UploadTexture(std::string_view cacheKey,
                                          const eg::ImageData& image, const bool srgb)
{
    (void)cacheKey;
    (void)image;
    (void)srgb;
    return m_nextTexture++;
}

NativeTextureViewHandle NullRenderer::TextureView(const TextureHandle texture) const
{
    (void)texture;
    return nullptr;
}

void NullRenderer::ReleaseTexture(const TextureHandle texture) { (void)texture; }

MeshHandle NullRenderer::UploadMesh(std::string_view cacheKey, const eg::ModelData& model)
{
    (void)model;
    const auto found = m_meshes.find(std::string(cacheKey));
    if (found != m_meshes.end())
        return found->second;
    const MeshHandle handle = m_nextMesh++;
    m_meshes.emplace(std::string(cacheKey), handle);
    return handle;
}

void NullRenderer::ReleaseMesh(const MeshHandle mesh)
{
    for (auto iterator = m_meshes.begin(); iterator != m_meshes.end(); ++iterator) {
        if (iterator->second == mesh) {
            m_meshes.erase(iterator);
            return;
        }
    }
}

bool NullRenderer::HasMesh(const std::string_view cacheKey) const
{
    return m_meshes.find(std::string(cacheKey)) != m_meshes.end();
}

void NullRenderer::EndFrame() {}

void NullRenderer::Shutdown()
{
    m_meshes.clear();
    m_initialized = false;
}

void NullRenderer::SetAssetBasePath(const std::filesystem::path& path) { (void)path; }

void NullRenderer::PrewarmMaterial(const eg::Material& material,
                                   const std::uint32_t variantMask)
{
    (void)material;
    (void)variantMask;
}

void NullRenderer::ClearMaterialCache() {}

ViewportTextureHandle NullRenderer::ViewportTexture() const { return nullptr; }

const char* NullRenderer::ActiveBackend() const { return "Null"; }

RendererStats NullRenderer::Stats() const { return {}; }

std::string NullRenderer::InitializationError() const { return {}; }

} // namespace eg::render
