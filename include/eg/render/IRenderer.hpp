#pragma once

#include <cstdint>

namespace eg {
class Scene;
}

namespace eg::editor {
class EditorCamera;
}

namespace eg::render {

using NativeWindowHandle = void*;
using ViewportTextureHandle = void*;

struct RendererStats {
    std::uint32_t drawCalls = 0;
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
    virtual void RenderScene(const eg::Scene& scene,
                             const eg::editor::EditorCamera& camera) = 0;
    virtual void EndFrame() = 0;
    virtual void Shutdown() = 0;

    virtual ViewportTextureHandle ViewportTexture() const = 0;
    virtual const char* ActiveBackend() const = 0;
    virtual RendererStats Stats() const = 0;
};

} // namespace eg::render
