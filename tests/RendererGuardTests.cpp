// Guards the backend selection contract shared by every renderer path:
// the flag/env names parse to the right kinds and the bgfx/Diligent sets
// never overlap. Runs on every platform (no graphics backend needed).
#include <eg/render/BackendKind.hpp>

#include <cstdlib>

int main()
{
    using eg::render::BackendKind;
    using eg::render::BackendKindName;
    using eg::render::IsBgfxBackend;
    using eg::render::IsDiligentBackend;
    using eg::render::ParseBackendKind;

    if (ParseBackendKind("d3d11") != BackendKind::DiligentD3D11)
        return EXIT_FAILURE;
    if (ParseBackendKind("d3d12") != BackendKind::DiligentD3D12)
        return EXIT_FAILURE;
    if (ParseBackendKind("bgfx-vulkan") != BackendKind::BgfxVulkan)
        return EXIT_FAILURE;
    if (ParseBackendKind("bgfx-gl") != BackendKind::BgfxGl)
        return EXIT_FAILURE;
    if (ParseBackendKind("null") != BackendKind::Null)
        return EXIT_FAILURE;
    if (ParseBackendKind("bogus").has_value())
        return EXIT_FAILURE;

    if (!IsBgfxBackend(BackendKind::BgfxAuto) || IsBgfxBackend(BackendKind::DiligentD3D11))
        return EXIT_FAILURE;
    if (!IsDiligentBackend(BackendKind::DiligentD3D12) || IsDiligentBackend(BackendKind::Null))
        return EXIT_FAILURE;
    if (IsBgfxBackend(BackendKind::Null) || IsDiligentBackend(BackendKind::BgfxGl))
        return EXIT_FAILURE;

    if (BackendKindName(BackendKind::DiligentD3D11) != "d3d11")
        return EXIT_FAILURE;
    if (BackendKindName(BackendKind::BgfxD3D11) != "bgfx-d3d11")
        return EXIT_FAILURE;
    if (BackendKindName(BackendKind::Null) != "null")
        return EXIT_FAILURE;
    return EXIT_SUCCESS;
}
