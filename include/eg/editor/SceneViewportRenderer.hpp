#pragma once

#include <eg/engine/Scene.hpp>

#include <d3d11.h>
#include <wrl/client.h>

namespace eg::editor {

class SceneViewportRenderer {
public:
    struct Mesh {
        Microsoft::WRL::ComPtr<ID3D11Buffer> vertices;
        Microsoft::WRL::ComPtr<ID3D11Buffer> indices;
        UINT indexCount = 0;
    };
    bool Initialize(ID3D11Device* device);
    void Render(ID3D11DeviceContext* context, const Scene& scene, int width, int height,
                float yaw, float pitch, float distance);
    ID3D11ShaderResourceView* Texture() const { return m_colorView.Get(); }

private:
    bool CreateTarget(int width, int height);
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vertexShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_pixelShader;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> m_inputLayout;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_constants;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthState;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_color;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_colorView;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_target;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_depth;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_depthView;
    Mesh m_cube;
    Mesh m_capsule;
    int m_width = 0;
    int m_height = 0;
};

} // namespace eg::editor
