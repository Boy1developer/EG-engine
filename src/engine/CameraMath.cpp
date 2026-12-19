#include <eg/engine/CameraMath.hpp>

#include <eg/engine/Light.hpp>
#include <eg/engine/MathKernel.hpp>

#include <algorithm>
#include <cmath>

namespace eg {
namespace {

constexpr Vec3 kDefaultPosition{0.0F, 1.5F, -6.0F};
constexpr Vec3 kDefaultForward{0.0F, 0.0F, 1.0F};
constexpr Vec3 kDefaultUp{0.0F, 1.0F, 0.0F};
constexpr Vec3 kDefaultClearColor{0.075F, 0.09F, 0.12F};
constexpr float kDefaultFovDegrees = 60.0F;
constexpr float kDefaultNearClip = 0.1F;
constexpr float kDefaultFarClip = 500.0F;
constexpr float kDefaultOrthoSize = 5.0F;

float Clamp(const float value, const float low, const float high)
{
    return (std::max)(low, (std::min)(high, value));
}

bool IsFinite(const Vec3& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

Vec3 Add(const Vec3& a, const Vec3& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 Subtract(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 Scale(const Vec3& value, const float scale)
{
    return {value.x * scale, value.y * scale, value.z * scale};
}

float Dot(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

float LengthSquared(const Vec3& value)
{
    return Dot(value, value);
}

float Length(const Vec3& value)
{
    return std::sqrt(LengthSquared(value));
}

Vec3 Lerp(const Vec3& from, const Vec3& to, const float t)
{
    return {from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t,
            from.z + (to.z - from.z) * t};
}

float FiniteOr(const float value, const float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

Vec3 ClampedColor(const Vec3& color, const Vec3& fallback)
{
    return {Clamp(FiniteOr(color.x, fallback.x), 0.0F, 1.0F),
            Clamp(FiniteOr(color.y, fallback.y), 0.0F, 1.0F),
            Clamp(FiniteOr(color.z, fallback.z), 0.0F, 1.0F)};
}

float ClampedFinite(const float value, const float fallback, const float low,
                    const float high)
{
    return Clamp(FiniteOr(value, fallback), low, high);
}

// General 4x4 inverse (adjugate over the determinant). Every quotient goes
// through DivStrict and a non-finite result fails the call.
bool Invert4x4(const float* m, float* inv)
{
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] +
        m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] -
        m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] +
        m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] -
        m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] -
        m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] +
        m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] -
        m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] +
        m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] +
        m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] -
        m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] +
        m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] -
        m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] -
        m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] +
        m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] -
        m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] +
        m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    const float determinant =
        m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (!IsValid(determinant) || !(std::abs(determinant) >= kDivisionEpsilon))
        return false;
    for (int index = 0; index < 16; ++index) {
        inv[index] = DivStrict(inv[index], determinant);
        if (!IsValid(inv[index]))
            return false;
    }
    return true;
}

// Homogeneous unprojection: out = (x, y, z, 1) * inverse, then the w divide.
bool Unproject(const float* inverse, const float x, const float y, const float z,
               Vec3& out)
{
    const float hx = inverse[0] * x + inverse[4] * y + inverse[8] * z + inverse[12];
    const float hy = inverse[1] * x + inverse[5] * y + inverse[9] * z + inverse[13];
    const float hz = inverse[2] * x + inverse[6] * y + inverse[10] * z + inverse[14];
    const float hw = inverse[3] * x + inverse[7] * y + inverse[11] * z + inverse[15];
    if (!IsValid(hw) || !(std::abs(hw) >= kDivisionEpsilon))
        return false;
    out = {DivStrict(hx, hw), DivStrict(hy, hw), DivStrict(hz, hw)};
    return IsFinite(out);
}

} // namespace

