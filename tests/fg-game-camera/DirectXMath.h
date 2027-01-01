#pragma once
// The few DirectXMath functions the camera code calls, on the host: row vectors, depth 0 at the first plane and 1 at
// the second. The inverse is a stand-in, nothing here reads it.
#include <sl_consts.h>
#include <cmath>

namespace DirectX
{
using XMMATRIX = sl::float4x4;
using XMFLOAT4X4 = sl::float4x4;

inline float projectionNear = 0, projectionFar = 0;

inline XMMATRIX XMMatrixSet(float a, float b, float c, float d, float e, float f, float g, float h, float i, float j,
                            float k, float l, float m, float n, float o, float p)
{
    XMMATRIX result;
    result[0] = { a, b, c, d };
    result[1] = { e, f, g, h };
    result[2] = { i, j, k, l };
    result[3] = { m, n, o, p };
    return result;
}

inline float XMConvertToRadians(float degrees) { return degrees * (3.141592654f / 180.0f); }

inline XMMATRIX XMMatrixIdentity() { return XMMatrixSet(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1); }

inline XMMATRIX XMMatrixPerspectiveFovRH(float fov, float aspect, float nearPlane, float farPlane)
{
    projectionNear = nearPlane;
    projectionFar = farPlane;
    const float height = 1.0f / std::tan(fov * 0.5f), range = farPlane / (nearPlane - farPlane);
    return XMMatrixSet(height / aspect, 0, 0, 0, 0, height, 0, 0, 0, 0, range, -1, 0, 0, range * nearPlane, 0);
}

inline XMMATRIX XMMatrixPerspectiveFovLH(float fov, float aspect, float nearPlane, float farPlane)
{
    const float height = 1.0f / std::tan(fov * 0.5f), range = farPlane / (farPlane - nearPlane);
    return XMMatrixSet(height / aspect, 0, 0, 0, 0, height, 0, 0, 0, 0, range, 1, 0, 0, -range * nearPlane, 0);
}

inline XMMATRIX XMMatrixInverse(void*, XMMATRIX m) { return m; }
inline void XMStoreFloat4x4(XMFLOAT4X4* output, XMMATRIX m) { *output = m; }
inline bool XMScalarNearEqual(float a, float b, float eps) { return std::abs(a - b) < eps; }
} // namespace DirectX
