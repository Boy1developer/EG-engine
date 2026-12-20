#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace eg::render {

// Every renderer backend the editor can select. Diligent is temporary and
// goes away in the final step; the bgfx kinds map to its own backend choice.
enum class BackendKind : std::uint8_t {
    DiligentD3D11,
    DiligentD3D12,
    BgfxAuto,
    BgfxD3D11,
    BgfxVulkan,
    BgfxGl,
    Null,
};

inline std::optional<BackendKind> ParseBackendKind(const std::string_view name)
{
    if (name == "d3d11") return BackendKind::DiligentD3D11;
    if (name == "d3d12") return BackendKind::DiligentD3D12;
    if (name == "bgfx-auto") return BackendKind::BgfxAuto;
    if (name == "bgfx-d3d11") return BackendKind::BgfxD3D11;
    if (name == "bgfx-vulkan") return BackendKind::BgfxVulkan;
    if (name == "bgfx-gl") return BackendKind::BgfxGl;
    if (name == "null") return BackendKind::Null;
    return std::nullopt;
}

inline std::string_view BackendKindName(const BackendKind kind)
{
    switch (kind) {
    case BackendKind::DiligentD3D11: return "d3d11";
    case BackendKind::DiligentD3D12: return "d3d12";
    case BackendKind::BgfxAuto: return "bgfx-auto";
    case BackendKind::BgfxD3D11: return "bgfx-d3d11";
    case BackendKind::BgfxVulkan: return "bgfx-vulkan";
    case BackendKind::BgfxGl: return "bgfx-gl";
    case BackendKind::Null: return "null";
    }
    return "unknown";
}

inline bool IsBgfxBackend(const BackendKind kind)
{
    return kind == BackendKind::BgfxAuto || kind == BackendKind::BgfxD3D11 ||
           kind == BackendKind::BgfxVulkan || kind == BackendKind::BgfxGl;
}

inline bool IsDiligentBackend(const BackendKind kind)
{
    return kind == BackendKind::DiligentD3D11 || kind == BackendKind::DiligentD3D12;
}

} // namespace eg::render