CameraView SanitizeCameraView(CameraView view)
{
    view.position = IsFinite(view.position) ? view.position : kDefaultPosition;

    const Vec3 forward =
        NormalizeOr(IsFinite(view.forward) ? view.forward : kDefaultForward, kDefaultForward);
    Vec3 up = IsFinite(view.up) ? view.up : kDefaultUp;
    // The view basis must stay orthonormal: drop the forward component of up
    // and fall back to a different world axis when up was parallel to it.
    const float alongForward = Dot(up, forward);
    up = Subtract(up, Scale(forward, alongForward));
    if (!(LengthSquared(up) > 1.0e-8F)) {
        const Vec3 fallback = std::abs(forward.y) < 0.9F ? kDefaultUp : Vec3{0.0F, 0.0F, 1.0F};
        const float alongFallback = Dot(fallback, forward);
        up = Subtract(fallback, Scale(forward, alongFallback));
    }
    view.forward = forward;
    view.up = NormalizeOr(up, kDefaultUp);

    view.fovDegrees = ClampedFinite(view.fovDegrees, kDefaultFovDegrees,
                                   kMinCameraFovDegrees, kMaxCameraFovDegrees);
    view.nearClip = ClampedFinite(view.nearClip, kDefaultNearClip, kMinCameraClip,
                                 kMaxCameraClip * 0.5F);
    // The far clip must stay strictly beyond the near clip with a gap that is
    // representable at the near plane's magnitude (near + 1e-3 collapses back
    // to near once near is large, which would zero the depth range).
    const float minimumFar =
        view.nearClip + (std::max)(kMinCameraClip, view.nearClip * 1.0e-3F);
    view.farClip = ClampedFinite(view.farClip, kDefaultFarClip, minimumFar,
                                kMaxCameraClip);
    view.orthoSize = ClampedFinite(view.orthoSize, kDefaultOrthoSize,
                                  kMinCameraOrthoSize, kMaxCameraOrthoSize);
    view.projectionBlend = ClampedFinite(view.projectionBlend, 0.0F, 0.0F, 1.0F);
    view.clearColor = ClampedColor(view.clearColor, kDefaultClearColor);
    return view;
}

CameraView CameraViewFromObject(const SceneObject& object)
{
    CameraView view;
    view.position = object.transform.position;
    // A camera looks along its +Z axis, the same convention as lights and the
    // mouse cursor, so Euler rotation maps to forward exactly like the rest of
    // the engine.
    view.forward = DirectionFromEulerDegrees(object.transform.rotation);
    return SanitizeCameraView(view);
}

CameraView LerpCameraView(const CameraView& from, const CameraView& to, const float t)
{
    const CameraView start = SanitizeCameraView(from);
    const CameraView end = SanitizeCameraView(to);
    if (!std::isfinite(t) || t <= 0.0F)
        return start;
    if (t >= 1.0F)
        return end;

    CameraView result;
    result.position = Lerp(start.position, end.position, t);

    // Forward slerps so the interpolated pose keeps a unit direction even
    // halfway between opposite views; up is blended and re-orthogonalized by
    // the sanitizer below.
    const float cosine = Clamp(Dot(start.forward, end.forward), -1.0F, 1.0F);
    const float angle = std::acos(cosine);
    const float sine = std::sin(angle);
    if (!(std::abs(sine) > 1.0e-6F)) {
        result.forward = NormalizeOr(Lerp(start.forward, end.forward, t), start.forward);
    } else {
        const Vec3 first = Scale(start.forward, std::sin((1.0F - t) * angle) / sine);
        const Vec3 second = Scale(end.forward, std::sin(t * angle) / sine);
        result.forward = NormalizeOr(Add(first, second), start.forward);
    }
    result.up = Lerp(start.up, end.up, t);
    result.clearColor = Lerp(start.clearColor, end.clearColor, t);
    result.projection = t < 0.5F ? start.projection : end.projection;
    result.fovDegrees = start.fovDegrees + (end.fovDegrees - start.fovDegrees) * t;
    result.nearClip = start.nearClip + (end.nearClip - start.nearClip) * t;
    result.farClip = start.farClip + (end.farClip - start.farClip) * t;
    result.orthoSize = start.orthoSize + (end.orthoSize - start.orthoSize) * t;
    result.projectionBlend =
        start.projectionBlend + (end.projectionBlend - start.projectionBlend) * t;
    return SanitizeCameraView(result);
}

bool BuildViewMatrix(const CameraView& rawView, float* out16)
{
    if (out16 == nullptr)
        return false;
    const CameraView view = SanitizeCameraView(rawView);
    const Vec3 right = NormalizeOr(Cross(view.up, view.forward), Vec3{1.0F, 0.0F, 0.0F});
    const Vec3 up = Cross(view.forward, right);
    // Same layout as XMMatrixLookToLH (row-major, row vectors).
    out16[0] = right.x;
    out16[1] = up.x;
    out16[2] = view.forward.x;
    out16[3] = 0.0F;
    out16[4] = right.y;
    out16[5] = up.y;
    out16[6] = view.forward.y;
    out16[7] = 0.0F;
    out16[8] = right.z;
    out16[9] = up.z;
    out16[10] = view.forward.z;
    out16[11] = 0.0F;
    out16[12] = -Dot(right, view.position);
    out16[13] = -Dot(up, view.position);
    out16[14] = -Dot(view.forward, view.position);
    out16[15] = 1.0F;
    for (int index = 0; index < 16; ++index) {
        if (!IsValid(out16[index]))
            return false;
    }
    return true;
}

