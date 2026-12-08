#include <eg/editor/SceneViewportRenderer.hpp>

#include <DirectXMath.h>
#include <d3dcompiler.h>
#include <imgui.h>
#include <ImGuizmo.h>

#include <array>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <vector>

namespace eg::editor {
namespace {
using Microsoft::WRL::ComPtr;
using namespace DirectX;

struct Vertex { XMFLOAT3 position; XMFLOAT3 normal; };
// color.w selects lighting (1) or a flat colour (0).
struct Constants { XMFLOAT4X4 worldViewProjection; XMFLOAT4 color; };

constexpr int kGridHalfSize = 20;

bool Compile(const char* source, const char* entry, const char* target, ComPtr<ID3DBlob>& blob)
{
    ComPtr<ID3DBlob> errors;
    return SUCCEEDED(D3DCompile(source, strlen(source), nullptr, nullptr, nullptr, entry, target,
                                D3DCOMPILE_ENABLE_STRICTNESS, 0, &blob, &errors));
}

void AddFace(std::vector<Vertex>& v, std::vector<uint32_t>& i, XMFLOAT3 n,
             XMFLOAT3 a, XMFLOAT3 b, XMFLOAT3 c, XMFLOAT3 d)
{
    const uint32_t base = static_cast<uint32_t>(v.size());
    v.insert(v.end(), {{a,n},{b,n},{c,n},{d,n}});
    i.insert(i.end(), {base,base+1,base+2,base,base+2,base+3});
}

void BuildCube(std::vector<Vertex>& v, std::vector<uint32_t>& i)
{
    AddFace(v,i,{0,0,-1},{-.5F,-.5F,-.5F},{-.5F,.5F,-.5F},{.5F,.5F,-.5F},{.5F,-.5F,-.5F});
    AddFace(v,i,{0,0,1},{-.5F,-.5F,.5F},{.5F,-.5F,.5F},{.5F,.5F,.5F},{-.5F,.5F,.5F});
    AddFace(v,i,{-1,0,0},{-.5F,-.5F,-.5F},{-.5F,-.5F,.5F},{-.5F,.5F,.5F},{-.5F,.5F,-.5F});
    AddFace(v,i,{1,0,0},{.5F,-.5F,-.5F},{.5F,.5F,-.5F},{.5F,.5F,.5F},{.5F,-.5F,.5F});
    AddFace(v,i,{0,1,0},{-.5F,.5F,-.5F},{-.5F,.5F,.5F},{.5F,.5F,.5F},{.5F,.5F,-.5F});
    AddFace(v,i,{0,-1,0},{-.5F,-.5F,-.5F},{.5F,-.5F,-.5F},{.5F,-.5F,.5F},{-.5F,-.5F,.5F});
}

void BuildCapsule(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices)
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
            XMFLOAT3 normal{std::cos(latitude)*std::cos(angle), std::sin(latitude), std::cos(latitude)*std::sin(angle)};
            vertices.push_back({{radius*std::cos(angle), y, radius*std::sin(angle)}, normal});
        }
    }
    for (int r = 0; r < ringCount - 1; ++r) for (int s = 0; s < slices; ++s) {
        const uint32_t a = static_cast<uint32_t>(r*(slices+1)+s), b=a+slices+1;
        indices.insert(indices.end(), {a,b,a+1,a+1,b,b+1});
    }
}

bool MakeMesh(ID3D11Device* device, const std::vector<Vertex>& vertices,
              const std::vector<uint32_t>& indices, SceneViewportRenderer::Mesh& mesh)
{
    D3D11_BUFFER_DESC desc{}; desc.Usage=D3D11_USAGE_IMMUTABLE; desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    desc.ByteWidth=static_cast<UINT>(vertices.size()*sizeof(Vertex));
    D3D11_SUBRESOURCE_DATA data{vertices.data(),0,0};
    if (FAILED(device->CreateBuffer(&desc,&data,&mesh.vertices))) return false;
    desc.BindFlags=D3D11_BIND_INDEX_BUFFER; desc.ByteWidth=static_cast<UINT>(indices.size()*sizeof(uint32_t));
    data.pSysMem=indices.data();
    if (FAILED(device->CreateBuffer(&desc,&data,&mesh.indices))) return false;
    mesh.indexCount=static_cast<UINT>(indices.size()); return true;
}

