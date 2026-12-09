#include <eg/render/DiligentRenderer.hpp>

#include <cstdlib>
#include <cstring>
#include <iostream>

int main()
{
    eg::render::DiligentRenderer d3d11;
    if (std::strncmp(d3d11.ActiveBackend(), "Diligent Engine /", 17) != 0 ||
        std::strstr(d3d11.ActiveBackend(), "Direct3D 11") == nullptr) {
        std::cerr << "Default renderer must identify Diligent Engine / Direct3D 11.\n";
        return EXIT_FAILURE;
    }

    eg::render::DiligentRenderer d3d12(eg::render::DiligentBackend::Direct3D12);
    if (std::strncmp(d3d12.ActiveBackend(), "Diligent Engine /", 17) != 0 ||
        std::strstr(d3d12.ActiveBackend(), "Direct3D 12") == nullptr) {
        std::cerr << "D3D12 selection must remain inside Diligent Engine.\n";
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
