#include <eg/render/DiligentRenderer.hpp>

#include <eg/editor/EditorCamera.hpp>
#include <eg/editor/SceneTransform.hpp>
#include <eg/editor/StartupDiagnostics.hpp>
#include <eg/engine/CameraMath.hpp>
#include <eg/engine/MaterialBindingCache.hpp>
#include <eg/engine/MaterialKey.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef LoadImage
#undef LoadImage // Win32's resource-loading macro conflicts with eg::LoadImage.
#endif
#include <d3d11.h>
#include <d3d12.h>

#include <EngineFactoryD3D12.h>
#include <EngineFactoryD3D11.h>
#include <RenderDeviceD3D11.h>
#include <RenderDeviceD3D12.h>
#include <DebugOutput.h>
#include <DeviceContext.h>
#include <GraphicsTypes.h>
#include <PipelineState.h>
#include <RenderDevice.h>
#include <ShaderResourceBinding.h>
#include <SwapChain.h>
#include <Sampler.h>
#include <Texture.h>
#include <TextureView.h>
#include <Win32NativeWindow.h>
#include <RefCntAutoPtr.hpp>
#include <ImGuiImplWin32.hpp>

#include <DirectXMath.h>

#include <chrono>
#include <array>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <filesystem>
#include <fstream>
#include <exception>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace eg::render {
namespace {
using namespace DirectX;
using namespace Diligent;

// Debug-layer messages arrive through one process-wide callback, so they are
// kept in a fixed ring buffer shared by every renderer instance and drained
// by the editor each frame. Nothing here allocates.
constexpr std::size_t kDebugMessageCapacity = 64;
std::mutex g_debugMessageMutex;
RendererDebugMessage g_debugMessages[kDebugMessageCapacity];
std::size_t g_debugMessageWritten = 0; // monotonic; ring slot = index % capacity
std::size_t g_debugMessageRead = 0;

// UTF-8 text as a wide string for the startup log. Invalid input yields an
// empty string instead of throwing.
std::wstring WideFromUtf8(const char* text)
{
    if (text == nullptr || *text == '\0')
        return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (length <= 1)
        return {};
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wide.data(), length);
    wide.resize(static_cast<std::size_t>(length - 1));
    return wide;
}

void DILIGENT_CALL_TYPE OnDiligentDebugMessage(const DEBUG_MESSAGE_SEVERITY severity,
                                              const Char* message,
                                              const Char* function,
                                              const Char* file, const int line)
{
    char text[256]{};
    const char* messageText = message != nullptr ? message : "";
    const char* functionText = function != nullptr ? function : "";
    if (file != nullptr)
        std::snprintf(text, sizeof(text), "%s(%d): %s: %s", file, line, functionText,
                      messageText);
    else
        std::snprintf(text, sizeof(text), "%s: %s", functionText, messageText);
    {
        std::lock_guard<std::mutex> lock(g_debugMessageMutex);
        RendererDebugMessage& slot =
            g_debugMessages[g_debugMessageWritten % kDebugMessageCapacity];
        slot.severity = static_cast<std::uint8_t>(severity);
        std::memcpy(slot.text, text, sizeof(slot.text));
        ++g_debugMessageWritten;
    }
    // Mirror to the startup log so a failure on another machine leaves a file.
    const wchar_t* prefix =
        severity == DEBUG_MESSAGE_SEVERITY_FATAL_ERROR ? L"Debug fatal: "
        : severity == DEBUG_MESSAGE_SEVERITY_ERROR     ? L"Debug error: "
        : severity == DEBUG_MESSAGE_SEVERITY_WARNING   ? L"Debug warning: "
                                                      : L"Debug info: ";
    std::wstring entry = prefix;
    entry += WideFromUtf8(text);
    eg::editor::WriteStartupLog(entry.c_str());
}

// One line per fact so a failure report from any machine is readable from
// the startup log alone.
void LogDeviceDiagnostics(IRenderDevice* device, const TEXTURE_FORMAT colorFormat,
                          const DiligentBackend backend)
{
    if (device == nullptr)
        return;
    const GraphicsAdapterInfo& adapter = device->GetAdapterInfo();
    char description[sizeof(adapter.Description) + 1]{};
    std::memcpy(description, adapter.Description, sizeof(adapter.Description));
    std::wstring line = L"Renderer: backend ";
    line += backend == DiligentBackend::Direct3D12 ? L"Direct3D 12" : L"Direct3D 11";
    line += L", adapter ";
    line += WideFromUtf8(description);
    line += L" (vendor ";
    line += std::to_wstring(adapter.VendorId);
    line += L", device ";
    line += std::to_wstring(adapter.DeviceId);
    line += L"), local VRAM ";
    line += std::to_wstring(adapter.Memory.LocalMemory / (1024ULL * 1024ULL));
    line += L" MB, host-visible ";
    line += std::to_wstring(adapter.Memory.HostVisibleMemory / (1024ULL * 1024ULL));
    line += L" MB.";
    eg::editor::WriteStartupLog(line.c_str());

    const TextureFormatInfoExt& formatInfo = device->GetTextureFormatInfoExt(colorFormat);
    line = L"Renderer: swap chain format ";
    line += std::to_wstring(static_cast<std::uint32_t>(colorFormat));
    line += L", MSAA sample-count mask ";
    line += std::to_wstring(static_cast<std::uint32_t>(formatInfo.SampleCounts));
    line += L".";
    eg::editor::WriteStartupLog(line.c_str());
}

