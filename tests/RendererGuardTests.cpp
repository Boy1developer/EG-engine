#include <eg/render/DiligentRenderer.hpp>

#include <cstdlib>
#include <string_view>

int main()
{
    using eg::render::DiligentBackend;
    using eg::render::DiligentBackendName;
    if (std::string_view(DiligentBackendName(DiligentBackend::Direct3D11)) !=
        "Diligent Engine / Direct3D 11")
        return EXIT_FAILURE;
    if (std::string_view(DiligentBackendName(DiligentBackend::Direct3D12)) !=
        "Diligent Engine / Direct3D 12")
        return EXIT_FAILURE;
    return EXIT_SUCCESS;
}