bool RayBox(DirectX::XMFLOAT3 origin, DirectX::XMFLOAT3 direction,
            DirectX::XMFLOAT3 minimum, DirectX::XMFLOAT3 maximum, float& hit)
{
    float nearT = 0.0F;
    float farT = FLT_MAX;
    const float o[] = {origin.x, origin.y, origin.z};
    const float d[] = {direction.x, direction.y, direction.z};
    const float lo[] = {minimum.x, minimum.y, minimum.z};
    const float hi[] = {maximum.x, maximum.y, maximum.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(d[axis]) < 1.0e-6F) {
            if (o[axis] < lo[axis] || o[axis] > hi[axis]) return false;
            continue;
        }
        float a = (lo[axis] - o[axis]) / d[axis];
        float b = (hi[axis] - o[axis]) / d[axis];
        if (a > b) std::swap(a, b);
        nearT = (std::max)(nearT, a);
        farT = (std::min)(farT, b);
        if (nearT > farT) return false;
    }
    hit = nearT;
    return farT >= 0.0F;
}

bool RaySphere(DirectX::XMFLOAT3 origin, DirectX::XMFLOAT3 direction,
               DirectX::XMFLOAT3 center, float radius, float& hit)
{
    const float x = origin.x - center.x, y = origin.y - center.y, z = origin.z - center.z;
    const float b = x*direction.x + y*direction.y + z*direction.z;
    const float c = x*x + y*y + z*z - radius*radius;
    const float discriminant = b*b - c;
    if (discriminant < 0.0F) return false;
    const float t = -b - std::sqrt(discriminant);
    hit = t >= 0.0F ? t : -b + std::sqrt(discriminant);
    return hit >= 0.0F;
}

bool RayCapsule(DirectX::XMFLOAT3 origin, DirectX::XMFLOAT3 direction, float& hit)
{
    float nearest = FLT_MAX;
    const float a = direction.x*direction.x + direction.z*direction.z;
    if (a > 1.0e-6F) {
        const float b = origin.x*direction.x + origin.z*direction.z;
        const float c = origin.x*origin.x + origin.z*origin.z - 0.25F;
        const float disc = b*b - a*c;
        if (disc >= 0.0F) {
            const float t0 = (-b - std::sqrt(disc))/a;
            const float t1 = (-b + std::sqrt(disc))/a;
            const float y0 = origin.y + t0*direction.y;
            const float y1 = origin.y + t1*direction.y;
            if (t0 >= 0.0F && y0 >= -0.5F && y0 <= 0.5F) nearest=t0;
            else if (t1 >= 0.0F && y1 >= -0.5F && y1 <= 0.5F) nearest=t1;
        }
    }
    float capHit=0.0F;
    if (RaySphere(origin,direction,{0,-0.5F,0},0.5F,capHit)) nearest=(std::min)(nearest,capHit);
    if (RaySphere(origin,direction,{0,0.5F,0},0.5F,capHit)) nearest=(std::min)(nearest,capHit);
    hit=nearest;
    return nearest < FLT_MAX;
}

// Euler angles in degrees, applied X then Y then Z: the same order ImGuizmo uses when
// it decomposes a matrix, so gizmo edits round-trip without jumping.
XMMATRIX RotationMatrix(const Vec3& degrees)
{
    return XMMatrixRotationX(XMConvertToRadians(degrees.x)) *
           XMMatrixRotationY(XMConvertToRadians(degrees.y)) *
           XMMatrixRotationZ(XMConvertToRadians(degrees.z));
}