// UTF-8 form for logs and cache keys. path.string()/generic_string() use
// the system code page and throw under MSVC for characters it cannot
// represent (for example Arabic folder names on an en-US system).
std::string PathToUtf8(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

struct Vertex {
    XMFLOAT3 position;
    XMFLOAT3 normal;
    XMFLOAT2 uv;
    XMFLOAT3 tangent{};
    XMFLOAT3 bitangent{};
};

struct SceneConstants {
    XMFLOAT4X4 worldViewProjection;
    XMFLOAT4X4 world;
    XMFLOAT4X4 normal;
    XMFLOAT4 objectFlags;
};

// The HLSL PerObject cbuffer lays ObjectFlags out right after the three
// matrices; pin the CPU layout to it so the flag cannot drift silently.
static_assert(sizeof(SceneConstants) == 208);
static_assert(offsetof(SceneConstants, objectFlags) == 192);

struct MaterialConstants {
    XMFLOAT4 baseColorMetallic;
    XMFLOAT4 emissiveRoughness;
    XMFLOAT4 surfaceOptions;
    XMFLOAT4 uvMain;
    XMFLOAT4 uvEmissive;
    XMFLOAT4 uvDetail;
    XMFLOAT4 surfaceModes;
    XMFLOAT4 specularOptions;
    XMFLOAT4 ormChannels;
    XMFLOAT4 featureFlags;
    XMFLOAT4 clearCoat;
    XMFLOAT4 sheen;
    XMFLOAT4 specularParams;
    XMFLOAT4 miscParams;
};

struct FrameConstants {
    XMFLOAT4 cameraPosition;
    XMFLOAT4 ambientA;
    XMFLOAT4 ambientColumnX;
    XMFLOAT4 ambientColumnY;
    XMFLOAT4 ambientColumnZ;
    XMFLOAT4 directionalDirection[8];
    XMFLOAT4 directionalColor[8];
    XMFLOAT4 directionalShadow[8];
    XMFLOAT4 lightCounts;
    XMFLOAT4 exposure;
    XMFLOAT4X4 lightViewProjection[8];
};

struct MeshData {
    RefCntAutoPtr<IBuffer> vertices;
    RefCntAutoPtr<IBuffer> indices;
    Uint32 indexCount = 0;
    XMFLOAT3 boundsMin{};
    XMFLOAT3 boundsMax{};
};

std::filesystem::path Utf8Path(const std::string& value)
{
    const auto* begin = reinterpret_cast<const char8_t*>(value.data());
    return std::filesystem::path(std::u8string(begin, begin + value.size()));
}

void AddFace(std::vector<Vertex>& vertices, std::vector<Uint32>& indices, XMFLOAT3 normal,
             XMFLOAT3 a, XMFLOAT3 b, XMFLOAT3 c, XMFLOAT3 d)
{
    const Uint32 base = static_cast<Uint32>(vertices.size());
    vertices.insert(vertices.end(), {{a, normal, {0.0F, 1.0F}},
                                      {b, normal, {0.0F, 0.0F}},
                                      {c, normal, {1.0F, 0.0F}},
                                      {d, normal, {1.0F, 1.0F}}});
    indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void BuildCube(std::vector<Vertex>& vertices, std::vector<Uint32>& indices)
{
    AddFace(vertices, indices, {0, 0, -1}, {-.5F, -.5F, -.5F}, {-.5F, .5F, -.5F},
            {.5F, .5F, -.5F}, {.5F, -.5F, -.5F});
    AddFace(vertices, indices, {0, 0, 1}, {-.5F, -.5F, .5F}, {.5F, -.5F, .5F},
            {.5F, .5F, .5F}, {-.5F, .5F, .5F});
    AddFace(vertices, indices, {-1, 0, 0}, {-.5F, -.5F, -.5F}, {-.5F, -.5F, .5F},
            {-.5F, .5F, .5F}, {-.5F, .5F, -.5F});
    AddFace(vertices, indices, {1, 0, 0}, {.5F, -.5F, -.5F}, {.5F, .5F, -.5F},
            {.5F, .5F, .5F}, {.5F, -.5F, .5F});
    AddFace(vertices, indices, {0, 1, 0}, {-.5F, .5F, -.5F}, {-.5F, .5F, .5F},
            {.5F, .5F, .5F}, {.5F, .5F, -.5F});
    AddFace(vertices, indices, {0, -1, 0}, {-.5F, -.5F, -.5F}, {.5F, -.5F, -.5F},
            {.5F, -.5F, .5F}, {-.5F, -.5F, .5F});
}

void BuildPlane(std::vector<Vertex>& vertices, std::vector<Uint32>& indices)
{
    AddFace(vertices, indices, {0, 1, 0}, {-0.5F, 0, -0.5F}, {-0.5F, 0, 0.5F},
            {0.5F, 0, 0.5F}, {0.5F, 0, -0.5F});
}

void BuildCylinder(std::vector<Vertex>& vertices, std::vector<Uint32>& indices)
{
    constexpr int slices = 32;
    constexpr float radius = 0.5F;
    for (int slice = 0; slice < slices; ++slice) {
        const float angleA = XM_2PI * static_cast<float>(slice) / slices;
        const float angleB = XM_2PI * static_cast<float>(slice + 1) / slices;
        const XMFLOAT3 normalA{std::cos(angleA), 0.0F, std::sin(angleA)};
        const XMFLOAT3 normalB{std::cos(angleB), 0.0F, std::sin(angleB)};
        const Uint32 base = static_cast<Uint32>(vertices.size());
        vertices.insert(vertices.end(), {
            {{radius * normalA.x, -0.5F, radius * normalA.z}, normalA,
             {static_cast<float>(slice) / slices, 1.0F}},
            {{radius * normalA.x, 0.5F, radius * normalA.z}, normalA,
             {static_cast<float>(slice) / slices, 0.0F}},
            {{radius * normalB.x, -0.5F, radius * normalB.z}, normalB,
             {static_cast<float>(slice + 1) / slices, 1.0F}},
            {{radius * normalB.x, 0.5F, radius * normalB.z}, normalB,
             {static_cast<float>(slice + 1) / slices, 0.0F}},
        });
        indices.insert(indices.end(), {base, base + 1, base + 2,
                                        base + 1, base + 3, base + 2});
    }
    for (int cap = 0; cap < 2; ++cap) {
        const float y = cap == 0 ? -0.5F : 0.5F;
        const XMFLOAT3 normal{0.0F, cap == 0 ? -1.0F : 1.0F, 0.0F};
        const Uint32 center = static_cast<Uint32>(vertices.size());
        vertices.push_back({{0.0F, y, 0.0F}, normal, {0.5F, 0.5F}});
        for (int slice = 0; slice <= slices; ++slice) {
            const float angle = XM_2PI * static_cast<float>(slice) / slices;
            const float x = std::cos(angle);
            const float z = std::sin(angle);
            vertices.push_back({{radius * x, y, radius * z}, normal,
                                {0.5F + 0.5F * x, 0.5F + 0.5F * z}});
        }
        for (int slice = 0; slice < slices; ++slice) {
            const Uint32 current = center + 1 + static_cast<Uint32>(slice);
            const Uint32 next = current + 1;
            if (cap == 0) indices.insert(indices.end(), {center, current, next});
            else indices.insert(indices.end(), {center, next, current});
        }
    }
}

void BuildSphere(std::vector<Vertex>& vertices, std::vector<Uint32>& indices)
{
    constexpr int slices = 32;
    constexpr int rings = 16;
    for (int ring = 0; ring <= rings; ++ring) {
        const float latitude = -XM_PIDIV2 + XM_PI * static_cast<float>(ring) / rings;
        for (int slice = 0; slice <= slices; ++slice) {
            const float angle = XM_2PI * static_cast<float>(slice) / slices;
            const XMFLOAT3 normal{std::cos(latitude) * std::cos(angle), std::sin(latitude),
                                  std::cos(latitude) * std::sin(angle)};
            vertices.push_back({{normal.x * 0.5F, normal.y * 0.5F, normal.z * 0.5F}, normal,
                                {static_cast<float>(slice) / slices,
                                 1.0F - static_cast<float>(ring) / rings}});
        }
    }
    for (int ring = 0; ring < rings; ++ring) {
        for (int slice = 0; slice < slices; ++slice) {
            const Uint32 a = static_cast<Uint32>(ring * (slices + 1) + slice);
            const Uint32 b = a + slices + 1;
            indices.insert(indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    }
}

void BuildCapsule(std::vector<Vertex>& vertices, std::vector<Uint32>& indices)
{
    constexpr int slices = 24;
    constexpr int hemisphereRings = 8;
    constexpr int ringCount = hemisphereRings * 2 + 2;
    for (int ring = 0; ring < ringCount; ++ring) {
        const bool top = ring > hemisphereRings;
        const int localRing = top ? ring - hemisphereRings - 1 : ring;
        const float latitude = top
            ? XM_PIDIV2 * static_cast<float>(localRing) / hemisphereRings
            : -XM_PIDIV2 + XM_PIDIV2 * static_cast<float>(localRing) / hemisphereRings;
        const float y = (top ? 0.5F : -0.5F) + std::sin(latitude) * 0.5F;
        const float radius = std::cos(latitude) * 0.5F;
        for (int slice = 0; slice <= slices; ++slice) {
            const float angle = XM_2PI * static_cast<float>(slice) / slices;
            const XMFLOAT3 normal{std::cos(latitude) * std::cos(angle), std::sin(latitude),
                                  std::cos(latitude) * std::sin(angle)};
            vertices.push_back({{radius * std::cos(angle), y, radius * std::sin(angle)}, normal,
                                {static_cast<float>(slice) / slices,
                                 1.0F - static_cast<float>(ring) / (ringCount - 1)}});
        }
    }
    for (int ring = 0; ring < ringCount - 1; ++ring) {
        for (int slice = 0; slice < slices; ++slice) {
            const Uint32 a = static_cast<Uint32>(ring * (slices + 1) + slice);
            const Uint32 b = a + slices + 1;
            indices.insert(indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    }
}

// Generates per-vertex tangents/bitangents from positions and UVs
// (Lengyel accumulation over triangles, orthogonalized against the
// vertex normal). Applied to every mesh in CreateMesh so primitives and
// imported models share the same tangent-space normal mapping path;
// degenerate UV islands fall back to an arbitrary orthogonal axis.
void ComputeTangents(std::vector<Vertex>& vertices, const std::vector<Uint32>& indices)
{
    struct Accumulator {
        float tx = 0.0F, ty = 0.0F, tz = 0.0F;
        float bx = 0.0F, by = 0.0F, bz = 0.0F;
    };
    std::vector<Accumulator> accumulators(vertices.size());
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const Uint32 idx[3] = {indices[i], indices[i + 1], indices[i + 2]};
        if (idx[0] >= vertices.size() || idx[1] >= vertices.size() ||
            idx[2] >= vertices.size())
            continue;
        const Vertex& v0 = vertices[idx[0]];
        const Vertex& v1 = vertices[idx[1]];
        const Vertex& v2 = vertices[idx[2]];
        const float e1x = v1.position.x - v0.position.x;
        const float e1y = v1.position.y - v0.position.y;
        const float e1z = v1.position.z - v0.position.z;
        const float e2x = v2.position.x - v0.position.x;
        const float e2y = v2.position.y - v0.position.y;
        const float e2z = v2.position.z - v0.position.z;
        const float du1 = v1.uv.x - v0.uv.x;
        const float dv1 = v1.uv.y - v0.uv.y;
        const float du2 = v2.uv.x - v0.uv.x;
        const float dv2 = v2.uv.y - v0.uv.y;
        const float determinant = du1 * dv2 - du2 * dv1;
        if (std::abs(determinant) < 1.0e-8F) continue;
        const float scale = 1.0F / determinant;
        const float tx = (e1x * dv2 - e2x * dv1) * scale;
        const float ty = (e1y * dv2 - e2y * dv1) * scale;
        const float tz = (e1z * dv2 - e2z * dv1) * scale;
        const float bx = (e2x * du1 - e1x * du2) * scale;
        const float by = (e2y * du1 - e1y * du2) * scale;
        const float bz = (e2z * du1 - e1z * du2) * scale;
        for (const Uint32 index : idx) {
            Accumulator& acc = accumulators[index];
            acc.tx += tx;
            acc.ty += ty;
            acc.tz += tz;
            acc.bx += bx;
            acc.by += by;
            acc.bz += bz;
        }
    }
    const auto lengthOf = [](const float x, const float y, const float z) {
        return std::sqrt(x * x + y * y + z * z);
    };
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        Vertex& vertex = vertices[i];
        float nx = vertex.normal.x;
        float ny = vertex.normal.y;
        float nz = vertex.normal.z;
        const float normalLength = lengthOf(nx, ny, nz);
        if (normalLength < 1.0e-8F) {
            nx = 0.0F;
            ny = 1.0F;
            nz = 0.0F;
        } else {
            nx /= normalLength;
            ny /= normalLength;
            nz /= normalLength;
        }
        Accumulator& acc = accumulators[i];
        float tx = acc.tx - nx * (acc.tx * nx + acc.ty * ny + acc.tz * nz);
        float ty = acc.ty - ny * (acc.tx * nx + acc.ty * ny + acc.tz * nz);
        float tz = acc.tz - nz * (acc.tx * nx + acc.ty * ny + acc.tz * nz);
        if (lengthOf(tx, ty, tz) < 1.0e-6F) {
            const float ax = std::abs(nx) <= std::abs(ny) && std::abs(nx) <= std::abs(nz)
                ? 1.0F
                : 0.0F;
            const float ay = std::abs(ny) < std::abs(nx) && std::abs(ny) <= std::abs(nz)
                ? 1.0F
                : 0.0F;
            const float az = (ax == 0.0F && ay == 0.0F) ? 1.0F : 0.0F;
            const float d = ax * nx + ay * ny + az * nz;
            tx = ax - nx * d;
            ty = ay - ny * d;
            tz = az - nz * d;
        }
        const float tangentLength = (std::max)(lengthOf(tx, ty, tz), 1.0e-8F);
        tx /= tangentLength;
        ty /= tangentLength;
        tz /= tangentLength;
        float bx = acc.bx - nx * (acc.bx * nx + acc.by * ny + acc.bz * nz) -
            tx * (acc.bx * tx + acc.by * ty + acc.bz * tz);
        float by = acc.by - ny * (acc.bx * nx + acc.by * ny + acc.bz * nz) -
            ty * (acc.bx * tx + acc.by * ty + acc.bz * tz);
        float bz = acc.bz - nz * (acc.bx * nx + acc.by * ny + acc.bz * nz) -
            tz * (acc.bx * tx + acc.by * ty + acc.bz * tz);
        if (lengthOf(bx, by, bz) < 1.0e-6F) {
            bx = ny * tz - nz * ty;
            by = nz * tx - nx * tz;
            bz = nx * ty - ny * tx;
        }
        const float bitangentLength = (std::max)(lengthOf(bx, by, bz), 1.0e-8F);
        vertex.tangent = {tx, ty, tz};
        vertex.bitangent = {bx / bitangentLength, by / bitangentLength, bz / bitangentLength};
    }
}

bool CreateMesh(IRenderDevice* device, const std::vector<Vertex>& vertices,
                const std::vector<Uint32>& indices, MeshData& mesh)
{
    BufferDesc vertexDesc;
    vertexDesc.Name = "Scene vertex buffer";
    if (vertices.empty() || indices.empty())
        return false;
    std::vector<Vertex> tangentsReady = vertices;
    ComputeTangents(tangentsReady, indices);
    vertexDesc.Size = static_cast<Uint64>(tangentsReady.size() * sizeof(Vertex));
    vertexDesc.BindFlags = BIND_VERTEX_BUFFER;
    vertexDesc.Usage = USAGE_IMMUTABLE;
    const BufferData vertexData{tangentsReady.data(), vertexDesc.Size};
    device->CreateBuffer(vertexDesc, &vertexData, &mesh.vertices);
    if (!mesh.vertices)
        return false;

    BufferDesc indexDesc;
    indexDesc.Name = "Scene index buffer";
    indexDesc.Size = static_cast<Uint64>(indices.size() * sizeof(Uint32));
    indexDesc.BindFlags = BIND_INDEX_BUFFER;
    indexDesc.Usage = USAGE_IMMUTABLE;
    const BufferData indexData{indices.data(), indexDesc.Size};
    device->CreateBuffer(indexDesc, &indexData, &mesh.indices);
    if (!mesh.indices)
        return false;

    mesh.indexCount = static_cast<Uint32>(indices.size());
    mesh.boundsMin = vertices.front().position;
    mesh.boundsMax = vertices.front().position;
    for (const Vertex& vertex : vertices) {
        mesh.boundsMin.x = (std::min)(mesh.boundsMin.x, vertex.position.x);
        mesh.boundsMin.y = (std::min)(mesh.boundsMin.y, vertex.position.y);
        mesh.boundsMin.z = (std::min)(mesh.boundsMin.z, vertex.position.z);
        mesh.boundsMax.x = (std::max)(mesh.boundsMax.x, vertex.position.x);
        mesh.boundsMax.y = (std::max)(mesh.boundsMax.y, vertex.position.y);
        mesh.boundsMax.z = (std::max)(mesh.boundsMax.z, vertex.position.z);
    }
    return true;
}


// Surface pipeline variant selection: blend index (0 opaque/cutout,
// 1 fade, 2 transparent premultiplied) x cull index (0 draw Front faces,
// 1 draw Back faces, 2 draw Both). Variant index = blend * 3 + cull.
int SurfaceBlendIndex(const eg::SurfaceType surfaceType)
{
    return surfaceType == eg::SurfaceType::Fade
        ? 1
        : surfaceType == eg::SurfaceType::Transparent ? 2 : 0;
}

int SurfaceCullIndex(const eg::RenderFace renderFace)
{
    return renderFace == eg::RenderFace::Back
        ? 1
        : renderFace == eg::RenderFace::Both ? 2 : 0;
}

int SurfaceVariantIndex(const eg::Material& material)
{
    return SurfaceBlendIndex(material.surfaceType) * 3 +
        SurfaceCullIndex(material.renderFace);
}

bool SurfaceIsTransparent(const eg::SurfaceType surfaceType)
{
    return surfaceType == eg::SurfaceType::Fade ||
        surfaceType == eg::SurfaceType::Transparent;
}

} // namespace

class DiligentRenderer::Impl {
public:
    explicit Impl(const DiligentBackend selectedBackend) : backend(selectedBackend)
    {
        // Bindings are keyed by hash now; reserve so steady play does not
        // rehash while creating them.
        materialBindings.reserve(256);
    }
    DiligentBackend backend;
    NativeWindowHandle window = nullptr;
    std::chrono::steady_clock::time_point nextDeviceCheck{};
    std::chrono::steady_clock::time_point nextRecoveryAttempt{};
    IEngineFactoryD3D11* factoryD3D11 = nullptr;
    IEngineFactoryD3D12* factoryD3D12 = nullptr;
    RefCntAutoPtr<IRenderDevice> device;
    RefCntAutoPtr<IDeviceContext> context;
    RefCntAutoPtr<ISwapChain> swapChain;
    RefCntAutoPtr<IShader> vertexShader;
    RefCntAutoPtr<IShader> pixelShader;
    struct PipelineVariant {
        RefCntAutoPtr<IPipelineState> pipeline;
        RefCntAutoPtr<IShaderResourceBinding> defaultResources;
    };
    // 9 variants: blend (opaque/cutout, fade, transparent) x cull
    // (Front, Back, Both). Index = blend * 3 + cull.
    std::array<PipelineVariant, 9> pipelineVariants;
    RefCntAutoPtr<IBuffer> constants;
    RefCntAutoPtr<IBuffer> materialConstants;
    RefCntAutoPtr<IBuffer> frameConstants;
    RefCntAutoPtr<ISampler> materialSampler;
    RefCntAutoPtr<ITexture> defaultAlbedoTexture;
    RefCntAutoPtr<ITexture> defaultNormalTexture;
    RefCntAutoPtr<ITexture> defaultOrmTexture;
    RefCntAutoPtr<ITexture> defaultEmissiveTexture;
    RefCntAutoPtr<ITexture> defaultWhiteTexture;
    RefCntAutoPtr<ITexture> defaultBlackTexture;
    struct CachedTexture {
        std::string key;
        RefCntAutoPtr<ITexture> texture;
        std::uint32_t references = 1;
    };
    std::unordered_map<std::string, TextureHandle> textureKeys;
    std::unordered_map<TextureHandle, CachedTexture> textures;
    TextureHandle nextTextureHandle = 1;
    struct CachedMesh {
        std::string key;
        MeshData mesh;
        std::vector<eg::SubMesh> subMeshes;
        std::uint32_t references = 1;
    };
    std::unordered_map<std::string, MeshHandle> meshKeys;
    std::unordered_map<MeshHandle, CachedMesh> meshes;
    MeshHandle nextMeshHandle = 1;
    struct MaterialBinding {
        RefCntAutoPtr<IShaderResourceBinding> resources;
        std::array<TextureHandle, 11> textures{};
    };
    std::unordered_map<eg::MaterialBindingKey, MaterialBinding, eg::MaterialBindingKeyHash>
        materialBindings;
    eg::MaterialBindingLru materialBindingLru;
    RefCntAutoPtr<ITexture> viewportColor;
    RefCntAutoPtr<ITextureView> viewportTarget;
    RefCntAutoPtr<ITextureView> viewportShaderView;
    RefCntAutoPtr<ITexture> viewportDepth;
    RefCntAutoPtr<ITextureView> viewportDepthView;
    struct RenderTargetEntry {
        RefCntAutoPtr<ITexture> color;
        RefCntAutoPtr<ITextureView> target;
        RefCntAutoPtr<ITextureView> shaderView;
        RefCntAutoPtr<ITexture> depth;
        RefCntAutoPtr<ITextureView> depthView;
        Uint32 width = 0;
        Uint32 height = 0;
    };
    std::unordered_map<RenderTargetHandle, RenderTargetEntry> renderTargets;
    RenderTargetHandle nextRenderTargetHandle = 1;
    // Light state prepared from the scene for the current frame.
    eg::HemisphereAmbient ambientTerm{};
    std::array<XMFLOAT4, 8> lightDirections{};
    std::array<XMFLOAT4, 8> lightColors{};
    std::uint32_t directionalLightCount = 0;
    std::vector<eg::HemisphereLight> cachedHemisphereLights;
    eg::HemisphereAmbient cachedAmbient{};
    bool hemisphereCacheValid = false;

    void PrepareLights(const eg::Scene& scene)
    {
        // The hemisphere combine is cached and recomputed only when the
        // light list changes; the per-frame upload stays a single buffer.
        if (!hemisphereCacheValid ||
            !(cachedHemisphereLights == scene.HemisphereLights())) {
            cachedHemisphereLights = scene.HemisphereLights();
            cachedAmbient = eg::CombineHemisphereLights(cachedHemisphereLights);
            hemisphereCacheValid = true;
        }
        if (scene.HemisphereLights().empty()) {
            // No hemisphere light in the scene: keep the previous default
            // gradient (sky 0.30/0.36/0.48 over ground 0.10/0.09/0.08).
            ambientTerm = {};
            ambientTerm.termA = {0.20F, 0.225F, 0.28F};
            ambientTerm.columnY = {0.10F, 0.135F, 0.20F};
        } else {
            ambientTerm = cachedAmbient;
        }

        lightDirections.fill({});
        lightColors.fill({});
        lightSlotObjectIds.fill(0);
        lightShadowBias.fill(0.0F);
        directionalLightCount = 0;
        bool anyDirectional = false;
        for (const eg::SceneObject& object : scene.Objects()) {
            if (object.type != eg::ObjectType::DirectionalLight)
                continue;
            anyDirectional = true;
            if (directionalLightCount >=
                static_cast<std::uint32_t>(eg::kMaxDirectionalLights))
                break;
            // The light travels along the object's rotated +Z axis; the
            // shader wants the direction toward the light.
            const eg::Vec3 travel =
                eg::DirectionFromEulerDegrees(object.transform.rotation);
            const eg::DirectionalLight& light = object.directionalLight;
            lightDirections[directionalLightCount] = {
                -travel.x, -travel.y, -travel.z,
                light.enabled ? light.intensity : 0.0F};
            lightColors[directionalLightCount] = {
                light.color.x, light.color.y, light.color.z,
                light.enabled && light.shadowsEnabled ? light.shadowStrength : 0.0F};
            lightSlotObjectIds[directionalLightCount] = object.id;
            lightShadowBias[directionalLightCount] = light.shadowBias;
            ++directionalLightCount;
        }
        if (!anyDirectional) {
            // No directional light in the scene: keep the previous default
            // sun so existing scenes look exactly as before.
            XMFLOAT3 toward{};
            XMStoreFloat3(&toward, XMVector3Normalize(
                                       XMVectorSet(-0.45F, 0.8F, -0.6F, 0.0F)));
            lightDirections[0] = {toward.x, toward.y, toward.z, 1.0F};
            lightColors[0] = {1.0F, 0.96F, 0.90F, 0.0F};
            directionalLightCount = 1;
        }
    }

    // --- Directional shadow maps (one cached depth map per light) ---
    struct ShadowMapEntry {
        RefCntAutoPtr<ITexture> texture;
        RefCntAutoPtr<ITextureView> depthView;
        RefCntAutoPtr<ITextureView> shaderView;
        Uint32 size = 0;
        eg::DirectionalShadowKey key{};
        bool hasKey = false;
    };
    std::unordered_map<std::uint64_t, ShadowMapEntry> shadowMaps;
    std::array<ITextureView*, 8> currentShadowViews{};
    std::array<ITextureView*, 8> previousShadowViews{};
    RefCntAutoPtr<ITexture> dummyShadowTexture;
    RefCntAutoPtr<ITextureView> dummyShadowView;
    RefCntAutoPtr<ISampler> shadowSampler;
    RefCntAutoPtr<IPipelineState> shadowPipeline;
    RefCntAutoPtr<IShaderResourceBinding> shadowResources;
    RefCntAutoPtr<IBuffer> shadowObjectConstants;
    std::array<std::uint64_t, 8> lightSlotObjectIds{};
    std::array<float, 8> lightShadowBias{};
    std::array<float, 8> lightShadowTexelX{};
    std::array<float, 8> lightShadowTexelY{};
    std::array<float, 8> lightShadowMapSizes{};
    std::array<XMFLOAT4X4, 8> lightViewProjections{};
    static constexpr const char* kShadowTextureNames[8] = {
        "ShadowMap0", "ShadowMap1", "ShadowMap2", "ShadowMap3",
        "ShadowMap4", "ShadowMap5", "ShadowMap6", "ShadowMap7"};

    bool BindShadowViews(IShaderResourceBinding* resources)
    {
        if (resources == nullptr)
            return false;
        for (std::size_t index = 0; index < currentShadowViews.size(); ++index) {
            IShaderResourceVariable* variable = resources->GetVariableByName(
                SHADER_TYPE_PIXEL, kShadowTextureNames[index]);
            ITextureView* view = currentShadowViews[index] != nullptr
                ? currentShadowViews[index]
                : dummyShadowView;
            if (variable == nullptr || view == nullptr)
                return false;
            variable->Set(view);
        }
        return true;
    }

    void RefreshShadowViewBindings()
    {
        // Cached per-material bindings keep the shadow views they were
        // created with, so drop them and let draws recreate bindings
        // against the current views; pipeline defaults rebind in place.
        ClearMaterialBindings();
        for (PipelineVariant& variant : pipelineVariants) {
            if (variant.defaultResources != nullptr)
                BindShadowViews(variant.defaultResources);
        }
    }

    bool CreateShadowResources()
    {
        // Dummy 1x1 depth texture bound in slots without a live shadow map
        // (their shadow strength is 0, so the dummy is never sampled).
        TextureDesc dummyDesc;
        dummyDesc.Name = "EG dummy shadow depth";
        dummyDesc.Type = RESOURCE_DIM_TEX_2D;
        dummyDesc.Width = 1;
        dummyDesc.Height = 1;
        dummyDesc.MipLevels = 1;
        dummyDesc.Format = TEX_FORMAT_D32_FLOAT;
        dummyDesc.Usage = USAGE_DEFAULT;
        dummyDesc.BindFlags = BIND_DEPTH_STENCIL | BIND_SHADER_RESOURCE;
        device->CreateTexture(dummyDesc, nullptr, &dummyShadowTexture);
        if (!dummyShadowTexture)
            return false;
        dummyShadowView =
            dummyShadowTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
        if (dummyShadowView == nullptr)
            return false;
        currentShadowViews.fill(dummyShadowView);
        previousShadowViews.fill(dummyShadowView);

        SamplerDesc samplerDesc;
        // SampleCmp requires a comparison filter in every slot: mixing in a
        // plain filter trips the debug layer and silently changes the result.
        samplerDesc.MinFilter = FILTER_TYPE_COMPARISON_LINEAR;
        samplerDesc.MagFilter = FILTER_TYPE_COMPARISON_LINEAR;
        samplerDesc.MipFilter = FILTER_TYPE_COMPARISON_POINT;
        samplerDesc.AddressU = TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressV = TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressW = TEXTURE_ADDRESS_CLAMP;
        // SampleCmp passes (returns 1 = lit) when the receiver depth passed
        // as the compare value is not behind the stored occluder depth.
        samplerDesc.ComparisonFunc = COMPARISON_FUNC_LESS_EQUAL;
        device->CreateSampler(samplerDesc, &shadowSampler);
        if (!shadowSampler)
            return false;
        // Attach the comparison sampler to the depth views as well as the
        // shader variable: SampleCmp must never fall back to a missing or
        // non-comparison sampler slot (which reads back as constant 0).
        dummyShadowView->SetSampler(shadowSampler);

        BufferDesc bufferDesc;
        bufferDesc.Name = "EG shadow object constants";
        bufferDesc.Size = sizeof(XMFLOAT4X4);
        bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
        bufferDesc.Usage = USAGE_DEFAULT;
        device->CreateBuffer(bufferDesc, nullptr, &shadowObjectConstants);
        if (!shadowObjectConstants)
            return false;

        // Depth-only vertex shader: positions through the light-space
        // matrix, no pixel shader, front faces culled (depth from the back
        // faces that remain limits acne on thin geometry).
        const char* shadowVertexSource =
            "struct ShadowVSInput { float3 Position : ATTRIB0; };\n"
            "cbuffer ShadowPerObject : register(b0) { float4x4 WorldViewProjection; };\n"
            "float4 ShadowVSMain(ShadowVSInput input) : SV_POSITION\n"
            "{ return mul(float4(input.Position, 1.0), WorldViewProjection); }\n";
        ShaderCreateInfo shaderInfo;
        shaderInfo.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
        shaderInfo.CompileFlags = SHADER_COMPILE_FLAG_PACK_MATRIX_ROW_MAJOR;
        shaderInfo.Desc = ShaderDesc{"EG shadow depth vertex shader", SHADER_TYPE_VERTEX};
        shaderInfo.EntryPoint = "ShadowVSMain";
        shaderInfo.Source = shadowVertexSource;
        RefCntAutoPtr<IShader> shadowVertexShader;
        device->CreateShader(shaderInfo, &shadowVertexShader);
        if (!shadowVertexShader)
            return false;

        // The shadow pass reuses the full scene vertex buffers, so its input
        // layout must declare the real vertex stride: with the auto stride
        // Diligent tight-packs the single position element to 12 bytes and
        // the GPU reads normals/UVs/tangents as positions, rasterizing
        // garbage triangles into the shadow map (false shadow wedges).
        LayoutElement shadowLayout[] = {
            {"ATTRIB", 0, 0, 3, VT_FLOAT32, False}};
        shadowLayout[0].Stride = static_cast<Uint32>(sizeof(Vertex));
        GraphicsPipelineStateCreateInfo pipelineInfo;
        pipelineInfo.PSODesc.Name = "EG shadow depth pipeline";
        pipelineInfo.GraphicsPipeline.NumRenderTargets = 0;
        pipelineInfo.GraphicsPipeline.DSVFormat = TEX_FORMAT_D32_FLOAT;
        pipelineInfo.GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        pipelineInfo.GraphicsPipeline.RasterizerDesc.CullMode = CULL_MODE_FRONT;
        pipelineInfo.GraphicsPipeline.DepthStencilDesc.DepthWriteEnable = True;
        pipelineInfo.GraphicsPipeline.DepthStencilDesc.DepthFunc = COMPARISON_FUNC_LESS;
        pipelineInfo.GraphicsPipeline.InputLayout.LayoutElements = shadowLayout;
        pipelineInfo.GraphicsPipeline.InputLayout.NumElements = 1;
        pipelineInfo.pVS = shadowVertexShader;
        pipelineInfo.pPS = nullptr;
        device->CreateGraphicsPipelineState(pipelineInfo, &shadowPipeline);
        if (!shadowPipeline)
            return false;
        IShaderResourceVariable* constantsVariable =
            shadowPipeline->GetStaticVariableByName(SHADER_TYPE_VERTEX, "ShadowPerObject");
        if (constantsVariable == nullptr)
            return false;
        constantsVariable->Set(shadowObjectConstants);
        // Static PSO resources are copied into an SRB and only take effect
        // once that SRB is committed; without this the depth pass would run
        // with whatever binding index 0 was last committed for the scene.
        shadowPipeline->CreateShaderResourceBinding(&shadowResources, true);
        if (!shadowResources)
            return false;
        return true;
    }

    bool CreateShadowMapTexture(ShadowMapEntry& entry, const Uint32 size)
    {
        TextureDesc desc;
        desc.Name = "EG directional shadow map";
        desc.Type = RESOURCE_DIM_TEX_2D;
        desc.Width = size;
        desc.Height = size;
        desc.MipLevels = 1;
        desc.Format = TEX_FORMAT_D32_FLOAT;
        desc.Usage = USAGE_DEFAULT;
        desc.BindFlags = BIND_DEPTH_STENCIL | BIND_SHADER_RESOURCE;
        entry.texture.Release();
        entry.depthView.Release();
        entry.shaderView.Release();
        device->CreateTexture(desc, nullptr, &entry.texture);
        if (!entry.texture)
            return false;
        entry.depthView = entry.texture->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
        entry.shaderView = entry.texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
        if (entry.shaderView != nullptr && shadowSampler != nullptr)
            entry.shaderView->SetSampler(shadowSampler);
        entry.size = size;
        entry.hasKey = false;
        return entry.depthView != nullptr && entry.shaderView != nullptr;
    }

    const MeshData* ResolveMesh(const eg::SceneObject& object) const
    {
        switch (object.type) {
        case eg::ObjectType::Cube: return &cube;
        case eg::ObjectType::Capsule: return &capsule;
        case eg::ObjectType::Sphere: return &sphere;
        case eg::ObjectType::Plane: return &plane;
        case eg::ObjectType::Cylinder: return &cylinder;
        case eg::ObjectType::Model: {
            const CachedMesh* cached =
                FindMesh(ModelMeshKey(object.modelPath, object.modelHash));
            if (cached != nullptr && cached->mesh.vertices && cached->mesh.indices)
                return &cached->mesh;
            return &cube;
        }
        case eg::ObjectType::DirectionalLight:
        case eg::ObjectType::Count:
            return nullptr;
        }
        return nullptr;
    }

    bool ObjectWorldBounds(const eg::SceneObject& object, const MeshData& mesh,
                           eg::Vec3& boundsMin, eg::Vec3& boundsMax) const
    {
        const XMMATRIX world = eg::editor::WorldMatrix(object.transform);
        boundsMin = {(std::numeric_limits<float>::max)(),
                     (std::numeric_limits<float>::max)(),
                     (std::numeric_limits<float>::max)()};
        boundsMax = {-(std::numeric_limits<float>::max)(),
                     -(std::numeric_limits<float>::max)(),
                     -(std::numeric_limits<float>::max)()};
        for (int corner = 0; corner < 8; ++corner) {
            const XMVECTOR local = XMVectorSet(
                (corner & 1) != 0 ? mesh.boundsMax.x : mesh.boundsMin.x,
                (corner & 2) != 0 ? mesh.boundsMax.y : mesh.boundsMin.y,
                (corner & 4) != 0 ? mesh.boundsMax.z : mesh.boundsMin.z, 1.0F);
            XMFLOAT3 point{};
            XMStoreFloat3(&point, XMVector3TransformCoord(local, world));
            boundsMin.x = (std::min)(boundsMin.x, point.x);
            boundsMin.y = (std::min)(boundsMin.y, point.y);
            boundsMin.z = (std::min)(boundsMin.z, point.z);
            boundsMax.x = (std::max)(boundsMax.x, point.x);
            boundsMax.y = (std::max)(boundsMax.y, point.y);
            boundsMax.z = (std::max)(boundsMax.z, point.z);
        }
        return std::isfinite(boundsMin.x) && std::isfinite(boundsMin.y) &&
            std::isfinite(boundsMin.z) && std::isfinite(boundsMax.x) &&
            std::isfinite(boundsMax.y) && std::isfinite(boundsMax.z);
    }

    void RenderShadowMap(ShadowMapEntry& entry, const eg::Scene& scene,
                         const XMMATRIX& lightViewProjection)
    {
        if (!shadowPipeline || !shadowResources || !entry.depthView)
            return;
        context->SetPipelineState(shadowPipeline);
        context->CommitShaderResources(shadowResources,
                                       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        context->SetRenderTargets(0, nullptr, entry.depthView,
                                  RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        const Viewport viewport{entry.size, entry.size};
        context->SetViewports(1, &viewport, entry.size, entry.size);
        context->ClearDepthStencil(entry.depthView, CLEAR_DEPTH_FLAG, 1.0F, 0,
                                   RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        const Uint64 offsets[] = {0};
        XMFLOAT4X4 shadowConstants{};
        for (const eg::SceneObject& object : scene.Objects()) {
            if (!object.castShadow ||
                object.type == eg::ObjectType::DirectionalLight)
                continue;
            const MeshData* mesh = ResolveMesh(object);
            if (mesh == nullptr || !mesh->vertices || !mesh->indices ||
                mesh->indexCount == 0)
                continue;
            const XMMATRIX world = eg::editor::WorldMatrix(object.transform);
            XMStoreFloat4x4(&shadowConstants, world * lightViewProjection);
            context->UpdateBuffer(shadowObjectConstants, 0, sizeof(shadowConstants),
                                  &shadowConstants,
                                  RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            IBuffer* vertexBuffer = mesh->vertices;
            context->SetVertexBuffers(0, 1, &vertexBuffer, offsets,
                                      RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                                      SET_VERTEX_BUFFERS_FLAG_RESET);
            context->SetIndexBuffer(mesh->indices, 0,
                                    RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            DrawIndexedAttribs draw;
            draw.NumIndices = mesh->indexCount;
            draw.IndexType = VT_UINT32;
            draw.Flags = DRAW_FLAG_VERIFY_ALL;
            context->DrawIndexed(draw);
            ++drawCalls;
        }
    }

    // Allocation-free comparison of a cached shadow key against the live
    // scene, so the per-frame check allocates nothing: the full key (with
    // its caster copies) is rebuilt only after a map actually re-renders.
    static bool ShadowKeyMatchesScene(const eg::DirectionalShadowKey& key,
                                      const eg::Scene& scene)
    {
        const eg::SceneObject* lightObject = scene.FindObject(key.lightObjectId);
        if (lightObject == nullptr ||
            lightObject->type != eg::ObjectType::DirectionalLight ||
            !lightObject->directionalLight.enabled ||
            !lightObject->directionalLight.shadowsEnabled ||
            !(lightObject->transform.position == key.position) ||
            !(lightObject->transform.rotation == key.rotation) ||
            lightObject->directionalLight.shadowQuality != key.quality)
            return false;
        std::size_t casterIndex = 0;
        for (const eg::SceneObject& object : scene.Objects()) {
            if (!object.castShadow ||
                object.type == eg::ObjectType::DirectionalLight)
                continue;
            if (casterIndex >= key.casters.size())
                return false;
            const eg::ShadowCasterKey& cached = key.casters[casterIndex++];
            if (cached.id != object.id ||
                !(cached.position == object.transform.position) ||
                !(cached.rotation == object.transform.rotation) ||
                !(cached.scale == object.transform.scale) ||
                cached.castShadow != object.castShadow)
                return false;
        }
        return casterIndex == key.casters.size();
    }

    // Ensures every shadow-casting light (first 8 slots) has a live depth
    // map, re-rendering only the maps whose cached key no longer matches
    // the scene. Also computes each slot's light-space matrix and texel
    // sizes for the frame constants. Camera state never feeds the keys,
    // so orbiting a static scene costs no shadow pass at all.
    void EnsureShadowMaps(const eg::Scene& scene)
    {
        for (XMFLOAT4X4& matrix : lightViewProjections)
            XMStoreFloat4x4(&matrix, XMMatrixIdentity());
        lightShadowTexelX.fill(0.0F);
        lightShadowTexelY.fill(0.0F);
        lightShadowMapSizes.fill(0.0F);

        // Slot ids come from PrepareLights (scene order, capped at 8), so
        // slot lookup is a tiny linear scan over that prepared array.

        // Union of caster world bounds: the ortho fit covers every caster
        // by construction, so no per-caster light-volume culling is needed.
        eg::Vec3 boundsMin{(std::numeric_limits<float>::max)(),
                           (std::numeric_limits<float>::max)(),
                           (std::numeric_limits<float>::max)()};
        eg::Vec3 boundsMax{-(std::numeric_limits<float>::max)(),
                           -(std::numeric_limits<float>::max)(),
                           -(std::numeric_limits<float>::max)()};
        bool haveBounds = false;
        for (const eg::SceneObject& object : scene.Objects()) {
            if (!object.castShadow ||
                object.type == eg::ObjectType::DirectionalLight)
                continue;
            const MeshData* mesh = ResolveMesh(object);
            if (mesh == nullptr || !mesh->vertices)
                continue;
            eg::Vec3 objectMin{};
            eg::Vec3 objectMax{};
            if (!ObjectWorldBounds(object, *mesh, objectMin, objectMax))
                continue;
            haveBounds = true;
            boundsMin.x = (std::min)(boundsMin.x, objectMin.x);
            boundsMin.y = (std::min)(boundsMin.y, objectMin.y);
            boundsMin.z = (std::min)(boundsMin.z, objectMin.z);
            boundsMax.x = (std::max)(boundsMax.x, objectMax.x);
            boundsMax.y = (std::max)(boundsMax.y, objectMax.y);
            boundsMax.z = (std::max)(boundsMax.z, objectMax.z);
        }
        if (!haveBounds) {
            boundsMin = {-1.0F, -1.0F, -1.0F};
            boundsMax = {1.0F, 1.0F, 1.0F};
        }

        // Wanted lights: slotted directional objects that cast shadows.
        std::array<std::uint64_t, kMaxDirectionalLights> wanted{};
        std::size_t wantedCount = 0;
        for (std::size_t slot = 0; slot < lightSlotObjectIds.size() &&
                                    wantedCount < wanted.size();
             ++slot) {
            const std::uint64_t lightId = lightSlotObjectIds[slot];
            if (lightId == 0)
                continue;
            const eg::SceneObject* lightObject = scene.FindObject(lightId);
            if (lightObject == nullptr || !lightObject->directionalLight.enabled ||
                !lightObject->directionalLight.shadowsEnabled)
                continue;
            wanted[wantedCount++] = lightId;
        }
        for (auto it = shadowMaps.begin(); it != shadowMaps.end();) {
            bool keep = false;
            for (std::size_t index = 0; index < wantedCount; ++index) {
                if (wanted[index] == it->first)
                    keep = true;
            }
            if (keep)
                ++it;
            else
                it = shadowMaps.erase(it);
        }

        currentShadowViews.fill(dummyShadowView);
        for (std::size_t slot = 0; slot < lightSlotObjectIds.size(); ++slot) {
            const std::uint64_t lightId = lightSlotObjectIds[slot];
            if (lightId == 0)
                continue;
            bool isWanted = false;
            for (std::size_t index = 0; index < wantedCount; ++index) {
                if (wanted[index] == lightId)
                    isWanted = true;
            }
            if (!isWanted)
                continue;
            const eg::SceneObject* lightObject = scene.FindObject(lightId);
            if (lightObject == nullptr)
                continue;
            const eg::Vec3 travel =
                eg::DirectionFromEulerDegrees(lightObject->transform.rotation);
            const Uint32 mapSize =
                eg::ShadowMapSize(lightObject->directionalLight.shadowQuality);
            const eg::ShadowCameraFit fit =
                eg::FitShadowCamera(boundsMin, boundsMax, travel, mapSize);
            const XMVECTOR center =
                XMVectorSet(fit.center.x, fit.center.y, fit.center.z, 1.0F);
            const XMVECTOR travelVector = XMVectorSet(
                fit.travelDirection.x, fit.travelDirection.y, fit.travelDirection.z, 0.0F);
            const XMVECTOR eye =
                XMVectorSubtract(center, XMVectorScale(travelVector, fit.eyeDistance));
            const XMMATRIX view = XMMatrixLookAtLH(
                eye, center, XMVectorSet(fit.up.x, fit.up.y, fit.up.z, 0.0F));
            const XMMATRIX projection = XMMatrixOrthographicLH(
                2.0F * fit.halfWidth, 2.0F * fit.halfHeight, fit.nearZ, fit.farZ);
            const XMMATRIX lightViewProjection = view * projection;
            XMStoreFloat4x4(&lightViewProjections[slot], lightViewProjection);
            lightShadowTexelX[slot] =
                2.0F * fit.halfWidth / static_cast<float>(mapSize);
            lightShadowTexelY[slot] =
                2.0F * fit.halfHeight / static_cast<float>(mapSize);

            ShadowMapEntry& entry = shadowMaps[lightId];
            if (entry.size != mapSize && !CreateShadowMapTexture(entry, mapSize))
                continue;
            const bool cacheValid = entry.hasKey && entry.shaderView != nullptr &&
                ShadowKeyMatchesScene(entry.key, scene);
            if (!cacheValid) {
                RenderShadowMap(entry, scene, lightViewProjection);
                // Rebuild the full key only on an actual re-render (the
                // per-frame path above allocates nothing).
                for (const eg::DirectionalShadowKey& fresh :
                     eg::BuildDirectionalShadowKeys(scene)) {
                    if (fresh.lightObjectId == lightId) {
                        entry.key = fresh;
                        break;
                    }
                }
                entry.hasKey = true;
            }
            currentShadowViews[slot] = entry.shaderView;
            lightShadowMapSizes[slot] = static_cast<float>(mapSize);
        }

        bool viewsChanged = false;
        for (std::size_t index = 0; index < currentShadowViews.size(); ++index) {
            if (currentShadowViews[index] != previousShadowViews[index])
                viewsChanged = true;
        }
        if (viewsChanged) {
            previousShadowViews = currentShadowViews;
            RefreshShadowViewBindings();
        }
    }

    std::unique_ptr<Diligent::ImGuiImplWin32> imgui;
    MeshData cube;
    MeshData capsule;
    MeshData sphere;
    MeshData plane;
    MeshData cylinder;
    Uint32 width = 0;
    Uint32 height = 0;
    Uint32 windowWidth = 0;
    Uint32 windowHeight = 0;
    Uint32 drawCalls = 0;
    std::uint32_t bindingCreations = 0;
    std::uint32_t bindingHits = 0;
    std::uint32_t constantUploadsSkipped = 0;
    std::uint32_t textureDecodes = 0;
    std::uint32_t evictions = 0;
    bool initialized = false;
    const wchar_t* initializationError = L"Renderer initialization did not complete.";
    std::filesystem::path shaderPath;
    std::filesystem::path assetBasePath;
    std::filesystem::file_time_type shaderWriteTime{};
    std::chrono::steady_clock::time_point nextShaderPoll{};

    bool ReadShaderSource(std::string& source) const
    {
        std::ifstream input(shaderPath, std::ios::binary);
        if (!input)
            return false;
        source.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        return !source.empty();
    }

    bool BuildPipeline(std::string_view source, RefCntAutoPtr<IShader>& newVertexShader,
                       RefCntAutoPtr<IShader>& newPixelShader,
                       std::array<PipelineVariant, 9>& newVariants)
    {
        // The exe and scene.hlsl ship as a pair. A stale shader left beside
        // a newer exe keeps old feature gates with no error anywhere, so a
        // mismatched file fails loudly at startup (hot reloads keep the
        // working pipeline instead, through the existing caller path).
        if (source.find("EG_SCENE_SHADER_STAMP_V4") == std::string_view::npos) {
            initializationError =
                L"assets\\shaders\\scene.hlsl does not match this build "
                L"(stale shader file). Re-extract the full artifact folder, "
                L"exe and assets together.";
            return false;
        }
        ShaderCreateInfo shaderInfo;
        const std::string sourceStorage(source);
        shaderInfo.Source = sourceStorage.c_str();
        shaderInfo.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
        shaderInfo.CompileFlags = SHADER_COMPILE_FLAG_PACK_MATRIX_ROW_MAJOR;

        shaderInfo.Desc = ShaderDesc{"EG scene vertex shader", SHADER_TYPE_VERTEX};
        shaderInfo.EntryPoint = "VSMain";
        eg::editor::WriteStartupLog(L"Renderer: compiling the scene vertex shader.");
        device->CreateShader(shaderInfo, &newVertexShader);
        if (!newVertexShader) {
            initializationError = L"Diligent could not compile the scene vertex shader.";
            return false;
        }

        shaderInfo.Desc = ShaderDesc{"EG scene pixel shader", SHADER_TYPE_PIXEL};
        shaderInfo.EntryPoint = "PSMain";
        eg::editor::WriteStartupLog(L"Renderer: compiling the scene pixel shader.");
        device->CreateShader(shaderInfo, &newPixelShader);
        if (!newPixelShader) {
            initializationError = L"Diligent could not compile the scene pixel shader.";
            return false;
        }

        constexpr LayoutElement layout[] = {
            {"ATTRIB", 0, 0, 3, VT_FLOAT32, False},
            {"ATTRIB", 1, 0, 3, VT_FLOAT32, False},
            {"ATTRIB", 2, 0, 2, VT_FLOAT32, False},
            {"ATTRIB", 3, 0, 3, VT_FLOAT32, False},
            {"ATTRIB", 4, 0, 3, VT_FLOAT32, False},
        };
        constexpr ShaderResourceVariableDesc textureVariables[] = {
            {SHADER_TYPE_PIXEL, "AlbedoTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "NormalTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "OrmTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "EmissiveTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "HeightTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "SpecularTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "DetailMaskTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "DetailAlbedoTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "DetailNormalTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ClearCoatMaskTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ClearCoatRoughnessTexture", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ShadowMap0", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ShadowMap1", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ShadowMap2", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ShadowMap3", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ShadowMap4", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ShadowMap5", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ShadowMap6", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_PIXEL, "ShadowMap7", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
        };
        constexpr const char* textureNames[] = {
            "AlbedoTexture", "NormalTexture", "OrmTexture", "EmissiveTexture",
            "HeightTexture", "SpecularTexture", "DetailMaskTexture",
            "DetailAlbedoTexture", "DetailNormalTexture", "ClearCoatMaskTexture",
            "ClearCoatRoughnessTexture"};
        ITextureView* defaultViews[] = {
            defaultAlbedoTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultNormalTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultOrmTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultEmissiveTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultBlackTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultNormalTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)};
        eg::editor::WriteStartupLog(L"Renderer: creating the scene pipeline states.");
        // One pipeline per (blend mode x cull mode) combination so surface
        // modes switch by swapping pipeline state instead of recompiling.
        constexpr CULL_MODE cullModes[] = {CULL_MODE_BACK, CULL_MODE_FRONT, CULL_MODE_NONE};
        for (int blendIndex = 0; blendIndex < 3; ++blendIndex) {
            for (int cullIndex = 0; cullIndex < 3; ++cullIndex) {
                PipelineVariant& variant = newVariants[blendIndex * 3 + cullIndex];
                variant.pipeline.Release();
                variant.defaultResources.Release();
                GraphicsPipelineStateCreateInfo pipelineInfo;
                pipelineInfo.PSODesc.Name = "EG Diligent scene pipeline";
                pipelineInfo.GraphicsPipeline.NumRenderTargets = 1;
                pipelineInfo.GraphicsPipeline.RTVFormats[0] = TEX_FORMAT_RGBA8_UNORM;
                pipelineInfo.GraphicsPipeline.DSVFormat = TEX_FORMAT_D32_FLOAT;
                pipelineInfo.GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
                pipelineInfo.GraphicsPipeline.RasterizerDesc.CullMode = cullModes[cullIndex];
                pipelineInfo.GraphicsPipeline.DepthStencilDesc.DepthWriteEnable =
                    blendIndex == 0;
                RenderTargetBlendDesc& blendDesc =
                    pipelineInfo.GraphicsPipeline.BlendDesc.RenderTargets[0];
                if (blendIndex == 1) {
                    blendDesc.BlendEnable = True;
                    blendDesc.SrcBlend = BLEND_FACTOR_SRC_ALPHA;
                    blendDesc.DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
                    blendDesc.SrcBlendAlpha = BLEND_FACTOR_ONE;
                    blendDesc.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
                } else if (blendIndex == 2) {
                    blendDesc.BlendEnable = True;
                    blendDesc.SrcBlend = BLEND_FACTOR_ONE;
                    blendDesc.DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
                    blendDesc.SrcBlendAlpha = BLEND_FACTOR_ONE;
                    blendDesc.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
                }
                pipelineInfo.GraphicsPipeline.InputLayout.LayoutElements = layout;
                pipelineInfo.GraphicsPipeline.InputLayout.NumElements = 5;
                pipelineInfo.pVS = newVertexShader;
                pipelineInfo.pPS = newPixelShader;
                pipelineInfo.PSODesc.ResourceLayout.DefaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
                pipelineInfo.PSODesc.ResourceLayout.NumVariables =
                    static_cast<Uint32>(std::size(textureVariables));
                pipelineInfo.PSODesc.ResourceLayout.Variables = textureVariables;
                device->CreateGraphicsPipelineState(pipelineInfo, &variant.pipeline);
                if (!variant.pipeline) {
                    initializationError = L"Diligent could not create the scene graphics pipeline.";
                    return false;
                }

                // Bound to both stages: the vertex shader reads the matrices
                // and the pixel shader reads ObjectFlags.x (receiveShadow).
                IShaderResourceVariable* constantsVariable =
                    variant.pipeline->GetStaticVariableByName(SHADER_TYPE_VERTEX, "PerObject");
                IShaderResourceVariable* pixelConstantsVariable =
                    variant.pipeline->GetStaticVariableByName(SHADER_TYPE_PIXEL, "PerObject");
                if (constantsVariable == nullptr || pixelConstantsVariable == nullptr) {
                    initializationError = L"The scene pipeline is missing its PerObject binding.";
                    return false;
                }
                constantsVariable->Set(constants);
                pixelConstantsVariable->Set(constants);
                IShaderResourceVariable* materialConstantsVariable =
                    variant.pipeline->GetStaticVariableByName(SHADER_TYPE_PIXEL, "PerMaterial");
                IShaderResourceVariable* frameConstantsVariable =
                    variant.pipeline->GetStaticVariableByName(SHADER_TYPE_PIXEL, "PerFrame");
                IShaderResourceVariable* samplerVariable =
                    variant.pipeline->GetStaticVariableByName(SHADER_TYPE_PIXEL, "MaterialSampler");
                IShaderResourceVariable* shadowSamplerVariable =
                    variant.pipeline->GetStaticVariableByName(SHADER_TYPE_PIXEL, "ShadowSampler");
                if (materialConstantsVariable == nullptr || frameConstantsVariable == nullptr ||
                    samplerVariable == nullptr) {
                    initializationError = L"The scene pipeline is missing a PBR constant or sampler binding.";
                    return false;
                }
                materialConstantsVariable->Set(materialConstants);
                frameConstantsVariable->Set(frameConstants);
                samplerVariable->Set(materialSampler);
                // Optional: the pixel shader compares shadow depth via Load,
                // so the compiler may strip the comparison sampler entirely.
                if (shadowSamplerVariable != nullptr)
                    shadowSamplerVariable->Set(shadowSampler);
                variant.pipeline->CreateShaderResourceBinding(&variant.defaultResources, true);
                if (!variant.defaultResources) {
                    initializationError = L"Diligent could not bind the PBR scene resources.";
                    return false;
                }
                for (std::size_t index = 0; index < std::size(textureNames); ++index) {
                    IShaderResourceVariable* textureVariable =
                        variant.defaultResources->GetVariableByName(
                            SHADER_TYPE_PIXEL, textureNames[index]);
                    if (textureVariable == nullptr || defaultViews[index] == nullptr) {
                        initializationError = L"The scene pipeline is missing a default PBR texture binding.";
                        return false;
                    }
                    textureVariable->Set(defaultViews[index]);
                }
                if (!BindShadowViews(variant.defaultResources)) {
                    initializationError = L"The scene pipeline is missing a shadow map binding.";
                    return false;
                }
            }
        }
        return true;
    }

    bool CreateDefaultTexture(const char* name, const std::array<Uint8, 4>& pixel,
                              const TEXTURE_FORMAT format, RefCntAutoPtr<ITexture>& texture)
    {
        TextureDesc desc;
        desc.Name = name;
        desc.Type = RESOURCE_DIM_TEX_2D;
        desc.Width = 1;
        desc.Height = 1;
        desc.MipLevels = 1;
        desc.Format = format;
        desc.Usage = USAGE_IMMUTABLE;
        desc.BindFlags = BIND_SHADER_RESOURCE;
        TextureSubResData subresource{};
        subresource.pData = pixel.data();
        subresource.Stride = 4;
        TextureData initialData{};
        initialData.pSubResources = &subresource;
        initialData.NumSubresources = 1;
        device->CreateTexture(desc, &initialData, &texture);
        return texture && texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE) != nullptr;
    }

    TextureHandle UploadTexture(const std::string_view cacheKey, const eg::ImageData& image,
                                const bool srgb)
    {
        if (!initialized || cacheKey.empty()) return InvalidTextureHandle;
        std::string key(cacheKey);
        key += srgb ? "|srgb" : "|linear";
        // Check the cache before doing any work: a hit only bumps the count.
        if (const auto found = textureKeys.find(key); found != textureKeys.end()) {
            ++textures.at(found->second).references;
            return found->second;
        }
        std::vector<eg::ImageMip> mips;
        if (!eg::GenerateMipChain(image, srgb, mips)) return InvalidTextureHandle;

        std::vector<TextureSubResData> subresources(mips.size());
        for (std::size_t index = 0; index < mips.size(); ++index) {
            subresources[index].pData = mips[index].rgba.data();
            subresources[index].Stride = mips[index].width * 4U;
            subresources[index].DepthStride = mips[index].width * mips[index].height * 4U;
        }
        TextureData initialData{};
        initialData.pSubResources = subresources.data();
        initialData.NumSubresources = static_cast<Uint32>(subresources.size());
        TextureDesc desc;
        desc.Name = "EG cached image texture";
        desc.Type = RESOURCE_DIM_TEX_2D;
        desc.Width = image.width;
        desc.Height = image.height;
        desc.MipLevels = static_cast<Uint32>(mips.size());
        desc.Format = srgb ? TEX_FORMAT_RGBA8_UNORM_SRGB : TEX_FORMAT_RGBA8_UNORM;
        desc.Usage = USAGE_IMMUTABLE;
        desc.BindFlags = BIND_SHADER_RESOURCE;
        RefCntAutoPtr<ITexture> texture;
        device->CreateTexture(desc, &initialData, &texture);
        if (!texture || texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE) == nullptr)
            return InvalidTextureHandle;

        const TextureHandle handle = nextTextureHandle++;
        textureKeys.emplace(key, handle);
        textures.emplace(handle, CachedTexture{std::move(key), std::move(texture), 1});
        return handle;
    }

    void ReleaseTexture(const TextureHandle handle)
    {
        const auto found = textures.find(handle);
        if (found == textures.end()) return;
        if (--found->second.references > 0) return;
        textureKeys.erase(found->second.key);
        textures.erase(found);
    }

    NativeTextureViewHandle TextureView(const TextureHandle handle) const
    {
        const auto found = textures.find(handle);
        if (found == textures.end()) return nullptr;
        return found->second.texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    }

    MeshHandle UploadMesh(const std::string_view cacheKey, const eg::ModelData& model)
    {
        if (!initialized || cacheKey.empty() || model.vertices.empty() ||
            model.indices.empty())
            return InvalidMeshHandle;
        std::string key(cacheKey);
        if (const auto found = meshKeys.find(key); found != meshKeys.end()) {
            ++meshes.at(found->second).references;
            return found->second;
        }

        std::vector<Vertex> vertices;
        vertices.reserve(model.vertices.size());
        for (const eg::MeshVertex& vertex : model.vertices) {
            vertices.push_back(Vertex{{vertex.px, vertex.py, vertex.pz},
                                      {vertex.nx, vertex.ny, vertex.nz},
                                      {vertex.u, vertex.v}});
        }
        std::vector<Uint32> indices(model.indices.begin(), model.indices.end());
        CachedMesh entry;
        entry.key = key;
        entry.subMeshes = model.subMeshes;
        if (!CreateMesh(device, vertices, indices, entry.mesh))
            return InvalidMeshHandle;

        const MeshHandle handle = nextMeshHandle++;
        meshKeys.emplace(entry.key, handle);
        meshes.emplace(handle, std::move(entry));
        return handle;
    }

    void ReleaseMesh(const MeshHandle handle)
    {
        const auto found = meshes.find(handle);
        if (found == meshes.end()) return;
        if (--found->second.references > 0) return;
        meshKeys.erase(found->second.key);
        meshes.erase(found);
    }

    bool HasMesh(const std::string_view cacheKey) const
    {
        return meshKeys.contains(std::string(cacheKey));
    }

    const CachedMesh* FindMesh(const std::string_view cacheKey) const
    {
        const auto found = meshKeys.find(std::string(cacheKey));
        if (found == meshKeys.end()) return nullptr;
        const auto mesh = meshes.find(found->second);
        return mesh == meshes.end() ? nullptr : &mesh->second;
    }

    void ClearMeshes()
    {
        meshes.clear();
        meshKeys.clear();
        nextMeshHandle = 1;
    }

    std::filesystem::path ResolveMaterialPath(const eg::Material& material,
                                              const std::string& texturePath) const
    {
        std::filesystem::path path = Utf8Path(texturePath);
        if (path.is_relative() && !material.sourceFile.empty())
            path = Utf8Path(material.sourceFile).parent_path() / path;
        else if (path.is_relative() && !assetBasePath.empty())
            path = assetBasePath / path;
        return path.lexically_normal();
    }

    void ClearMaterialBindings()
    {
        for (const auto& [key, binding] : materialBindings) {
            (void)key;
            for (const TextureHandle handle : binding.textures)
                if (handle != InvalidTextureHandle) ReleaseTexture(handle);
        }
        materialBindings.clear();
        materialBindingLru.Clear();
    }

    IShaderResourceBinding* MaterialResources(const eg::Material& material,
                                              const int variantIndex)
    {
        const PipelineVariant& variant =
            pipelineVariants[static_cast<std::size_t>((std::max)(variantIndex, 0)) % 9];
        if (!variant.pipeline) return nullptr;
        const eg::MaterialBindingKey key =
            eg::ComputeMaterialBindingKey(material, variantIndex);
        if (const auto found = materialBindings.find(key); found != materialBindings.end()) {
            ++bindingHits;
            return found->second.resources;
        }

        MaterialBinding binding;
        variant.pipeline->CreateShaderResourceBinding(&binding.resources, true);
        if (!binding.resources) return variant.defaultResources;
        constexpr const char* variableNames[] = {
            "AlbedoTexture", "NormalTexture", "OrmTexture", "EmissiveTexture",
            "HeightTexture", "SpecularTexture", "DetailMaskTexture",
            "DetailAlbedoTexture", "DetailNormalTexture", "ClearCoatMaskTexture",
            "ClearCoatRoughnessTexture"};
        ITextureView* defaultViews[] = {
            defaultAlbedoTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultNormalTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultOrmTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultEmissiveTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultBlackTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultNormalTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE),
            defaultWhiteTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)};
        const auto loadTexture = [this, &material, &binding](const std::string& texturePath,
                                                             const bool srgb,
                                                             const std::size_t handleIndex) {
            if (texturePath.empty()) return static_cast<ITextureView*>(nullptr);
            const std::filesystem::path path = ResolveMaterialPath(material, texturePath);
            // Cache first: the same resolved path in the same color space is
            // shared, and decoding it again would be pure waste.
            std::string key = PathToUtf8(path);
            key += srgb ? "|srgb" : "|linear";
            if (const auto found = textureKeys.find(key); found != textureKeys.end()) {
                ++textures.at(found->second).references;
                binding.textures[handleIndex] = found->second;
                return static_cast<ITextureView*>(TextureView(found->second));
            }
            eg::ImageData image;
            std::string error;
            if (!eg::LoadImage(path, image, &error)) {
                OutputDebugStringA(("EG Engine: material texture load failed: " +
                                    PathToUtf8(path) + ": " + error + "\n").c_str());
                return static_cast<ITextureView*>(nullptr);
            }
            ++textureDecodes;
            binding.textures[handleIndex] = UploadTexture(PathToUtf8(path), image, srgb);
            return binding.textures[handleIndex] == InvalidTextureHandle
                ? nullptr : static_cast<ITextureView*>(TextureView(binding.textures[handleIndex]));
        };
        ITextureView* views[] = {defaultViews[0], defaultViews[1], defaultViews[2],
                                 defaultViews[3], defaultViews[4], defaultViews[5],
                                 defaultViews[6], defaultViews[7], defaultViews[8],
                                 defaultViews[9], defaultViews[10]};
        if (ITextureView* view = loadTexture(material.albedoMap, true, 0)) views[0] = view;
        if (ITextureView* view = loadTexture(material.normalMap, false, 1)) views[1] = view;
        // Separate channel maps take precedence over the packed ORM map:
        // when any separate map is assigned, channels are packed from them
        // (missing channels use the scalar defaults); ORM is the fallback.
        const bool hasSeparateMaps = !material.roughnessMap.empty() ||
            !material.metallicMap.empty() || !material.aoMap.empty();
        if (hasSeparateMaps) {
            eg::ImageData channelImages[3];
            const std::string* channelPaths[] = {
                &material.aoMap, &material.roughnessMap, &material.metallicMap};
            const eg::ImageData* loaded[3]{};
            std::string packedKey = "orm-pack|";
            for (std::size_t channel = 0; channel < 3; ++channel) {
                packedKey += *channelPaths[channel];
                packedKey.push_back('|');
                if (channelPaths[channel]->empty()) continue;
                const auto path = ResolveMaterialPath(material, *channelPaths[channel]);
                std::string error;
                if (eg::LoadImage(path, channelImages[channel], &error)) {
                    loaded[channel] = &channelImages[channel];
                    packedKey += PathToUtf8(path);
                } else {
                    OutputDebugStringA(("EG Engine: ORM source map load failed: " +
                                        PathToUtf8(path) + ": " + error + "\n").c_str());
                }
            }
            packedKey += std::to_string(std::bit_cast<std::uint32_t>(material.roughness));
            packedKey += std::to_string(std::bit_cast<std::uint32_t>(material.metallic));
            eg::ImageData packed;
            // Missing channels are packed neutrally (1.0) and marked unused
            // in OrmChannels (see applyMaterial), so the scalar is applied
            // once by the shader instead of twice.
            if (eg::PackOrmImage(loaded[0], loaded[1], loaded[2], 1.0F, 1.0F, 1.0F, packed)) {
                binding.textures[2] = UploadTexture(packedKey, packed, false);
                if (binding.textures[2] != InvalidTextureHandle)
                    views[2] = static_cast<ITextureView*>(TextureView(binding.textures[2]));
            }
        } else if (!material.ormMap.empty()) {
            if (ITextureView* view = loadTexture(material.ormMap, false, 2)) views[2] = view;
        }
        if (ITextureView* view = loadTexture(material.emissiveMap, true, 3)) views[3] = view;
        if (ITextureView* view = loadTexture(material.heightMap, false, 4)) views[4] = view;
        if (ITextureView* view = loadTexture(material.specularMap, false, 5)) views[5] = view;
        if (ITextureView* view = loadTexture(material.detailMaskMap, false, 6)) views[6] = view;
        if (ITextureView* view = loadTexture(material.detailAlbedoMap, true, 7)) views[7] = view;
        if (ITextureView* view = loadTexture(material.detailNormalMap, false, 8)) views[8] = view;
        if (ITextureView* view = loadTexture(material.clearCoatMaskMap, false, 9)) views[9] = view;
        if (ITextureView* view = loadTexture(material.clearCoatRoughnessMap, false, 10)) views[10] = view;
        for (std::size_t index = 0; index < std::size(variableNames); ++index) {
            IShaderResourceVariable* variable = binding.resources->GetVariableByName(
                SHADER_TYPE_PIXEL, variableNames[index]);
            if (variable == nullptr || views[index] == nullptr) {
                for (const TextureHandle handle : binding.textures)
                    if (handle != InvalidTextureHandle) ReleaseTexture(handle);
                return variant.defaultResources;
            }
            variable->Set(views[index]);
        }
        if (!BindShadowViews(binding.resources)) {
            for (const TextureHandle handle : binding.textures)
                if (handle != InvalidTextureHandle) ReleaseTexture(handle);
            return variant.defaultResources;
        }
        const auto [iterator, inserted] = materialBindings.emplace(key, std::move(binding));
        (void)inserted;
        ++bindingCreations;
        // Bound the cache: the least recently used binding releases its
        // textures and disappears.
        if (const std::optional<eg::MaterialBindingKey> victim =
                materialBindingLru.Touch(key)) {
            if (const auto found = materialBindings.find(*victim);
                found != materialBindings.end()) {
                for (const TextureHandle handle : found->second.textures)
                    if (handle != InvalidTextureHandle)
                        ReleaseTexture(handle);
                materialBindings.erase(found);
                ++evictions;
            }
        }
        return iterator->second.resources;
    }

    bool CreatePipeline()
    {
        const auto createConstantBuffer = [this](const char* name, const Uint64 size,
                                                 RefCntAutoPtr<IBuffer>& buffer) {
            BufferDesc desc;
            desc.Name = name;
            desc.Size = size;
            desc.BindFlags = BIND_UNIFORM_BUFFER;
            desc.Usage = USAGE_DEFAULT;
            device->CreateBuffer(desc, nullptr, &buffer);
            return static_cast<bool>(buffer);
        };
        eg::editor::WriteStartupLog(L"Renderer: creating PBR constant buffers and default textures.");
        if (!createConstantBuffer("EG per-object constants", sizeof(SceneConstants), constants) ||
            !createConstantBuffer("EG per-material constants", sizeof(MaterialConstants), materialConstants) ||
            !createConstantBuffer("EG per-frame constants", sizeof(FrameConstants), frameConstants)) {
            initializationError = L"Diligent could not create the PBR constant buffers.";
            return false;
        }

        SamplerDesc samplerDesc;
        samplerDesc.MinFilter = FILTER_TYPE_LINEAR;
        samplerDesc.MagFilter = FILTER_TYPE_LINEAR;
        samplerDesc.MipFilter = FILTER_TYPE_LINEAR;
        samplerDesc.AddressU = TEXTURE_ADDRESS_WRAP;
        samplerDesc.AddressV = TEXTURE_ADDRESS_WRAP;
        samplerDesc.AddressW = TEXTURE_ADDRESS_WRAP;
        device->CreateSampler(samplerDesc, &materialSampler);
        if (!materialSampler ||
            !CreateDefaultTexture("EG default albedo", {255, 255, 255, 255},
                                  TEX_FORMAT_RGBA8_UNORM_SRGB, defaultAlbedoTexture) ||
            !CreateDefaultTexture("EG default tangent normal", {128, 128, 255, 255},
                                  TEX_FORMAT_RGBA8_UNORM, defaultNormalTexture) ||
            !CreateDefaultTexture("EG default ORM", {255, 255, 255, 255},
                                  TEX_FORMAT_RGBA8_UNORM, defaultOrmTexture) ||
            !CreateDefaultTexture("EG default emissive", {255, 255, 255, 255},
                                  TEX_FORMAT_RGBA8_UNORM_SRGB, defaultEmissiveTexture) ||
            !CreateDefaultTexture("EG default white", {255, 255, 255, 255},
                                  TEX_FORMAT_RGBA8_UNORM, defaultWhiteTexture) ||
            !CreateDefaultTexture("EG default black", {0, 0, 0, 255},
                                  TEX_FORMAT_RGBA8_UNORM, defaultBlackTexture)) {
            initializationError = L"Diligent could not create default PBR material resources.";
            return false;
        }
        if (!CreateShadowResources()) {
            initializationError = L"Diligent could not create the shadow resources.";
            return false;
        }

        std::wstring executablePath(32768, L'\0');
        const DWORD pathLength = GetModuleFileNameW(nullptr, executablePath.data(),
                                                    static_cast<DWORD>(executablePath.size()));
        if (pathLength == 0 || pathLength >= executablePath.size()) {
            initializationError = L"Windows could not locate the editor executable path.";
            return false;
        }
        executablePath.resize(pathLength);
        shaderPath = std::filesystem::path(executablePath).parent_path() /
            L"assets" / L"shaders" / L"scene.hlsl";
        std::string source;
        eg::editor::WriteStartupLog(L"Renderer: reading assets\\shaders\\scene.hlsl.");
        if (!ReadShaderSource(source)) {
            initializationError = L"The scene shader is missing. Keep assets\\shaders\\scene.hlsl beside EGEngine.exe.";
            return false;
        }
        RefCntAutoPtr<IShader> newVertexShader;
        RefCntAutoPtr<IShader> newPixelShader;
        std::array<PipelineVariant, 9> newVariants;
        if (!BuildPipeline(source, newVertexShader, newPixelShader, newVariants))
            return false;
        vertexShader = std::move(newVertexShader);
        pixelShader = std::move(newPixelShader);
        pipelineVariants = std::move(newVariants);
        std::error_code error;
        shaderWriteTime = std::filesystem::last_write_time(shaderPath, error);
        if (error) shaderWriteTime = {};

        std::vector<Vertex> vertices;
        std::vector<Uint32> indices;
        eg::editor::WriteStartupLog(L"Renderer: uploading primitive meshes.");
        BuildCube(vertices, indices);
        if (!CreateMesh(device, vertices, indices, cube)) {
            initializationError = L"Diligent could not upload the cube mesh.";
            return false;
        }
        vertices.clear();
        indices.clear();
        BuildCapsule(vertices, indices);
        if (!CreateMesh(device, vertices, indices, capsule)) {
            initializationError = L"Diligent could not upload the capsule mesh.";
            return false;
        }
        vertices.clear();
        indices.clear();
        BuildSphere(vertices, indices);
        if (!CreateMesh(device, vertices, indices, sphere)) {
            initializationError = L"Diligent could not upload the sphere mesh.";
            return false;
        }
        vertices.clear();
        indices.clear();
        BuildPlane(vertices, indices);
        if (!CreateMesh(device, vertices, indices, plane)) {
            initializationError = L"Diligent could not upload the plane mesh.";
            return false;
        }
        vertices.clear();
        indices.clear();
        BuildCylinder(vertices, indices);
        if (!CreateMesh(device, vertices, indices, cylinder)) {
            initializationError = L"Diligent could not upload the cylinder mesh.";
            return false;
        }
        return true;
    }

    void ReloadShaderIfChanged()
    {
        const auto now = std::chrono::steady_clock::now();
        if (now < nextShaderPoll) return;
        nextShaderPoll = now + std::chrono::milliseconds(350);
        std::error_code error;
        const auto currentWriteTime = std::filesystem::last_write_time(shaderPath, error);
        if (error || currentWriteTime == shaderWriteTime) return;

        std::string source;
        RefCntAutoPtr<IShader> newVertexShader;
        RefCntAutoPtr<IShader> newPixelShader;
        std::array<PipelineVariant, 9> newVariants;
        if (!ReadShaderSource(source) ||
            !BuildPipeline(source, newVertexShader, newPixelShader, newVariants)) {
            OutputDebugStringW(L"EG Engine: shader reload failed; keeping the active pipeline.\n");
            nextShaderPoll = now + std::chrono::seconds(2);
            return;
        }

        // BuildPipeline creates a fresh SRB and rebinds all default PBR textures and constants.
        // Keep the active shader/pipeline/resources untouched unless the full replacement succeeds.
        context->Flush();
        ClearMaterialBindings();
        vertexShader = std::move(newVertexShader);
        pixelShader = std::move(newPixelShader);
        pipelineVariants = std::move(newVariants);
        shaderWriteTime = currentWriteTime;
        OutputDebugStringW(L"EG Engine: scene shader reloaded successfully.\n");
    }

    bool CreateRenderTargetResources(Uint32 newWidth, Uint32 newHeight,
                                     RenderTargetEntry& entry)
    {
        if (newWidth == 0 || newHeight == 0 || !device) return false;
        RefCntAutoPtr<ITexture> newColor;
        RefCntAutoPtr<ITextureView> newTarget;
        RefCntAutoPtr<ITextureView> newShaderView;
        RefCntAutoPtr<ITexture> newDepth;
        RefCntAutoPtr<ITextureView> newDepthView;

        TextureDesc colorDesc;
        colorDesc.Name = "EG scene viewport color";
        colorDesc.Type = RESOURCE_DIM_TEX_2D;
        colorDesc.Width = newWidth;
        colorDesc.Height = newHeight;
        colorDesc.Format = TEX_FORMAT_RGBA8_UNORM;
        colorDesc.BindFlags = BIND_RENDER_TARGET | BIND_SHADER_RESOURCE;
        device->CreateTexture(colorDesc, nullptr, &newColor);
        if (!newColor) return false;
        newTarget = newColor->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
        newShaderView = newColor->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);

        TextureDesc depthDesc;
        depthDesc.Name = "EG scene viewport depth";
        depthDesc.Type = RESOURCE_DIM_TEX_2D;
        depthDesc.Width = newWidth;
        depthDesc.Height = newHeight;
        depthDesc.Format = TEX_FORMAT_D32_FLOAT;
        depthDesc.BindFlags = BIND_DEPTH_STENCIL;
        device->CreateTexture(depthDesc, nullptr, &newDepth);
        if (!newDepth) return false;
        newDepthView = newDepth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
        if (!newTarget || !newShaderView || !newDepthView) return false;

        entry.color = std::move(newColor);
        entry.target = std::move(newTarget);
        entry.shaderView = std::move(newShaderView);
        entry.depth = std::move(newDepth);
        entry.depthView = std::move(newDepthView);
        entry.width = newWidth;
        entry.height = newHeight;
        return true;
    }

    bool CreateViewportTargets(Uint32 newWidth, Uint32 newHeight)
    {
        RenderTargetEntry entry;
        if (!CreateRenderTargetResources(newWidth, newHeight, entry))
            return false;
        viewportColor = std::move(entry.color);
        viewportTarget = std::move(entry.target);
        viewportShaderView = std::move(entry.shaderView);
        viewportDepth = std::move(entry.depth);
        viewportDepthView = std::move(entry.depthView);
        width = entry.width;
        height = entry.height;
        return true;
    }

    void ResizeMainViewport(Uint32 newWidth, Uint32 newHeight)
    {
        if (!initialized || newWidth == 0 || newHeight == 0 ||
            (newWidth == width && newHeight == height))
            return;
        context->Flush();
        if (!CreateViewportTargets(newWidth, newHeight))
            OutputDebugStringW(
                L"EG Engine: viewport resize failed; retaining the previous targets.\n");
    }

    RenderTargetHandle CreateRenderTarget(Uint32 newWidth, Uint32 newHeight)
    {
        if (!initialized || newWidth == 0 || newHeight == 0)
            return InvalidRenderTargetHandle;
        RenderTargetEntry entry;
        if (!CreateRenderTargetResources(newWidth, newHeight, entry))
            return InvalidRenderTargetHandle;
        const RenderTargetHandle handle = nextRenderTargetHandle++;
        renderTargets.emplace(handle, std::move(entry));
        return handle;
    }

    void ResizeRenderTarget(RenderTargetHandle handle, Uint32 newWidth, Uint32 newHeight)
    {
        if (handle == MainViewportTarget) {
            ResizeMainViewport(newWidth, newHeight);
            return;
        }
        const auto found = renderTargets.find(handle);
        if (found == renderTargets.end() || !initialized || newWidth == 0 ||
            newHeight == 0 ||
            (newWidth == found->second.width && newHeight == found->second.height))
            return;
        context->Flush();
        RenderTargetEntry entry;
        if (CreateRenderTargetResources(newWidth, newHeight, entry))
            found->second = std::move(entry);
    }

    void DestroyRenderTarget(RenderTargetHandle handle)
    {
        if (handle == MainViewportTarget) return;
        // Flush queued GPU work first so the target's textures are not
        // released while still bound/referenced by submitted commands.
        if (initialized && context) context->Flush();
        renderTargets.erase(handle);
    }

    ViewportTextureHandle RenderTargetTexture(RenderTargetHandle handle) const
    {
        if (handle == MainViewportTarget) return viewportShaderView.RawPtr();
        const auto found = renderTargets.find(handle);
        return found == renderTargets.end() ? nullptr : found->second.shaderView.RawPtr();
    }

    bool DeviceRemoved() const
    {
        if (!device) return true;
        if (backend == DiligentBackend::Direct3D12) {
            IRenderDeviceD3D12* nativeDevice = nullptr;
            device->QueryInterface(IID_RenderDeviceD3D12,
                                   reinterpret_cast<IObject**>(&nativeDevice));
            if (nativeDevice == nullptr) return true;
            const HRESULT reason = nativeDevice->GetD3D12Device()->GetDeviceRemovedReason();
            nativeDevice->Release();
            return FAILED(reason);
        }
        IRenderDeviceD3D11* nativeDevice = nullptr;
        device->QueryInterface(IID_RenderDeviceD3D11,
                               reinterpret_cast<IObject**>(&nativeDevice));
        if (nativeDevice == nullptr) return true;
        const HRESULT reason = nativeDevice->GetD3D11Device()->GetDeviceRemovedReason();
        nativeDevice->Release();
        return FAILED(reason);
    }

};

DiligentRenderer::DiligentRenderer(const DiligentBackend backend)
    : m_impl(std::make_unique<Impl>(backend)) {}
DiligentRenderer::~DiligentRenderer() { Shutdown(); }

bool DiligentRenderer::Initialize(NativeWindowHandle window, std::uint32_t width,
                                  std::uint32_t height)
{
    Shutdown();
    m_impl->initializationError = L"Renderer initialization failed before a stage was reported.";
    if (window == nullptr || width == 0 || height == 0)
    {
        m_impl->initializationError = L"The editor window has an invalid size or handle.";
        return false;
    }
    m_impl->window = window;
    // Route the graphics debug layer's messages to the editor console:
    // debug builds then report the invalid call instead of only asserting.
    Diligent::SetDebugMessageCallback(&OnDiligentDebugMessage);

    IDeviceContext* immediateContext = nullptr;
    if (m_impl->backend == DiligentBackend::Direct3D12) {
        eg::editor::WriteStartupLog(L"Renderer: resolving D3D12 device factory.");
        m_impl->factoryD3D12 = GetEngineFactoryD3D12();
        if (m_impl->factoryD3D12 == nullptr) {
            m_impl->initializationError = L"The Diligent Direct3D 12 factory is unavailable.";
            return false;
        }
        EngineD3D12CreateInfo engineInfo;
        eg::editor::WriteStartupLog(L"Renderer: creating D3D12 device and context.");
        m_impl->factoryD3D12->CreateDeviceAndContextsD3D12(engineInfo, &m_impl->device,
                                                            &immediateContext);
    } else {
        eg::editor::WriteStartupLog(L"Renderer: resolving D3D11 device factory.");
        m_impl->factoryD3D11 = GetEngineFactoryD3D11();
        if (m_impl->factoryD3D11 == nullptr) {
            m_impl->initializationError = L"The Diligent Direct3D 11 factory is unavailable.";
            return false;
        }
        EngineD3D11CreateInfo engineInfo;
        engineInfo.GraphicsAPIVersion = {11, 0};
        eg::editor::WriteStartupLog(L"Renderer: creating D3D11 device and context.");
        m_impl->factoryD3D11->CreateDeviceAndContextsD3D11(engineInfo, &m_impl->device,
                                                            &immediateContext);
    }
    eg::editor::WriteStartupLog(L"Renderer: device/context call returned.");
    m_impl->context.Attach(immediateContext);
    if (!m_impl->device || !m_impl->context) {
        m_impl->initializationError = L"Diligent could not create the Direct3D device or immediate context. Update the graphics driver and confirm Direct3D 11 is available.";
        Shutdown();
        return false;
    }

    SwapChainDesc swapChainDesc;
    eg::editor::WriteStartupLog(L"Renderer: creating the swap chain.");
    swapChainDesc.Width = width;
    swapChainDesc.Height = height;
    swapChainDesc.ColorBufferFormat = TEX_FORMAT_RGBA8_UNORM_SRGB;
    swapChainDesc.DepthBufferFormat = TEX_FORMAT_D32_FLOAT;
    Win32NativeWindow nativeWindow{window};
    if (m_impl->backend == DiligentBackend::Direct3D12) {
        m_impl->factoryD3D12->CreateSwapChainD3D12(m_impl->device, m_impl->context,
            swapChainDesc, FullScreenModeDesc{}, nativeWindow, &m_impl->swapChain);
    } else {
        m_impl->factoryD3D11->CreateSwapChainD3D11(m_impl->device, m_impl->context,
            swapChainDesc, FullScreenModeDesc{}, nativeWindow, &m_impl->swapChain);
    }
    if (!m_impl->swapChain) {
        m_impl->initializationError = L"Diligent could not attach a Direct3D swap chain to the editor window.";
        Shutdown();
        return false;
    }
    eg::editor::WriteStartupLog(L"Renderer: swap chain created.");
    LogDeviceDiagnostics(m_impl->device, swapChainDesc.ColorBufferFormat,
                         m_impl->backend);
    if (!m_impl->CreatePipeline()) {
        Shutdown();
        return false;
    }
    eg::editor::WriteStartupLog(L"Renderer: scene pipeline and meshes created.");
    eg::editor::WriteStartupLog(L"Renderer: creating viewport targets.");
    if (!m_impl->CreateViewportTargets(width, height)) {
        m_impl->initializationError = L"Diligent could not create the 3D viewport render targets.";
        Shutdown();
        return false;
    }
    eg::editor::WriteStartupLog(L"Renderer: viewport targets created.");

    try {
        eg::editor::WriteStartupLog(L"Renderer: creating Dear ImGui renderer.");
        m_impl->imgui = Diligent::ImGuiImplWin32::Create(
            Diligent::ImGuiDiligentCreateInfo{m_impl->device, m_impl->swapChain->GetDesc()},
            static_cast<HWND>(window));
    } catch (const std::exception&) {
        m_impl->initializationError = L"Diligent's Dear ImGui renderer initialization threw an exception.";
        Shutdown();
        return false;
    } catch (...) {
        m_impl->initializationError = L"Diligent's Dear ImGui renderer initialization failed unexpectedly.";
        Shutdown();
        return false;
    }
    if (!m_impl->imgui) {
        m_impl->initializationError = L"Diligent could not create the Dear ImGui renderer.";
        Shutdown();
        return false;
    }

    m_impl->windowWidth = width;
    m_impl->windowHeight = height;
    m_impl->nextDeviceCheck = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    m_impl->initialized = true;
    return true;
}

void DiligentRenderer::Resize(std::uint32_t width, std::uint32_t height)
{
    if (!m_impl->initialized || width == 0 || height == 0 ||
        (width == m_impl->windowWidth && height == m_impl->windowHeight))
        return;
    if (!m_impl->context || !m_impl->swapChain) return;
    m_impl->context->SetRenderTargets(0, nullptr, nullptr,
                                      RESOURCE_STATE_TRANSITION_MODE_NONE);
    m_impl->context->Flush();
    m_impl->swapChain->Resize(width, height);
    const SwapChainDesc& desc = m_impl->swapChain->GetDesc();
    m_impl->windowWidth = desc.Width;
    m_impl->windowHeight = desc.Height;
}

void DiligentRenderer::ResizeViewport(std::uint32_t width, std::uint32_t height)
{
    m_impl->ResizeMainViewport(width, height);
}

RenderTargetHandle DiligentRenderer::CreateRenderTarget(std::uint32_t width,
                                                        std::uint32_t height)
{
    return m_impl->CreateRenderTarget(width, height);
}

void DiligentRenderer::ResizeRenderTarget(RenderTargetHandle target, std::uint32_t width,
                                          std::uint32_t height)
{
    m_impl->ResizeRenderTarget(target, width, height);
}

void DiligentRenderer::DestroyRenderTarget(RenderTargetHandle target)
{
    m_impl->DestroyRenderTarget(target);
}

ViewportTextureHandle DiligentRenderer::RenderTargetTexture(
    RenderTargetHandle target) const
{
    return m_impl->RenderTargetTexture(target);
}

void DiligentRenderer::BeginFrame()
{
    const auto now = std::chrono::steady_clock::now();
    if (m_impl->initialized && now >= m_impl->nextDeviceCheck) {
        m_impl->nextDeviceCheck = now + std::chrono::seconds(1);
        if (m_impl->DeviceRemoved()) {
            OutputDebugStringW(L"EG Engine: Diligent device was removed; attempting backend recovery.\n");
            m_impl->initialized = false;
        }
    }
    if (!m_impl->initialized && m_impl->window != nullptr && now >= m_impl->nextRecoveryAttempt) {
        const HWND window = static_cast<HWND>(m_impl->window);
        RECT client{};
        if (GetClientRect(window, &client) && client.right > client.left && client.bottom > client.top) {
            m_impl->nextRecoveryAttempt = now + std::chrono::seconds(2);
            if (Initialize(window, static_cast<std::uint32_t>(client.right - client.left),
                           static_cast<std::uint32_t>(client.bottom - client.top)))
                OutputDebugStringW(L"EG Engine: Diligent device recovery succeeded.\n");
            else
                OutputDebugStringW(L"EG Engine: Diligent device recovery failed; will retry.\n");
        }
    }
    if (m_impl->initialized) {
        m_impl->drawCalls = 0;
        m_impl->bindingCreations = 0;
        m_impl->bindingHits = 0;
        m_impl->constantUploadsSkipped = 0;
        m_impl->textureDecodes = 0;
        m_impl->evictions = 0;
        m_impl->ReloadShaderIfChanged();
    }
}

void DiligentRenderer::RenderScene(const eg::Scene& scene,
                                   const eg::editor::EditorCamera& camera)
{
    RenderScene(scene, camera.ToCameraView(), MainViewportTarget);
}

void DiligentRenderer::RenderScene(const eg::Scene& scene,
                                   const eg::editor::EditorCamera& camera,
                                   RenderTargetHandle targetHandle)
{
    RenderScene(scene, camera.ToCameraView(), targetHandle);
}

void DiligentRenderer::RenderScene(const eg::Scene& scene,
                                   const eg::CameraView& cameraView,
                                   RenderTargetHandle targetHandle)
{
    ITextureView* target = nullptr;
    ITextureView* depthView = nullptr;
    Uint32 targetWidth = 0;
    Uint32 targetHeight = 0;
    if (targetHandle == MainViewportTarget) {
        target = m_impl->viewportTarget;
        depthView = m_impl->viewportDepthView;
        targetWidth = m_impl->width;
        targetHeight = m_impl->height;
    } else if (const auto found = m_impl->renderTargets.find(targetHandle);
               found != m_impl->renderTargets.end()) {
        target = found->second.target;
        depthView = found->second.depthView;
        targetWidth = found->second.width;
        targetHeight = found->second.height;
    }
    if (!m_impl->initialized || target == nullptr || depthView == nullptr ||
        targetWidth == 0 || targetHeight == 0)
        return;

    // One sanitizer for every camera number: the renderer never sees a NaN,
    // a zero forward or an inverted clip range.
    const eg::CameraView camera = eg::SanitizeCameraView(cameraView);

    // Shadow maps render before the scene targets are bound; PrepareLights
    // assigns the directional slots EnsureShadowMaps relies on.
    m_impl->PrepareLights(scene);
    m_impl->EnsureShadowMaps(scene);

    ITextureView* renderTargets[] = {target};
    m_impl->context->SetRenderTargets(1, renderTargets, depthView,
                                     RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const Viewport viewport{targetWidth, targetHeight};
    m_impl->context->SetViewports(1, &viewport, targetWidth, targetHeight);
    const float clearColor[] = {camera.clearColor.x, camera.clearColor.y,
                               camera.clearColor.z, 1.0F};
    m_impl->context->ClearRenderTarget(target, clearColor,
                                       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    m_impl->context->ClearDepthStencil(depthView, CLEAR_DEPTH_FLAG, 1.0F, 0,
                                       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    const eg::Vec3 cameraPosition = camera.position;
    const float aspect =
        static_cast<float>(targetWidth) / static_cast<float>(targetHeight);
    float viewValues[16]{};
    float projectionValues[16]{};
    if (!eg::BuildViewMatrix(camera, viewValues) ||
        !eg::BuildProjectionMatrix(camera, aspect, projectionValues))
        return;
    // DirectXMath layout: row-major storage, row-vector multiplication.
    XMFLOAT4X4 viewMatrix{};
    XMFLOAT4X4 projectionMatrix{};
    std::memcpy(viewMatrix.m, viewValues, sizeof(viewMatrix));
    std::memcpy(projectionMatrix.m, projectionValues, sizeof(projectionMatrix));
    const XMMATRIX view = XMLoadFloat4x4(&viewMatrix);
    const XMMATRIX projection = XMLoadFloat4x4(&projectionMatrix);

    FrameConstants frameConstants{};
    frameConstants.cameraPosition = {cameraPosition.x, cameraPosition.y, cameraPosition.z, 1.0F};
    frameConstants.ambientA = {m_impl->ambientTerm.termA.x, m_impl->ambientTerm.termA.y,
                               m_impl->ambientTerm.termA.z, 1.0F};
    frameConstants.ambientColumnX = {m_impl->ambientTerm.columnX.x,
                                     m_impl->ambientTerm.columnX.y,
                                     m_impl->ambientTerm.columnX.z, 0.0F};
    frameConstants.ambientColumnY = {m_impl->ambientTerm.columnY.x,
                                     m_impl->ambientTerm.columnY.y,
                                     m_impl->ambientTerm.columnY.z, 0.0F};
    frameConstants.ambientColumnZ = {m_impl->ambientTerm.columnZ.x,
                                     m_impl->ambientTerm.columnZ.y,
                                     m_impl->ambientTerm.columnZ.z, 0.0F};
    for (std::size_t index = 0; index < m_impl->lightDirections.size(); ++index) {
        frameConstants.directionalDirection[index] = m_impl->lightDirections[index];
        frameConstants.directionalColor[index] = m_impl->lightColors[index];
        frameConstants.directionalShadow[index] = {m_impl->lightShadowBias[index],
                                                   m_impl->lightShadowTexelX[index],
                                                   m_impl->lightShadowTexelY[index],
                                                   m_impl->lightShadowMapSizes[index]};
        frameConstants.lightViewProjection[index] = m_impl->lightViewProjections[index];
    }
    frameConstants.lightCounts = {static_cast<float>(m_impl->directionalLightCount),
                                  0.0F, 0.0F, 0.0F};
    frameConstants.exposure = {1.0F, 0.0F, 0.0F, 0.0F};
    m_impl->context->UpdateBuffer(m_impl->frameConstants, 0, sizeof(frameConstants), &frameConstants,
                                  RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const Uint64 offsets[] = {0};
    const auto updateObjectConstants = [&](const eg::SceneObject& object) {
        const eg::Transform& transform = object.transform;
        const XMMATRIX world = eg::editor::WorldMatrix(transform);
        SceneConstants objectConstants{};
        // The scene shader is compiled with PACK_MATRIX_ROW_MAJOR and uses row-vector
        // multiplication, so upload the DirectXMath row-major matrices without transposing.
        XMStoreFloat4x4(&objectConstants.worldViewProjection, world * view * projection);
        XMStoreFloat4x4(&objectConstants.world, world);
        const auto safeScale = [](const float value) {
            constexpr float minimumMagnitude = 1.0e-6F;
            if (std::abs(value) >= minimumMagnitude)
                return value;
            return value < 0.0F ? -minimumMagnitude : minimumMagnitude;
        };
        eg::Transform normalTransform{};
        normalTransform.scale = {safeScale(transform.scale.x), safeScale(transform.scale.y),
                                 safeScale(transform.scale.z)};
        normalTransform.rotation = transform.rotation;
        const XMMATRIX normalWorld = eg::editor::WorldMatrix(normalTransform);
        XMStoreFloat4x4(&objectConstants.normal,
                        XMMatrixTranspose(XMMatrixInverse(nullptr, normalWorld)));
        objectConstants.objectFlags = {object.receiveShadow ? 1.0F : 0.0F, 0.0F, 0.0F, 0.0F};
        m_impl->context->UpdateBuffer(m_impl->constants, 0, sizeof(objectConstants), &objectConstants,
                                      RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    };

    // Consecutive draws of the same binding with identical constants skip
    // the constant buffer upload and the redundant resource commit.
    IShaderResourceBinding* lastMaterialResources = nullptr;
    MaterialConstants lastMaterialConstants{};
    bool hasLastMaterial = false;
    const auto applyMaterial = [this, &lastMaterialResources, &lastMaterialConstants,
                                &hasLastMaterial](const eg::Material& material,
                                                  const int variantIndex) {
            MaterialConstants materialConstants{};
            materialConstants.baseColorMetallic = {material.baseColor.x, material.baseColor.y,
                material.baseColor.z, material.metallic};
            materialConstants.emissiveRoughness = {material.emissive.x, material.emissive.y,
                material.emissive.z, material.roughness};
            materialConstants.surfaceOptions = {material.normalScale,
                material.occlusionStrength, material.opacity, material.alphaCutoff};
            materialConstants.uvMain = {material.mainTilingU, material.mainTilingV,
                material.mainOffsetU, material.mainOffsetV};
            materialConstants.uvEmissive = {material.emissiveTilingU, material.emissiveTilingV,
                material.emissiveOffsetU, material.emissiveOffsetV};
            materialConstants.uvDetail = {material.detailTilingU, material.detailTilingV,
                material.detailOffsetU, material.detailOffsetV};
            materialConstants.surfaceModes = {
                static_cast<float>(static_cast<int>(material.surfaceType)),
                static_cast<float>(static_cast<int>(material.workflow)),
                static_cast<float>(static_cast<int>(material.smoothnessSource)),
                material.invertSmoothness ? 1.0F : 0.0F};
            materialConstants.specularOptions = {material.ior,
                material.specularHighlights ? 1.0F : 0.0F,
                material.environmentReflections ? 1.0F : 0.0F, material.heightScale};
            // With separate maps, a missing channel is packed neutrally and
            // marked unused (-1): the shader then takes the scalar directly
            // instead of multiplying it by the packed copy (double scalar).
            const bool separateMaps = !material.roughnessMap.empty() ||
                !material.metallicMap.empty() || !material.aoMap.empty();
            materialConstants.ormChannels = {
                separateMaps && material.aoMap.empty()
                    ? -1.0F : static_cast<float>(material.aoChannel),
                separateMaps && material.roughnessMap.empty()
                    ? -1.0F : static_cast<float>(material.roughnessChannel),
                separateMaps && material.metallicMap.empty()
                    ? -1.0F : static_cast<float>(material.metallicChannel),
                material.triplanar ? 1.0F : 0.0F};
            materialConstants.featureFlags = {
                material.heightMap.empty() ? 0.0F : 1.0F,
                (material.detailMaskMap.empty() && material.detailAlbedoMap.empty() &&
                 material.detailNormalMap.empty())
                    ? 0.0F
                    : 1.0F,
                material.clearCoatMaskMap.empty() ? 0.0F : 1.0F,
                material.triplanarSharpness};
            materialConstants.clearCoat = {material.clearCoat, material.clearCoatSmoothness,
                material.anisotropy, material.anisotropyRotation};
            materialConstants.sheen = {material.sheenColor.x, material.sheenColor.y,
                material.sheenColor.z, material.sheenRoughness};
            materialConstants.specularParams = {material.specularColor.x,
                material.specularColor.y, material.specularColor.z, material.transmission};
            materialConstants.miscParams = {material.detailNormalScale, material.thickness,
                material.emissionIntensity, material.emissionEnabled ? 1.0F : 0.0F};
            IShaderResourceBinding* resources =
                m_impl->MaterialResources(material, variantIndex);
            const bool sameConstants = hasLastMaterial &&
                std::memcmp(&lastMaterialConstants, &materialConstants,
                            sizeof(materialConstants)) == 0;
            if (!sameConstants) {
                m_impl->context->UpdateBuffer(
                    m_impl->materialConstants, 0, sizeof(materialConstants),
                    &materialConstants, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                lastMaterialConstants = materialConstants;
            } else {
                ++m_impl->constantUploadsSkipped;
            }
            if (resources != lastMaterialResources) {
                if (resources != nullptr)
                    m_impl->context->CommitShaderResources(
                        resources, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                lastMaterialResources = resources;
            }
            hasLastMaterial = true;
        };
        const auto drawIndices = [this](const Uint32 firstIndex, const Uint32 indexCount) {
            DrawIndexedAttribs draw;
            draw.NumIndices = indexCount;
            draw.FirstIndexLocation = firstIndex;
            draw.IndexType = VT_UINT32;
            draw.Flags = DRAW_FLAG_VERIFY_ALL;
            m_impl->context->DrawIndexed(draw);
            ++m_impl->drawCalls;
        };
        const auto bindMesh = [this, &offsets](const MeshData& mesh) {
            IBuffer* vertexBuffer = mesh.vertices;
            m_impl->context->SetVertexBuffers(0, 1, &vertexBuffer, offsets,
                                             RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                                             SET_VERTEX_BUFFERS_FLAG_RESET);
            m_impl->context->SetIndexBuffer(mesh.indices, 0,
                                            RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        };

    // Build the draw list first so transparent surfaces render after
    // opaque ones (back-to-front within the transparent pass), each with
    // the pipeline variant its material's surface settings require.
    struct DrawItem {
        const eg::SceneObject* object;
        const eg::Material* material;
        const MeshData* mesh;
        Uint32 firstIndex;
        Uint32 indexCount;
        float depthSquared;
        int variantIndex;
        bool transparent;
    };
    eg::Material placeholder{};
    placeholder.baseColor = {1.0F, 0.0F, 1.0F};
    placeholder.emissive = {0.3F, 0.0F, 0.3F};
    std::vector<DrawItem> items;
    const auto addItem = [&](const eg::SceneObject& object, const eg::Material& material,
                             const MeshData& mesh, const Uint32 firstIndex,
                             const Uint32 indexCount) {
        if (indexCount == 0 || !mesh.vertices || !mesh.indices) return;
        const float dx = object.transform.position.x - cameraPosition.x;
        const float dy = object.transform.position.y - cameraPosition.y;
        const float dz = object.transform.position.z - cameraPosition.z;
        items.push_back({&object, &material, &mesh, firstIndex, indexCount,
                         dx * dx + dy * dy + dz * dz, SurfaceVariantIndex(material),
                         SurfaceIsTransparent(material.surfaceType)});
    };
    for (const eg::SceneObject& object : scene.Objects()) {
        if (object.type == eg::ObjectType::Model) {
            const std::string meshKey =
                ModelMeshKey(object.modelPath, object.modelHash);
            const Impl::CachedMesh* cached = m_impl->FindMesh(meshKey);
            if (cached != nullptr && cached->mesh.vertices && cached->mesh.indices) {
                for (const eg::SubMesh& subMesh : cached->subMeshes) {
                    const eg::Material& slotMaterial =
                        subMesh.materialSlot < object.materialSlots.size()
                            ? object.materialSlots[subMesh.materialSlot]
                            : object.material;
                    addItem(object, slotMaterial, cached->mesh, subMesh.firstIndex,
                            subMesh.indexCount);
                }
            } else if (m_impl->cube.vertices && m_impl->cube.indices) {
                // Missing/unloaded model file: visible placeholder instead of
                // silently dropping the object (scene data stays intact).
                addItem(object, placeholder, m_impl->cube, 0, m_impl->cube.indexCount);
            }
            continue;
        }
        const MeshData* mesh = nullptr;
        switch (object.type) {
        case eg::ObjectType::Cube: mesh = &m_impl->cube; break;
        case eg::ObjectType::Capsule: mesh = &m_impl->capsule; break;
        case eg::ObjectType::Sphere: mesh = &m_impl->sphere; break;
        case eg::ObjectType::Plane: mesh = &m_impl->plane; break;
        case eg::ObjectType::Cylinder: mesh = &m_impl->cylinder; break;
        case eg::ObjectType::Model: break; // handled above
        case eg::ObjectType::DirectionalLight: break; // icon only, no mesh
        case eg::ObjectType::Count: break;
        }
        if (mesh != nullptr)
            addItem(object, object.material, *mesh, 0, mesh->indexCount);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const DrawItem& a, const DrawItem& b) {
                         if (a.transparent != b.transparent) return !a.transparent;
                         if (a.transparent) return a.depthSquared > b.depthSquared;
                         return false;
                     });
    // Sentinel no real object can match (scene ids start at 1; the import
    // preview object keeps the default id 0), so the first drawn object
    // always uploads its per-object constants. Initializing this to 0
    // made id-0 objects (the preview) reuse stale constants from a
    // previous render -- the preview stayed black (zero matrices) when
    // the main scene was empty and ignored its camera/Spin otherwise.
    std::uint64_t lastObjectId = (std::numeric_limits<std::uint64_t>::max)();
    int currentVariant = -1;
    const MeshData* boundMesh = nullptr;
    for (const DrawItem& item : items) {
        if (item.object->id != lastObjectId) {
            updateObjectConstants(*item.object);
            lastObjectId = item.object->id;
            boundMesh = nullptr;
        }
        if (item.variantIndex != currentVariant) {
            if (IPipelineState* pipeline =
                    m_impl->pipelineVariants[static_cast<std::size_t>(item.variantIndex)]
                        .pipeline)
                m_impl->context->SetPipelineState(pipeline);
            currentVariant = item.variantIndex;
        }
        applyMaterial(*item.material, item.variantIndex);
        if (boundMesh != item.mesh) {
            bindMesh(*item.mesh);
            boundMesh = item.mesh;
        }
        drawIndices(item.firstIndex, item.indexCount);
    }
    m_impl->context->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
}

TextureHandle DiligentRenderer::UploadTexture(const std::string_view cacheKey,
                                               const eg::ImageData& image, const bool srgb)
{
    return m_impl->UploadTexture(cacheKey, image, srgb);
}

void DiligentRenderer::ReleaseTexture(const TextureHandle texture)
{
    m_impl->ReleaseTexture(texture);
}

MeshHandle DiligentRenderer::UploadMesh(const std::string_view cacheKey,
                                        const eg::ModelData& model)
{
    return m_impl->UploadMesh(cacheKey, model);
}

void DiligentRenderer::ReleaseMesh(const MeshHandle mesh)
{
    m_impl->ReleaseMesh(mesh);
}

void DiligentRenderer::SetAssetBasePath(const std::filesystem::path& path)
{
    m_impl->assetBasePath = path;
}

void DiligentRenderer::PrewarmMaterial(const eg::Material& material,
                                      const std::uint32_t variantMask)
{
    if (!m_impl->initialized)
        return;
    for (int variant = 0; variant < static_cast<int>(eg::kMaterialVariantCount); ++variant) {
        if ((variantMask & (1U << static_cast<unsigned>(variant))) == 0)
            continue;
        m_impl->MaterialResources(material, variant);
    }
}

void DiligentRenderer::ClearMaterialCache()
{
    if (m_impl)
        m_impl->ClearMaterialBindings();
}

bool DiligentRenderer::HasMesh(const std::string_view cacheKey) const
{
    return m_impl->HasMesh(cacheKey);
}

NativeTextureViewHandle DiligentRenderer::TextureView(const TextureHandle texture) const
{
    return m_impl->TextureView(texture);
}

void DiligentRenderer::BeginUiFrame()
{
    if (!m_impl->initialized || !m_impl->imgui)
        return;
    const SwapChainDesc& desc = m_impl->swapChain->GetDesc();
    m_impl->imgui->NewFrame(desc.Width, desc.Height, desc.PreTransform);
}

bool DiligentRenderer::HandleWindowMessage(NativeWindowHandle window, std::uint32_t message,
                                           std::uintptr_t wParam, std::intptr_t lParam,
                                           std::intptr_t& result)
{
    if (!m_impl->imgui || window == nullptr)
        return false;
    const LRESULT handled = m_impl->imgui->Win32_ProcHandler(
        static_cast<HWND>(window), message, static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam));
    if (handled == 0)
        return false;
    result = static_cast<std::intptr_t>(handled);
    return true;
}

void DiligentRenderer::EndFrame()
{
    if (!m_impl->initialized)
        return;
    ITextureView* backBuffer = m_impl->swapChain->GetCurrentBackBufferRTV();
    if (backBuffer == nullptr)
        return;
    constexpr float clearColor[] = {0.075F, 0.085F, 0.11F, 1.0F};
    ITextureView* renderTargets[] = {backBuffer};
    m_impl->context->SetRenderTargets(1, renderTargets, nullptr,
                                     RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    m_impl->context->ClearRenderTarget(backBuffer, clearColor,
                                       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    if (m_impl->imgui)
        m_impl->imgui->Render(m_impl->context);
    m_impl->swapChain->Present(1);
}

void DiligentRenderer::Shutdown()
{
    if (!m_impl)
        return;
    if (m_impl->context)
        m_impl->context->Flush();
    m_impl->initialized = false;
    m_impl->imgui.reset();
    m_impl->ClearMaterialBindings();
    m_impl->shadowMaps.clear();
    m_impl->currentShadowViews.fill(nullptr);
    m_impl->previousShadowViews.fill(nullptr);
    m_impl->dummyShadowView.Release();
    m_impl->dummyShadowTexture.Release();
    m_impl->shadowSampler.Release();
    m_impl->shadowResources.Release();
    m_impl->shadowPipeline.Release();
    m_impl->shadowObjectConstants.Release();
    m_impl->ClearMeshes();
    m_impl->renderTargets.clear();
    m_impl->nextRenderTargetHandle = 1;
    m_impl->textures.clear();
    m_impl->textureKeys.clear();
    m_impl->viewportDepthView.Release();
    m_impl->viewportDepth.Release();
    m_impl->viewportShaderView.Release();
    m_impl->viewportTarget.Release();
    m_impl->viewportColor.Release();
    m_impl->sphere = {};
    m_impl->capsule = {};
    m_impl->cube = {};
    m_impl->plane = {};
    m_impl->cylinder = {};
    m_impl->constants.Release();
    m_impl->materialConstants.Release();
    m_impl->frameConstants.Release();
    for (auto& variant : m_impl->pipelineVariants) {
        variant.defaultResources.Release();
        variant.pipeline.Release();
    }
    m_impl->pixelShader.Release();
    m_impl->vertexShader.Release();
    m_impl->swapChain.Release();
    m_impl->context.Release();
    m_impl->device.Release();
    m_impl->factoryD3D11 = nullptr;
    m_impl->factoryD3D12 = nullptr;
    m_impl->width = 0;
    m_impl->height = 0;
    m_impl->windowWidth = 0;
    m_impl->windowHeight = 0;
}

ViewportTextureHandle DiligentRenderer::ViewportTexture() const
{
    return m_impl->viewportShaderView.RawPtr();
}

const char* DiligentRenderer::ActiveBackend() const
{
    return DiligentBackendName(m_impl->backend);
}

const wchar_t* DiligentRenderer::InitializationError() const
{
    return m_impl->initializationError;
}

RendererStats DiligentRenderer::Stats() const
{
    RendererStats stats;
    stats.drawCalls = m_impl->drawCalls;
    stats.bindingCreations = m_impl->bindingCreations;
    stats.bindingHits = m_impl->bindingHits;
    stats.constantUploadsSkipped = m_impl->constantUploadsSkipped;
    stats.textureDecodes = m_impl->textureDecodes;
    stats.evictions = m_impl->evictions;
    return stats;
}

std::size_t DiligentRenderer::DrainDebugMessages(RendererDebugMessage* out,
                                                 std::size_t capacity)
{
    if (out == nullptr)
        capacity = 0;
    std::lock_guard<std::mutex> lock(g_debugMessageMutex);
    // Slots overwritten before a drain are gone: skip them instead of
    // handing back stale entries.
    if (g_debugMessageWritten - g_debugMessageRead > kDebugMessageCapacity)
        g_debugMessageRead = g_debugMessageWritten - kDebugMessageCapacity;
    const std::size_t available = g_debugMessageWritten - g_debugMessageRead;
    const std::size_t count = (std::min)(available, capacity);
    for (std::size_t i = 0; i < count; ++i) {
        out[i] = g_debugMessages[(g_debugMessageRead + i) % kDebugMessageCapacity];
    }
    g_debugMessageRead += count;
    return count;
}

} // namespace eg::render
