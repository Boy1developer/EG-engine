#include <eg/editor/SceneViewportRenderer.hpp>

#include <DirectXMath.h>
#include <d3dcompiler.h>

#include <array>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace eg::editor {
namespace {
using Microsoft::WRL::ComPtr;
using namespace DirectX;

struct Vertex { XMFLOAT3 position; XMFLOAT3 normal; };
struct Constants { XMFLOAT4X4 worldViewProjection; };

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
} // namespace

bool SceneViewportRenderer::Initialize(ID3D11Device* device)
{
    m_device=device;
    static constexpr char shader[] = R"(
cbuffer SceneConstants : register(b0) { float4x4 WorldViewProjection; }
struct VSIn { float3 Position : POSITION; float3 Normal : NORMAL; };
struct VSOut { float4 Position : SV_POSITION; float3 Normal : NORMAL; };
VSOut VSMain(VSIn input) { VSOut o; o.Position=mul(float4(input.Position,1),WorldViewProjection); o.Normal=input.Normal; return o; }
float4 PSMain(VSOut input) : SV_TARGET { float light=saturate(dot(normalize(input.Normal),normalize(float3(-0.45,0.8,-0.6))))*0.65+0.35; return float4(float3(0.28,0.62,0.92)*light,1); }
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

void SceneViewportRenderer::Render(ID3D11DeviceContext* ctx,const Scene& scene,int width,int height,float yaw,float pitch,float distance)
{
    width=(std::max)(width,1);height=(std::max)(height,1);
    if(width!=m_width||height!=m_height){if(!CreateTarget(width,height))return;m_width=width;m_height=height;}
    const float clear[]={0.075F,0.09F,0.12F,1};ctx->ClearRenderTargetView(m_target.Get(),clear);ctx->ClearDepthStencilView(m_depthView.Get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
    ctx->OMSetRenderTargets(1,m_target.GetAddressOf(),m_depthView.Get());D3D11_VIEWPORT vp{0,0,static_cast<float>(width),static_cast<float>(height),0,1};ctx->RSSetViewports(1,&vp);
    ctx->OMSetDepthStencilState(m_depthState.Get(),0);ctx->RSSetState(m_rasterizerState.Get());ctx->OMSetBlendState(nullptr,nullptr,0xffffffffU);
    const XMVECTOR eye=XMVectorSet(distance*std::cos(pitch)*std::sin(yaw),distance*std::sin(pitch),distance*std::cos(pitch)*std::cos(yaw),1);
    const XMMATRIX view=XMMatrixLookAtLH(eye,XMVectorZero(),XMVectorSet(0,1,0,0));
    const XMMATRIX proj=XMMatrixPerspectiveFovLH(XM_PIDIV4,static_cast<float>(width)/height,0.05F,500.0F);
    ctx->IASetInputLayout(m_inputLayout.Get());ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->VSSetShader(m_vertexShader.Get(),nullptr,0);ctx->PSSetShader(m_pixelShader.Get(),nullptr,0);ctx->VSSetConstantBuffers(0,1,m_constants.GetAddressOf());
    for(const auto& obj:scene.Objects()){
        const XMMATRIX world=XMMatrixScaling(obj.transform.scale.x,obj.transform.scale.y,obj.transform.scale.z)*XMMatrixRotationRollPitchYaw(XMConvertToRadians(obj.transform.rotation.x),XMConvertToRadians(obj.transform.rotation.y),XMConvertToRadians(obj.transform.rotation.z))*XMMatrixTranslation(obj.transform.position.x,obj.transform.position.y,obj.transform.position.z);
        Constants constants{};XMStoreFloat4x4(&constants.worldViewProjection,XMMatrixTranspose(world*view*proj));ctx->UpdateSubresource(m_constants.Get(),0,nullptr,&constants,0,0);
        const Mesh& mesh=obj.type==ObjectType::Cube?m_cube:m_capsule;const UINT stride=sizeof(Vertex),offset=0;ctx->IASetVertexBuffers(0,1,mesh.vertices.GetAddressOf(),&stride,&offset);ctx->IASetIndexBuffer(mesh.indices.Get(),DXGI_FORMAT_R32_UINT,0);ctx->DrawIndexed(mesh.indexCount,0,0);
    }
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
}
} // namespace eg::editor