XMMATRIX WorldMatrix(const Transform& t)
{
    return XMMatrixScaling(t.scale.x, t.scale.y, t.scale.z) * RotationMatrix(t.rotation) *
           XMMatrixTranslation(t.position.x, t.position.y, t.position.z);
}
} // namespace

bool SceneViewportRenderer::Initialize(ID3D11Device* device)
{
    m_device=device;
    static constexpr char shader[] = R"(
cbuffer SceneConstants : register(b0) { float4x4 WorldViewProjection; float4 Color; }
struct VSIn { float3 Position : POSITION; float3 Normal : NORMAL; };
struct VSOut { float4 Position : SV_POSITION; float3 Normal : NORMAL; };
VSOut VSMain(VSIn input) { VSOut o; o.Position=mul(float4(input.Position,1),WorldViewProjection); o.Normal=input.Normal; return o; }
float4 PSMain(VSOut input) : SV_TARGET { float light=saturate(dot(normalize(input.Normal),normalize(float3(-0.45,0.8,-0.6))))*0.65+0.35; return float4(Color.rgb*lerp(1.0,light,Color.a),1); }
)";
    ComPtr<ID3DBlob> vs, ps;
    if (!Compile(shader,"VSMain","vs_4_0",vs)||!Compile(shader,"PSMain","ps_4_0",ps)) return false;
    if (FAILED(device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&m_vertexShader))||
        FAILED(device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&m_pixelShader))) return false;
    const D3D11_INPUT_ELEMENT_DESC layout[]={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},{"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
    if (FAILED(device->CreateInputLayout(layout,2,vs->GetBufferPointer(),vs->GetBufferSize(),&m_inputLayout))) return false;
    D3D11_BUFFER_DESC cb{}; cb.ByteWidth=sizeof(Constants); cb.Usage=D3D11_USAGE_DEFAULT; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&cb,nullptr,&m_constants))) return false;
    D3D11_DEPTH_STENCIL_DESC depth{}; depth.DepthEnable=TRUE; depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL; depth.DepthFunc=D3D11_COMPARISON_LESS;
    if (FAILED(device->CreateDepthStencilState(&depth,&m_depthState))) return false;
    D3D11_RASTERIZER_DESC raster{}; raster.FillMode=D3D11_FILL_SOLID; raster.CullMode=D3D11_CULL_BACK; raster.DepthClipEnable=TRUE;
    if (FAILED(device->CreateRasterizerState(&raster,&m_rasterizerState))) return false;
    D3D11_RASTERIZER_DESC outline=raster; outline.FillMode=D3D11_FILL_WIREFRAME; outline.DepthBias=-100;
    if (FAILED(device->CreateRasterizerState(&outline,&m_outlineState))) return false;

    // Ground grid on y = 0, one line per unit.
    std::vector<Vertex> grid;
    constexpr float extent = static_cast<float>(kGridHalfSize);
    for (int line = -kGridHalfSize; line <= kGridHalfSize; ++line) {
        const float at = static_cast<float>(line);
        grid.push_back({{at, 0, -extent}, {0, 1, 0}}); grid.push_back({{at, 0, extent}, {0, 1, 0}});
        grid.push_back({{-extent, 0, at}, {0, 1, 0}}); grid.push_back({{extent, 0, at}, {0, 1, 0}});
    }
    m_gridVertexCount = static_cast<UINT>(grid.size());
    D3D11_BUFFER_DESC gridDesc{}; gridDesc.Usage=D3D11_USAGE_IMMUTABLE; gridDesc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    gridDesc.ByteWidth=static_cast<UINT>(grid.size()*sizeof(Vertex));
    D3D11_SUBRESOURCE_DATA gridData{grid.data(),0,0};
    if (FAILED(device->CreateBuffer(&gridDesc,&gridData,&m_gridVertices))) return false;

    std::vector<Vertex> vertices; std::vector<uint32_t> indices;
    BuildCube(vertices,indices); if(!MakeMesh(device,vertices,indices,m_cube)) return false;
    vertices.clear(); indices.clear(); BuildCapsule(vertices,indices);
    return MakeMesh(device,vertices,indices,m_capsule);
}