bool BuildProjectionMatrix(const CameraView& rawView, const float aspect, float* out16)
{
    if (out16 == nullptr || !std::isfinite(aspect) || !(aspect > 0.0F))
        return false;
    const CameraView view = SanitizeCameraView(rawView);
    const float halfFov = view.fovDegrees * 0.5F;
    const float tangent = DivStrict(SinDeg(halfFov), CosDeg(halfFov));
    if (!IsValid(tangent) || !(tangent > 0.0F))
        return false;
    const float perspectiveHeight = DivStrict(1.0F, tangent);
    const float perspectiveWidth = DivStrict(perspectiveHeight, aspect);
    if (!IsValid(perspectiveHeight) || !IsValid(perspectiveWidth))
        return false;

    const float depth = view.farClip - view.nearClip; // > 0 after sanitizing
    const float perspectiveDepth = DivStrict(view.farClip, depth);
    const float perspectiveOffset = DivStrict(-view.nearClip * view.farClip, depth);
    const float orthographicWidth = DivStrict(2.0F, view.orthoSize * aspect);
    const float orthographicHeight = DivStrict(2.0F, view.orthoSize);
    const float orthographicDepth = DivStrict(1.0F, depth);
    const float orthographicOffset = DivStrict(-view.nearClip, depth);
    if (!IsValid(perspectiveDepth) || !IsValid(perspectiveOffset) ||
        !IsValid(orthographicWidth) || !IsValid(orthographicHeight) ||
        !IsValid(orthographicDepth) || !IsValid(orthographicOffset))
        return false;

    // The editor blends the two projections element-wise, so the projection
    // path stays identical to the old XMMatrixPerspectiveFovLH * (1 - b) +
    // XMMatrixOrthographicLH * b formula at both ends.
    const float blend = view.projectionBlend;
    float matrix[16]{};
    matrix[0] = perspectiveWidth * (1.0F - blend) + orthographicWidth * blend;
    matrix[5] = perspectiveHeight * (1.0F - blend) + orthographicHeight * blend;
    matrix[10] = perspectiveDepth * (1.0F - blend) + orthographicDepth * blend;
    matrix[11] = 1.0F - blend;
    matrix[14] = perspectiveOffset * (1.0F - blend) + orthographicOffset * blend;
    matrix[15] = blend;
    for (int index = 0; index < 16; ++index) {
        if (!IsValid(matrix[index]))
            return false;
    }
    std::copy(matrix, matrix + 16, out16);
    return true;
}

bool BuildViewProjection(const CameraView& view, const float aspect, float* out16)
{
    if (out16 == nullptr)
        return false;
    float viewMatrix[16]{};
    float projection[16]{};
    if (!BuildViewMatrix(view, viewMatrix) ||
        !BuildProjectionMatrix(view, aspect, projection))
        return false;
    float result[16]{};
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            float sum = 0.0F;
            for (int index = 0; index < 4; ++index) {
                sum += viewMatrix[row * 4 + index] * projection[index * 4 + column];
            }
            if (!std::isfinite(sum))
                return false;
            result[row * 4 + column] = sum;
        }
    }
    std::copy(result, result + 16, out16);
    return true;
}

bool MakeRay(const CameraView& view, const float screenX, const float screenY,
             const float width, const float height, Vec3& origin, Vec3& direction)
{
    origin = {};
    direction = {};
    if (!std::isfinite(screenX) || !std::isfinite(screenY) ||
        !std::isfinite(width) || !std::isfinite(height) || !(width > 0.0F) ||
        !(height > 0.0F))
        return false;
    float viewProjection[16]{};
    if (!BuildViewProjection(view, width / height, viewProjection))
        return false;
    float inverse[16]{};
    if (!Invert4x4(viewProjection, inverse))
        return false;

    const float ndcX = (screenX / width) * 2.0F - 1.0F;
    const float ndcY = 1.0F - (screenY / height) * 2.0F;
    Vec3 nearPoint{};
    Vec3 farPoint{};
    // Direct3D depth: z = 0 is the near plane, z = 1 the far plane.
    if (!Unproject(inverse, ndcX, ndcY, 0.0F, nearPoint) ||
        !Unproject(inverse, ndcX, ndcY, 1.0F, farPoint))
        return false;
    const Vec3 delta = Subtract(farPoint, nearPoint);
    const float length = Length(delta);
    if (!std::isfinite(length) || !(length > 1.0e-8F))
        return false;
    origin = nearPoint;
    direction = Scale(delta, 1.0F / length);
    return IsFinite(origin) && IsFinite(direction);
}

