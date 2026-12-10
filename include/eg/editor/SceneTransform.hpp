#pragma once

#include <eg/engine/Scene.hpp>

#include <DirectXMath.h>

namespace eg::editor {

// The editor and renderer share this row-vector transform convention:
// scale, then DirectX roll/pitch/yaw rotation in degrees, then translation.
inline DirectX::XMMATRIX WorldMatrix(const Transform& transform)
{
    using namespace DirectX;
    return XMMatrixScaling(transform.scale.x, transform.scale.y, transform.scale.z) *
        XMMatrixRotationRollPitchYaw(XMConvertToRadians(transform.rotation.x),
                                     XMConvertToRadians(transform.rotation.y),
                                     XMConvertToRadians(transform.rotation.z)) *
        XMMatrixTranslation(transform.position.x, transform.position.y, transform.position.z);
}

} // namespace eg::editor
