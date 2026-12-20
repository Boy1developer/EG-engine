#include <eg/render/RendererFactory.hpp>

#include <eg/render/NullRenderer.hpp>

#ifdef EG_ENGINE_HAS_DILIGENT
#include <eg/render/DiligentRenderer.hpp>
#endif

namespace eg::render {

std::unique_ptr<IRenderer> CreateRenderer(const BackendKind kind)
{
    switch (kind) {
#ifdef EG_ENGINE_HAS_DILIGENT
    case BackendKind::DiligentD3D11:
        return std::make_unique<DiligentRenderer>(DiligentBackend::Direct3D11);
    case BackendKind::DiligentD3D12:
        return std::make_unique<DiligentRenderer>(DiligentBackend::Direct3D12);
#endif
    case BackendKind::Null:
        return std::make_unique<NullRenderer>();
    default:
        // The bgfx kinds arrive with the bgfx renderer in D2.
        return nullptr;
    }
}

} // namespace eg::render