bool SceneViewportRenderer::CreateTarget(int width,int height)
{
    m_color.Reset(); m_colorView.Reset(); m_target.Reset(); m_depth.Reset(); m_depthView.Reset();
    D3D11_TEXTURE2D_DESC color{}; color.Width=width;color.Height=height;color.MipLevels=1;color.ArraySize=1;color.Format=DXGI_FORMAT_R8G8B8A8_UNORM;color.SampleDesc.Count=1;color.Usage=D3D11_USAGE_DEFAULT;color.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    if(FAILED(m_device->CreateTexture2D(&color,nullptr,&m_color))||FAILED(m_device->CreateRenderTargetView(m_color.Get(),nullptr,&m_target))||FAILED(m_device->CreateShaderResourceView(m_color.Get(),nullptr,&m_colorView))) return false;
    color.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;color.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    return SUCCEEDED(m_device->CreateTexture2D(&color,nullptr,&m_depth))&&SUCCEEDED(m_device->CreateDepthStencilView(m_depth.Get(),nullptr,&m_depthView));
}

void SceneViewportRenderer::Render(ID3D11DeviceContext* ctx,const Scene& scene,int width,int height,
                                  const EditorCamera& camera, const std::vector<std::uint64_t>& selected)
{
    width=(std::max)(width,1);height=(std::max)(height,1);
    if(width!=m_width||height!=m_height){if(!CreateTarget(width,height))return;m_width=width;m_height=height;}
    const float clear[]={0.16F,0.175F,0.205F,1};ctx->ClearRenderTargetView(m_target.Get(),clear);ctx->ClearDepthStencilView(m_depthView.Get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
    ctx->OMSetRenderTargets(1,m_target.GetAddressOf(),m_depthView.Get());D3D11_VIEWPORT vp{0,0,static_cast<float>(width),static_cast<float>(height),0,1};ctx->RSSetViewports(1,&vp);
    ctx->OMSetDepthStencilState(m_depthState.Get(),0);ctx->RSSetState(m_rasterizerState.Get());ctx->OMSetBlendState(nullptr,nullptr,0xffffffffU);
    const Vec3 cameraPosition = camera.Position();
    const Vec3 cameraForward = camera.Forward();
    const XMVECTOR eye=XMVectorSet(cameraPosition.x,cameraPosition.y,cameraPosition.z,1);
    const XMVECTOR forward=XMVectorSet(cameraForward.x,cameraForward.y,cameraForward.z,0);
    const XMMATRIX view=XMMatrixLookToLH(eye,forward,XMVectorSet(0,1,0,0));
    const CameraSettings& settings = camera.Settings();
    const float aspect = static_cast<float>(width)/height;
    const XMMATRIX perspective = XMMatrixPerspectiveFovLH(
        XMConvertToRadians(settings.fieldOfViewDegrees), aspect, settings.nearClip, settings.farClip);
    const XMMATRIX orthographic = XMMatrixOrthographicLH(
        settings.orthographicSize * aspect, settings.orthographicSize,
        settings.nearClip, settings.farClip);
    const float projectionBlend = camera.ProjectionBlend();
    const XMMATRIX proj = perspective * (1.0F - projectionBlend) + orthographic * projectionBlend;
    m_orthographic = camera.Projection() == CameraProjection::Orthographic;
    XMStoreFloat4x4(&m_view,view); XMStoreFloat4x4(&m_projection,proj);
    m_cameraPosition={cameraPosition.x,cameraPosition.y,cameraPosition.z};
    ctx->IASetInputLayout(m_inputLayout.Get());ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->VSSetShader(m_vertexShader.Get(),nullptr,0);ctx->PSSetShader(m_pixelShader.Get(),nullptr,0);ctx->VSSetConstantBuffers(0,1,m_constants.GetAddressOf());ctx->PSSetConstantBuffers(0,1,m_constants.GetAddressOf());
    const UINT stride=sizeof(Vertex), offset=0;
    const auto setConstants=[&](const XMMATRIX& world, const XMFLOAT4& color){
        Constants constants{};XMStoreFloat4x4(&constants.worldViewProjection,XMMatrixTranspose(world*view*proj));
        constants.color=color;ctx->UpdateSubresource(m_constants.Get(),0,nullptr,&constants,0,0);
    };

    // Grid: all lines in grey, then the X axis in red and the Z axis in blue.
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    ctx->IASetVertexBuffers(0,1,m_gridVertices.GetAddressOf(),&stride,&offset);
    const UINT axisZ=static_cast<UINT>(kGridHalfSize*4), axisX=axisZ+2;
    setConstants(XMMatrixTranslation(0,0.001F,0),{0.62F,0.22F,0.24F,0});ctx->Draw(2,axisX);
    setConstants(XMMatrixTranslation(0,0.001F,0),{0.22F,0.38F,0.70F,0});ctx->Draw(2,axisZ);
    setConstants(XMMatrixIdentity(),{0.24F,0.26F,0.31F,0});ctx->Draw(m_gridVertexCount,0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for(const auto& obj:scene.Objects()){
        const Mesh& mesh=obj.type==ObjectType::Cube?m_cube:m_capsule;
        ctx->IASetVertexBuffers(0,1,mesh.vertices.GetAddressOf(),&stride,&offset);
        ctx->IASetIndexBuffer(mesh.indices.Get(),DXGI_FORMAT_R32_UINT,0);
        ctx->RSSetState(m_rasterizerState.Get());
        setConstants(WorldMatrix(obj.transform),{0.62F,0.66F,0.72F,1});
        ctx->DrawIndexed(mesh.indexCount,0,0);
        if(std::find(selected.begin(),selected.end(),obj.id)!=selected.end()){
            ctx->RSSetState(m_outlineState.Get());
            setConstants(WorldMatrix(obj.transform),{1.0F,0.58F,0.12F,0});
            ctx->DrawIndexed(mesh.indexCount,0,0);
        }
    }
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
}

std::uint64_t SceneViewportRenderer::Pick(const Scene& scene,float screenX,float screenY,
                                          float viewportX,float viewportY,float width,float height) const
{
    if(width<=0.0F||height<=0.0F) return 0;
    const float ndcX=((screenX-viewportX)/width)*2.0F-1.0F;
    const float ndcY=1.0F-((screenY-viewportY)/height)*2.0F;
    const XMMATRIX view=XMLoadFloat4x4(&m_view);
    const XMMATRIX inverseView=XMMatrixInverse(nullptr,view);
    const XMVECTOR viewDirection=XMVector3Normalize(XMVectorSet(ndcX/m_projection._11,
                                                                 ndcY/m_projection._22,1,0));
    const XMVECTOR viewOrigin = m_orthographic
        ? XMVectorSet(ndcX / m_projection._11, ndcY / m_projection._22, 0.0F, 1.0F)
        : XMVectorZero();
    const XMVECTOR worldOrigin = m_orthographic
        ? XMVector3TransformCoord(viewOrigin, inverseView)
        : XMVectorSet(m_cameraPosition.x,m_cameraPosition.y,m_cameraPosition.z,1);
    const XMVECTOR worldDirection=XMVector3Normalize(XMVector3TransformNormal(viewDirection,inverseView));
    XMFLOAT3 rayOrigin{},rayDirection{}; XMStoreFloat3(&rayOrigin,worldOrigin); XMStoreFloat3(&rayDirection,worldDirection);
    float nearestWorld=FLT_MAX; std::uint64_t selected=0;
    for(const SceneObject& object:scene.Objects()) {
        const auto& t=object.transform;
        if(std::abs(t.scale.x)<1.0e-6F||std::abs(t.scale.y)<1.0e-6F||std::abs(t.scale.z)<1.0e-6F) continue;
        const XMMATRIX world=WorldMatrix(t);
        const XMMATRIX inverseWorld=XMMatrixInverse(nullptr,world);
        XMFLOAT3 localOrigin{},localDirection{};
        XMStoreFloat3(&localOrigin,XMVector3TransformCoord(worldOrigin,inverseWorld));
        XMStoreFloat3(&localDirection,XMVector3Normalize(XMVector3TransformNormal(worldDirection,inverseWorld)));
        float localHit=0.0F;
        const bool hit=object.type==ObjectType::Cube
            ? RayBox(localOrigin,localDirection,{-0.5F,-0.5F,-0.5F},{0.5F,0.5F,0.5F},localHit)
            : RayCapsule(localOrigin,localDirection,localHit);
        if(!hit) continue;
        const XMVECTOR localPoint=XMVectorSet(localOrigin.x+localDirection.x*localHit,
                                               localOrigin.y+localDirection.y*localHit,
                                               localOrigin.z+localDirection.z*localHit,1);
        const XMVECTOR worldPoint=XMVector3TransformCoord(localPoint,world);
        const float worldHit=XMVectorGetX(XMVector3Dot(XMVectorSubtract(worldPoint,worldOrigin),worldDirection));
        if(worldHit>=0.0F&&worldHit<nearestWorld){nearestWorld=worldHit;selected=object.id;}
    }
    return selected;
}

std::vector<std::uint64_t> SceneViewportRenderer::PickRect(const Scene& scene, float x0, float y0,
    float x1, float y1, float viewportX, float viewportY, float width, float height) const
{
    std::vector<std::uint64_t> result;
    if (width <= 0.0F || height <= 0.0F) return result;
    const float left = (std::min)(x0, x1), right = (std::max)(x0, x1);
    const float top = (std::min)(y0, y1), bottom = (std::max)(y0, y1);
    const XMMATRIX viewProjection = XMLoadFloat4x4(&m_view) * XMLoadFloat4x4(&m_projection);
    for (const SceneObject& object : scene.Objects()) {
        // Screen rectangle around the corners of the object's local bounds.
        const float halfHeight = object.type == ObjectType::Cube ? 0.5F : 1.0F;
        const XMMATRIX transform = WorldMatrix(object.transform) * viewProjection;
        float minX = FLT_MAX, minY = FLT_MAX, maxX = -FLT_MAX, maxY = -FLT_MAX;
        for (int corner = 0; corner < 8; ++corner) {
            XMFLOAT4 clip{};
            XMStoreFloat4(&clip, XMVector4Transform(XMVectorSet(
                (corner & 1) ? 0.5F : -0.5F, (corner & 2) ? halfHeight : -halfHeight,
                (corner & 4) ? 0.5F : -0.5F, 1.0F), transform));
            if (clip.w <= 1.0e-5F) continue; // Behind the camera.
            const float x = viewportX + (clip.x / clip.w * 0.5F + 0.5F) * width;
            const float y = viewportY + (0.5F - clip.y / clip.w * 0.5F) * height;
            minX = (std::min)(minX, x); maxX = (std::max)(maxX, x);
            minY = (std::min)(minY, y); maxY = (std::max)(maxY, y);
        }
        if (minX <= right && maxX >= left && minY <= bottom && maxY >= top)
            result.push_back(object.id);
    }
    return result;
}

// Axis indicator in the viewport corner. Clicking an end looks at the pivot from that side.
void SceneViewportRenderer::DrawViewGizmo(EditorCamera& camera, float viewportX, float viewportY,
                                           float viewportWidth, float)
{
    const float unit = ImGui::GetFontSize();
    const float length = unit * 2.0F;
    const float knob = unit * 0.55F;
    const ImVec2 center(viewportX + viewportWidth - length - unit, viewportY + length + unit);
    const Vec3 right = camera.Right(), up = camera.Up(), forward = camera.Forward();
    const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };

    struct End { Vec3 direction; const char* label; ImU32 color; ImVec2 at; float depth; };
    const ImU32 red = IM_COL32(214, 76, 84, 255), green = IM_COL32(112, 178, 66, 255),
                blue = IM_COL32(70, 132, 226, 255);
    std::array<End, 6> ends{{
        {{1, 0, 0}, "X", red, {}, 0}, {{-1, 0, 0}, nullptr, red, {}, 0},
        {{0, 1, 0}, "Y", green, {}, 0}, {{0, -1, 0}, nullptr, green, {}, 0},
        {{0, 0, 1}, "Z", blue, {}, 0}, {{0, 0, -1}, nullptr, blue, {}, 0},
    }};
    for (End& end : ends) {
        end.at = {center.x + dot(end.direction, right) * length, center.y - dot(end.direction, up) * length};
        end.depth = dot(end.direction, forward);
    }
    std::sort(ends.begin(), ends.end(), [](const End& a, const End& b) { return a.depth > b.depth; });

    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float reach = length + knob;
    m_viewGizmoHovered = ImGui::IsWindowHovered() &&
        (mouse.x - center.x) * (mouse.x - center.x) + (mouse.y - center.y) * (mouse.y - center.y) <= reach * reach;

    // The last match is the one drawn on top.
    const End* hovered = nullptr;
    for (const End& end : ends) {
        const float dx = mouse.x - end.at.x, dy = mouse.y - end.at.y;
        if (m_viewGizmoHovered && dx * dx + dy * dy <= knob * knob)
            hovered = &end;
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (const End& end : ends) {
        if (end.label != nullptr) {
            draw->AddLine(center, end.at, end.color, unit * 0.15F);
            draw->AddCircleFilled(end.at, knob, end.color);
            const ImVec2 size = ImGui::CalcTextSize(end.label);
            draw->AddText({end.at.x - size.x * 0.5F, end.at.y - size.y * 0.5F},
                          IM_COL32(15, 17, 20, 255), end.label);
        } else {
            draw->AddCircleFilled(end.at, knob * 0.65F, (end.color & 0x00FFFFFFU) | 0x80000000U);
        }
        if (&end == hovered)
            draw->AddCircle(end.at, knob, IM_COL32_WHITE, 0, 2.0F);
    }

    if (hovered != nullptr && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const Vec3 pivot = camera.Pivot();
        const float distance = camera.OrbitDistance();
        Vec3 look{-hovered->direction.x, -hovered->direction.y, -hovered->direction.z};
        if (look.y != 0.0F)
            look.z = -0.001F; // Keeps the heading defined when looking straight up or down.
        const auto place = [&](const Vec3& direction) {
            camera.SetPose({pivot.x - direction.x * distance, pivot.y - direction.y * distance,
                            pivot.z - direction.z * distance}, direction);
        };
        place(look);
        place(camera.Forward()); // Pitch is clamped, so re-centre on the pivot.
    }
}

void SceneViewportRenderer::ApplySelectionTransform(SceneObject& object, const SceneObject& primary,
                                                       const Transform& primaryBefore,
                                                       const Transform& objectBefore,
                                                       const Vec3 groupPivot)
{
    const Vec3 translationDelta{primary.transform.position.x - primaryBefore.position.x,
                                primary.transform.position.y - primaryBefore.position.y,
                                primary.transform.position.z - primaryBefore.position.z};
    const Vec3 previousOffset{objectBefore.position.x - groupPivot.x,
                              objectBefore.position.y - groupPivot.y,
                              objectBefore.position.z - groupPivot.z};
    const float scaleRatioX = primary.transform.scale.x /
        (std::abs(primaryBefore.scale.x) < 1.0e-5F ? 1.0F : primaryBefore.scale.x);
    const float scaleRatioY = primary.transform.scale.y /
        (std::abs(primaryBefore.scale.y) < 1.0e-5F ? 1.0F : primaryBefore.scale.y);
    const float scaleRatioZ = primary.transform.scale.z /
        (std::abs(primaryBefore.scale.z) < 1.0e-5F ? 1.0F : primaryBefore.scale.z);
    // World-space rotation that takes the primary object from its old to its new orientation.
    const bool rotated = !(primary.transform.rotation == primaryBefore.rotation);
    const XMMATRIX rotationDelta = rotated
        ? XMMatrixTranspose(RotationMatrix(primaryBefore.rotation)) * RotationMatrix(primary.transform.rotation)
        : XMMatrixIdentity();
    XMVECTOR offset = XMVectorSet(previousOffset.x * scaleRatioX,
                                  previousOffset.y * scaleRatioY,
                                  previousOffset.z * scaleRatioZ, 0.0F);
    offset = XMVector3TransformNormal(offset, rotationDelta);
    XMFLOAT3 rotatedOffset{};
    XMStoreFloat3(&rotatedOffset, offset);
    object.transform.position = {groupPivot.x + translationDelta.x + rotatedOffset.x,
                                 groupPivot.y + translationDelta.y + rotatedOffset.y,
                                 groupPivot.z + translationDelta.z + rotatedOffset.z};
    object.transform.rotation = objectBefore.rotation;
    if (rotated) {
        XMFLOAT4X4 combined{};
        XMStoreFloat4x4(&combined, RotationMatrix(objectBefore.rotation) * rotationDelta);
        float translation[3]{}, rotation[3]{}, scale[3]{};
        ImGuizmo::DecomposeMatrixToComponents(&combined._11, translation, rotation, scale);
        object.transform.rotation = {rotation[0], rotation[1], rotation[2]};
    }
    object.transform.scale = {objectBefore.scale.x * scaleRatioX,
                              objectBefore.scale.y * scaleRatioY,
                              objectBefore.scale.z * scaleRatioZ};
}

bool SceneViewportRenderer::Manipulate(SceneObject& object,float viewportX,float viewportY,
                                       float width,float height,int operation,bool localSpace,
                                       bool snapEnabled,float moveSnap,float rotateSnap,float scaleSnap)
{
    if(width<=0.0F||height<=0.0F) return false;
    XMFLOAT4X4 objectMatrix{}; XMStoreFloat4x4(&objectMatrix,WorldMatrix(object.transform));
    ImGuizmo::SetOrthographic(m_orthographic);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(viewportX,viewportY,width,height);
    const float snapValues[] = {moveSnap, moveSnap, moveSnap};
    const float rotateSnapValues[] = {rotateSnap, rotateSnap, rotateSnap};
    const float scaleSnapValues[] = {scaleSnap, scaleSnap, scaleSnap};
    const float* snap = operation == ImGuizmo::ROTATE ? rotateSnapValues
        : operation == ImGuizmo::SCALE ? scaleSnapValues : snapValues;
    const bool changed=ImGuizmo::Manipulate(&m_view._11,&m_projection._11,
        static_cast<ImGuizmo::OPERATION>(operation),
        localSpace ? ImGuizmo::LOCAL : ImGuizmo::WORLD, &objectMatrix._11,
        nullptr, snapEnabled ? snap : nullptr);
    if(changed) {
        float translation[3]{},rotation[3]{},scale[3]{};
        ImGuizmo::DecomposeMatrixToComponents(&objectMatrix._11,translation,rotation,scale);
        object.transform.position={translation[0],translation[1],translation[2]};
        object.transform.rotation={rotation[0],rotation[1],rotation[2]};
        object.transform.scale={scale[0],scale[1],scale[2]};
    }
    return changed;
}
} // namespace eg::editor
