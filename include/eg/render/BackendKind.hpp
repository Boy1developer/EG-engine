#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace eg::render {

// The renderer implementations an editor session can start with. Direct3D
// exists only on Windows; Vulkan is the Linux backend; Null runs everywhere
// (GPU-less CI and headless smoke runs).
enum class BackendKind : std::uint8_t {
    DiligentD3D11,
    DiligentD3D12,
    DiligentVulkan,
    Null,
};

inline constexpr std::array<BackendKind, 4> AllBackendKinds{
    BackendKind::DiligentD3D11,
    BackendKind::DiligentD3D12,
    BackendKind::DiligentVulkan,
    BackendKind::Null,
};

// Whether this platform can create the backend. Linux has no Direct3D and
// the Windows editor stays Direct3D-only (Vulkan is the Linux backend).
constexpr bool BackendKindAvailable(const BackendKind kind)
{
#ifdef _WIN32
    return kind == BackendKind::DiligentD3D11 || kind == BackendKind::DiligentD3D12 ||
           kind == BackendKind::Null;
#else
    return kind == BackendKind::DiligentVulkan || kind == BackendKind::Null;
#endif
}

// The backend an editor session starts with when nothing is configured.
constexpr BackendKind DefaultBackendKind()
{
#ifdef _WIN32
    return BackendKind::DiligentD3D11;
#else
    return BackendKind::DiligentVulkan;
#endif
}

// The value accepted by --renderer= and EG_ENGINE_RENDERER_BACKEND.
constexpr const char* BackendKindOption(const BackendKind kind)
{
    switch (kind) {
    case BackendKind::DiligentD3D11: return "d3d11";
    case BackendKind::DiligentD3D12: return "d3d12";
    case BackendKind::DiligentVulkan: return "vulkan";
    case BackendKind::Null: return "null";
    }
    return "unknown";
}

// Human-readable name for logs and error messages.
constexpr const char* BackendKindName(const BackendKind kind)
{
    switch (kind) {
    case BackendKind::DiligentD3D11: return "Diligent Engine / Direct3D 11";
    case BackendKind::DiligentD3D12: return "Diligent Engine / Direct3D 12";
    case BackendKind::DiligentVulkan: return "Diligent Engine / Vulkan";
    case BackendKind::Null: return "Null";
    }
    return "Unknown";
}

constexpr char LowerAscii(const char character)
{
    return character >= 'A' && character <= 'Z'
        ? static_cast<char>(character - 'A' + 'a')
        : character;
}

constexpr bool EqualsIgnoreCase(const std::string_view left, const std::string_view right)
{
    if (left.size() != right.size())
        return false;
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (LowerAscii(left[index]) != LowerAscii(right[index]))
            return false;
    }
    return true;
}

// Case-insensitive, so --renderer=Vulkan and EG_ENGINE_RENDERER_BACKEND=NULL
// both work.
inline std::optional<BackendKind> ParseBackendKind(const std::string_view text)
{
    for (const BackendKind kind : AllBackendKinds) {
        if (EqualsIgnoreCase(text, BackendKindOption(kind)))
            return kind;
    }
    return std::nullopt;
}

} // namespace eg::render
