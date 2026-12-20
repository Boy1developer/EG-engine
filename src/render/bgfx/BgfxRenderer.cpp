#include <eg/render/BgfxRenderer.hpp>

#include <bgfx/bgfx.h>

#include <array>
#include <cstdint>
#include <string>

namespace eg::render {
namespace {

// View ids are reserved here once so later steps (shadow views, previews,
// ImGui) keep a stable table. The main scene view draws first.
constexpr bgfx::ViewId kMainView = 0;

bgfx::RendererType::Enum ToRendererType(const BackendKind kind)
{
    switch (kind) {
    case BackendKind::BgfxD3D11: return bgfx::RendererType::Direct3D11;
    case BackendKind::BgfxVulkan: return bgfx::RendererType::Vulkan;
    case BackendKind::BgfxGl: return bgfx::RendererType::OpenGL;
    default: return bgfx::RendererType::Count;
    }
}

bgfx::RendererType::Enum DefaultRendererType()
{
#ifdef _WIN32
    return bgfx::RendererType::Direct3D11;
#else
    return bgfx::RendererType::Vulkan;
#endif
}

constexpr std::uint32_t kClearColor = 0x13161cff; // the editor's dark blue-grey

} // namespace

BgfxRenderer::BgfxRenderer(const BackendKind backend) : m_backend(backend) {}

BgfxRenderer::~BgfxRenderer() { Shutdown(); }

std::uint32_t BgfxRenderer::ResetFlags() const
{
    return m_vsync ? BGFX_RESET_VSYNC : BGFX_RESET_NONE;
}

bool BgfxRenderer::Initialize(const eg::platform::NativeWindow& window,
                              const std::uint32_t width, const std::uint32_t height)
{
    Shutdown();
    if (window.window == nullptr || width == 0 || height == 0) {
        m_error = "The editor window has an invalid size or handle.";
        return false;
    }

    // Single-threaded bgfx: no bgfx render thread, the caller's thread
    // renders. This keeps the editor free of thread synchronization.
    bgfx::renderFrame();

    bgfx::Init init;
    init.type = ToRendererType(m_backend);
    if (init.type == bgfx::RendererType::Count)
        init.type = DefaultRendererType();
    // The renderer creates its own device/context.
    init.platformData.context = nullptr;
    init.platformData.queue = nullptr;
    init.platformData.type = bgfx::NativeWindowHandleType::Default;
    init.swapChain.nwh = window.window;
    init.swapChain.ndt = window.display;
    init.swapChain.width = width;
    init.swapChain.height = height;
    init.reset = ResetFlags();
    if (!bgfx::init(init)) {
        m_error = "bgfx could not initialize the requested graphics backend.";
        return false;
    }

    m_initialized = true;
    m_width = width;
    m_height = height;
    m_backendName = std::string("bgfx / ") + bgfx::getRendererName(bgfx::getRendererType());
    bgfx::setViewClear(kMainView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, kClearColor, 1.0F, 0);
    bgfx::setViewRect(kMainView, 0, 0, static_cast<std::uint16_t>(width),
                      static_cast<std::uint16_t>(height));
    return true;
}

void BgfxRenderer::Resize(const std::uint32_t width, const std::uint32_t height)
{
    if (!m_initialized || width == 0 || height == 0)
        return;
    m_width = width;
    m_height = height;
    bgfx::SwapChain chain;
    chain.width = width;
    chain.height = height;
    bgfx::reset(ResetFlags(), &chain);
    bgfx::setViewRect(kMainView, 0, 0, static_cast<std::uint16_t>(width),
                      static_cast<std::uint16_t>(height));
}

void BgfxRenderer::ResizeViewport(const std::uint32_t width, const std::uint32_t height)
{
    Resize(width, height);
}

void BgfxRenderer::BeginFrame()
{
    if (!m_initialized)
        return;
    bgfx::touch(kMainView);
}

void BgfxRenderer::SetVSync(const bool enabled)
{
    m_vsync = enabled;
    if (m_initialized)
        bgfx::reset(ResetFlags());
}

void BgfxRenderer::RenderScene(const eg::Scene& scene,
                               const eg::editor::EditorCamera& camera)
{
    (void)scene;
    (void)camera;
    // The scene draw list arrives with the materials step; the cleared view
    // already exercises the full frame path.
}

void BgfxRenderer::RenderScene(const eg::Scene& scene,
                               const eg::editor::EditorCamera& camera,
                               const RenderTargetHandle target)
{
    (void)target;
    RenderScene(scene, camera);
}

RenderTargetHandle BgfxRenderer::CreateRenderTarget(const std::uint32_t width,
                                                    const std::uint32_t height)
{
    (void)width;
    (void)height;
    return InvalidRenderTargetHandle;
}

void BgfxRenderer::ResizeRenderTarget(const RenderTargetHandle target,
                                      const std::uint32_t width,
                                      const std::uint32_t height)
{
    (void)target;
    (void)width;
    (void)height;
}

void BgfxRenderer::DestroyRenderTarget(const RenderTargetHandle target) { (void)target; }

ViewportTextureHandle BgfxRenderer::RenderTargetTexture(const RenderTargetHandle target) const
{
    (void)target;
    return nullptr;
}

TextureHandle BgfxRenderer::UploadTexture(std::string_view cacheKey,
                                          const eg::ImageData& image, bool srgb)
{
    (void)cacheKey;
    (void)image;
    (void)srgb;
    return InvalidTextureHandle;
}

NativeTextureViewHandle BgfxRenderer::TextureView(const TextureHandle texture) const
{
    (void)texture;
    return nullptr;
}

void BgfxRenderer::ReleaseTexture(const TextureHandle texture) { (void)texture; }

MeshHandle BgfxRenderer::UploadMesh(std::string_view cacheKey, const eg::ModelData& model)
{
    (void)model;
    const auto found = m_meshes.find(std::string(cacheKey));
    if (found != m_meshes.end())
        return found->second;
    const MeshHandle handle = m_nextMesh++;
    m_meshes.emplace(std::string(cacheKey), handle);
    return handle;
}

void BgfxRenderer::ReleaseMesh(const MeshHandle mesh)
{
    for (auto iterator = m_meshes.begin(); iterator != m_meshes.end(); ++iterator) {
        if (iterator->second == mesh) {
            m_meshes.erase(iterator);
            return;
        }
    }
}

bool BgfxRenderer::HasMesh(const std::string_view cacheKey) const
{
    return m_meshes.find(std::string(cacheKey)) != m_meshes.end();
}

void BgfxRenderer::EndFrame()
{
    if (!m_initialized)
        return;
    bgfx::frame();
}

void BgfxRenderer::Shutdown()
{
    if (!m_initialized)
        return;
    bgfx::shutdown();
    m_initialized = false;
    m_backendName = "bgfx";
}

void BgfxRenderer::SetAssetBasePath(const std::filesystem::path& path) { (void)path; }

void BgfxRenderer::PrewarmMaterial(const eg::Material& material,
                                   const std::uint32_t variantMask)
{
    (void)material;
    (void)variantMask;
}

void BgfxRenderer::ClearMaterialCache() {}

ViewportTextureHandle BgfxRenderer::ViewportTexture() const { return nullptr; }

const char* BgfxRenderer::ActiveBackend() const { return m_backendName.c_str(); }

RendererStats BgfxRenderer::Stats() const
{
    RendererStats stats;
    if (m_initialized) {
        const bgfx::Stats* bgfxStats = bgfx::getStats();
        if (bgfxStats != nullptr)
            stats.drawCalls = bgfxStats->numDraw;
    }
    return stats;
}

std::string BgfxRenderer::InitializationError() const { return m_error; }

} // namespace eg::render