bool ExtractFrustumPlanes(const float* viewProjection16, FrustumPlanes& planes)
{
    if (viewProjection16 == nullptr)
        return false;
    for (int index = 0; index < 16; ++index) {
        if (!std::isfinite(viewProjection16[index]))
            return false;
    }
    const float* m = viewProjection16;
    // Row-vector matrix: clip.i = dot(point, column i), so the columns carry
    // the plane coefficients directly.
    const Vec3 column0{m[0], m[4], m[8]};
    const Vec3 column1{m[1], m[5], m[9]};
    const Vec3 column2{m[2], m[6], m[10]};
    const Vec3 column3{m[3], m[7], m[11]};
    const float offset0 = m[12];
    const float offset1 = m[13];
    const float offset2 = m[14];
    const float offset3 = m[15];
    struct RawPlane {
        Vec3 normal;
        float offset;
    };
    const RawPlane raw[6] = {
        {Add(column0, column3), offset0 + offset3},        // left
        {Subtract(column3, column0), offset3 - offset0},   // right
        {Add(column1, column3), offset1 + offset3},        // bottom
        {Subtract(column3, column1), offset3 - offset1},   // top
        {column2, offset2},                               // near (depth 0)
        {Subtract(column3, column2), offset3 - offset2},   // far
    };
    for (int index = 0; index < 6; ++index) {
        const float length = Length(raw[index].normal);
        if (!std::isfinite(length) || !(length > 1.0e-8F))
            return false;
        const float inverseLength = DivStrict(1.0F, length);
        if (!IsValid(inverseLength))
            return false;
        planes.planes[index][0] = raw[index].normal.x * inverseLength;
        planes.planes[index][1] = raw[index].normal.y * inverseLength;
        planes.planes[index][2] = raw[index].normal.z * inverseLength;
        planes.planes[index][3] = raw[index].offset * inverseLength;
        for (int component = 0; component < 4; ++component) {
            if (!std::isfinite(planes.planes[index][component]))
                return false;
        }
    }
    return true;
}

bool AabbIntersectsFrustum(const FrustumPlanes& planes, const Vec3& minimum,
                          const Vec3& maximum)
{
    if (!IsFinite(minimum) || !IsFinite(maximum))
        return false;
    const Vec3 low{(std::min)(minimum.x, maximum.x), (std::min)(minimum.y, maximum.y),
                   (std::min)(minimum.z, maximum.z)};
    const Vec3 high{(std::max)(minimum.x, maximum.x), (std::max)(minimum.y, maximum.y),
                    (std::max)(minimum.z, maximum.z)};
    for (int index = 0; index < 6; ++index) {
        const float* plane = planes.planes[index];
        if (!std::isfinite(plane[0]) || !std::isfinite(plane[1]) ||
            !std::isfinite(plane[2]) || !std::isfinite(plane[3]))
            return false;
        // Positive-vertex test: if even the corner furthest along the plane
        // normal is outside, the whole box is.
        const float x = plane[0] >= 0.0F ? high.x : low.x;
        const float y = plane[1] >= 0.0F ? high.y : low.y;
        const float z = plane[2] >= 0.0F ? high.z : low.z;
        if (plane[0] * x + plane[1] * y + plane[2] * z + plane[3] < 0.0F)
            return false;
    }
    return true;
}

bool FrustumCorners(const CameraView& view, const float aspect, Vec3 corners[8])
{
    if (corners == nullptr)
        return false;
    float viewProjection[16]{};
    if (!BuildViewProjection(view, aspect, viewProjection))
        return false;
    float inverse[16]{};
    if (!Invert4x4(viewProjection, inverse))
        return false;
    for (int index = 0; index < 8; ++index) {
        const float x = (index & 1) != 0 ? 1.0F : -1.0F;
        const float y = (index & 2) != 0 ? 1.0F : -1.0F;
        const float z = (index & 4) != 0 ? 1.0F : 0.0F;
        if (!Unproject(inverse, x, y, z, corners[index]))
            return false;
    }
    return true;
}

} // namespace eg
