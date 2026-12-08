#pragma once

#include <eg/engine/Scene.hpp>
#include <eg/editor/EditorCamera.hpp>

#include <DirectXMath.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <vector>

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
                const EditorCamera& camera, const std::vector<std::uint64_t>& selected = {});
    std::uint64_t Pick(const Scene& scene, float screenX, float screenY,
                       float viewportX, float viewportY, float width, float height) const;
    // Objects whose screen bounds touch the rectangle between two screen points.
    std::vector<std::uint64_t> PickRect(const Scene& scene, float x0, float y0, float x1, float y1,
                                        float viewportX, float viewportY,
                                        float width, float height) const;
    void DrawViewGizmo(EditorCamera& camera, float viewportX, float viewportY,
                       float viewportWidth, float viewportHeight);
    void ApplySelectionTransform(SceneObject& object, const SceneObject& primary,
                                 const Transform& primaryBefore, const Transform& objectBefore,
                                 Vec3 groupPivot);
    bool Manipulate(SceneObject& object, float viewportX, float viewportY,
                    float width, float height, int operation, bool localSpace,
                    bool snapEnabled, float moveSnap, float rotateSnap, float scaleSnap);
    bool IsViewGizmoHovered() const { return m_viewGizmoHovered; }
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
    DirectX::XMFLOAT4X4 m_view{};
    DirectX::XMFLOAT4X4 m_projection{};
    DirectX::XMFLOAT3 m_cameraPosition{};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_color;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_colorView;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_target;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_depth;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_depthView;
    Mesh m_cube;
    Mesh m_capsule;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_gridVertices;
    UINT m_gridVertexCount = 0;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_outlineState;
    int m_width = 0;
    int m_height = 0;
    bool m_orthographic = false;
    bool m_viewGizmoHovered = false;
};

} // namespace eg::editor
