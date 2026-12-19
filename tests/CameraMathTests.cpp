#include <eg/engine/CameraMath.hpp>
#include <eg/engine/Light.hpp>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string_view>

namespace {

void Check(const bool condition, const std::string_view message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool NearlyEqual(const float left, const float right, const float tolerance = 1.0e-4F)
{
    return std::abs(left - right) <= tolerance;
}

bool NearlyVec(const eg::Vec3& left, const eg::Vec3& right,
               const float tolerance = 1.0e-4F)
{
    return NearlyEqual(left.x, right.x, tolerance) &&
        NearlyEqual(left.y, right.y, tolerance) &&
        NearlyEqual(left.z, right.z, tolerance);
}

float Dot(const eg::Vec3& left, const eg::Vec3& right)
{
    return left.x * right.x + left.y * right.y + left.z * right.z;
}

float Length(const eg::Vec3& value)
{
    return std::sqrt(Dot(value, value));
}

eg::Vec3 Subtract(const eg::Vec3& left, const eg::Vec3& right)
{
    return {left.x - right.x, left.y - right.y, left.z - right.z};
}

eg::Vec3 Cross(const eg::Vec3& left, const eg::Vec3& right)
{
    return {left.y * right.z - left.z * right.y, left.z * right.x - left.x * right.z,
            left.x * right.y - left.y * right.x};
}

// Row-vector convention: out = point * matrix.
eg::Vec3 TransformPoint(const float* matrix, const eg::Vec3& point)
{
    return {point.x * matrix[0] + point.y * matrix[4] + point.z * matrix[8] + matrix[12],
            point.x * matrix[1] + point.y * matrix[5] + point.z * matrix[9] + matrix[13],
            point.x * matrix[2] + point.y * matrix[6] + point.z * matrix[10] + matrix[14]};
}

bool FiniteVec(const eg::Vec3& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool FiniteMatrix(const float* matrix)
{
    for (int index = 0; index < 16; ++index) {
        if (!std::isfinite(matrix[index]))
            return false;
    }
    return true;
}

// Row-vector convention: out = point * matrix, divided by w.
bool ProjectPoint(const float* matrix, const eg::Vec3& point, eg::Vec3& out)
{
    const float x = point.x * matrix[0] + point.y * matrix[4] + point.z * matrix[8] + matrix[12];
    const float y = point.x * matrix[1] + point.y * matrix[5] + point.z * matrix[9] + matrix[13];
    const float z = point.x * matrix[2] + point.y * matrix[6] + point.z * matrix[10] + matrix[14];
    const float w = point.x * matrix[3] + point.y * matrix[7] + point.z * matrix[11] + matrix[15];
    if (!std::isfinite(w) || !(std::abs(w) > 1.0e-6F))
        return false;
    out = {x / w, y / w, z / w};
    return FiniteVec(out);
}

eg::CameraView UnitCamera()
{
    eg::CameraView view;
    view.position = {0.0F, 0.0F, 0.0F};
    view.forward = {0.0F, 0.0F, 1.0F};
    view.up = {0.0F, 1.0F, 0.0F};
    view.fovDegrees = 90.0F;
    view.nearClip = 0.1F;
    view.farClip = 100.0F;
    view.orthoSize = 5.0F;
    view.projectionBlend = 0.0F;
    return view;
}

} // namespace

int main()
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();

    // --- Sanitizing: every field ends finite and inside its limits. ---
    {
        eg::CameraView view;
        view.position = {nan, infinity, 0.0F};
        view.forward = {0.0F, 0.0F, 0.0F};
        view.up = {0.0F, 0.0F, 1.0F}; // parallel to the fallback forward
        view.clearColor = {nan, 2.0F, -1.0F};
        view.fovDegrees = nan;
        view.nearClip = -5.0F;
        view.farClip = nan;
        view.orthoSize = 0.0F;
        view.projectionBlend = 7.0F;
        const eg::CameraView sanitized = eg::SanitizeCameraView(view);
        Check(FiniteVec(sanitized.position), "sanitize keeps the position finite");
        Check(NearlyVec(sanitized.forward, {0.0F, 0.0F, 1.0F}),
              "a zero forward falls back to +Z");
        Check(NearlyEqual(Length(sanitized.up), 1.0F), "up stays unit length");
        Check(NearlyEqual(Dot(sanitized.up, sanitized.forward), 0.0F),
              "up stays perpendicular to forward");
        Check(sanitized.fovDegrees >= eg::kMinCameraFovDegrees &&
                  sanitized.fovDegrees <= eg::kMaxCameraFovDegrees,
              "the field of view is clamped");
        Check(sanitized.nearClip >= eg::kMinCameraClip, "the near clip has a floor");
        Check(sanitized.farClip > sanitized.nearClip, "far stays beyond near");
        Check(sanitized.orthoSize >= eg::kMinCameraOrthoSize, "the ortho size is positive");
        Check(sanitized.projectionBlend == 1.0F, "the blend is clamped to [0, 1]");
        Check(sanitized.clearColor.x == 0.075F && sanitized.clearColor.y == 1.0F &&
                  sanitized.clearColor.z == 0.0F,
              "the clear color is defaulted and clamped to [0, 1]");

        const eg::CameraView again = eg::SanitizeCameraView(sanitized);
        Check(NearlyVec(again.position, sanitized.position) &&
                  NearlyVec(again.forward, sanitized.forward) &&
                  NearlyVec(again.up, sanitized.up) &&
                  again.fovDegrees == sanitized.fovDegrees &&
                  again.nearClip == sanitized.nearClip &&
                  again.farClip == sanitized.farClip,
              "sanitizing is idempotent");
    }

    // --- View matrix: at the origin looking +Z it is the identity. ---
    {
        const eg::CameraView view = UnitCamera();
        float matrix[16]{};
        Check(eg::BuildViewMatrix(view, matrix), "the identity view builds");
        for (int index = 0; index < 16; ++index) {
            Check(NearlyEqual(matrix[index], index % 5 == 0 ? 1.0F : 0.0F),
                  "the identity view is the identity matrix");
        }
    }

    // --- View matrix: the camera position maps to the origin and forward
    // lands on +Z in view space. ---
    {
        eg::CameraView view = UnitCamera();
        view.position = {1.0F, 2.0F, 3.0F};
        view.forward = {1.0F, 0.0F, 0.0F};
        view.up = {0.0F, 1.0F, 0.0F};
        float matrix[16]{};
        Check(eg::BuildViewMatrix(view, matrix), "the translated view builds");
        Check(NearlyVec(TransformPoint(matrix, view.position), {0.0F, 0.0F, 0.0F}),
              "the camera position maps to the view origin");
        const eg::Vec3 ahead = TransformPoint(
            matrix, {view.position.x + 10.0F, view.position.y, view.position.z});
        Check(NearlyVec(ahead, {0.0F, 0.0F, 10.0F}),
              "a point ahead lands on +Z in view space");
    }

    // --- Projection: FOV 90 at aspect 1 gives unit focal terms. ---
    {
        const eg::CameraView view = UnitCamera();
        float matrix[16]{};
        Check(eg::BuildProjectionMatrix(view, 1.0F, matrix), "the projection builds");
        Check(NearlyEqual(matrix[0], 1.0F), "90 degree FOV, aspect 1: x focal is 1");
        Check(NearlyEqual(matrix[5], 1.0F), "90 degree FOV: y focal is 1");
        Check(NearlyEqual(matrix[11], 1.0F), "perspective w is 1");
        Check(NearlyEqual(matrix[15], 0.0F), "perspective w has no constant");

        // Near and far map to depth 0 and 1 exactly.
        float viewProjection[16]{};
        Check(eg::BuildViewProjection(view, 1.0F, viewProjection),
              "the view projection builds");
        eg::Vec3 nearPoint{};
        eg::Vec3 farPoint{};
        Check(ProjectPoint(viewProjection, {0.0F, 0.0F, view.nearClip}, nearPoint),
              "the near point projects");
        Check(ProjectPoint(viewProjection, {0.0F, 0.0F, view.farClip}, farPoint),
              "the far point projects");
        Check(NearlyEqual(nearPoint.z, 0.0F, 1.0e-4F), "the near plane maps to depth 0");
        Check(NearlyEqual(farPoint.z, 1.0F, 1.0e-4F), "the far plane maps to depth 1");
    }

    // --- Projection: FOV extremes stay finite and positive. ---
    {
        const float fovs[] = {1.0F, 179.0F};
        for (const float fov : fovs) {
            eg::CameraView view = UnitCamera();
            view.fovDegrees = fov;
            float matrix[16]{};
            Check(eg::BuildProjectionMatrix(view, 1.7777F, matrix),
                  "the extreme FOV projects");
            Check(FiniteMatrix(matrix), "the extreme FOV matrix is finite");
            Check(matrix[5] > 0.0F, "the extreme FOV focal is positive");
        }
    }

    // --- Projection: the orthographic end and the blend between ends. ---
    {
        eg::CameraView view = UnitCamera();
        const float aspect = 2.0F;
        float perspective[16]{};
        Check(eg::BuildProjectionMatrix(view, aspect, perspective),
              "the perspective end builds");
        view.projectionBlend = 1.0F;
        float orthographic[16]{};
        Check(eg::BuildProjectionMatrix(view, aspect, orthographic),
              "the orthographic end builds");
        Check(NearlyEqual(orthographic[0], 2.0F / (5.0F * aspect)),
              "ortho x scale covers the height times aspect");
        Check(NearlyEqual(orthographic[5], 2.0F / 5.0F), "ortho y scale covers the height");
        Check(orthographic[11] == 0.0F && orthographic[15] == 1.0F,
              "ortho has no projective w terms");

        view.projectionBlend = 0.5F;
        float blended[16]{};
        Check(eg::BuildProjectionMatrix(view, aspect, blended), "the blend builds");
        Check(NearlyEqual(blended[0], (perspective[0] + orthographic[0]) * 0.5F),
              "the blend is element-wise");
        Check(NearlyEqual(blended[11], 0.5F), "the blend splits the w term");
        Check(NearlyEqual(blended[15], 0.5F), "the blend splits the constant term");
    }

    // --- A huge near clip still leaves a usable depth range. ---
    {
        eg::CameraView view = UnitCamera();
        view.nearClip = eg::kMaxCameraClip * 0.5F;
        view.farClip = 1.0F; // below near: must be pushed past it
        const eg::CameraView sanitized = eg::SanitizeCameraView(view);
        Check(sanitized.farClip > sanitized.nearClip,
              "far stays beyond a huge near clip");
        float matrix[16]{};
        Check(eg::BuildProjectionMatrix(sanitized, 1.0F, matrix),
              "the huge near projection builds");
        Check(FiniteMatrix(matrix), "the huge near projection is finite");
    }

    // --- Rays: the center ray points along forward. ---
    {
        const eg::CameraView view = UnitCamera();
        eg::Vec3 origin{};
        eg::Vec3 direction{};
        Check(eg::MakeRay(view, 400.0F, 300.0F, 800.0F, 600.0F, origin, direction),
              "the center ray builds");
        Check(NearlyVec(direction, {0.0F, 0.0F, 1.0F}, 1.0e-3F),
              "the center ray points along forward");
        Check(NearlyEqual(Dot(Subtract(origin, view.position), view.forward),
                          view.nearClip, 1.0e-3F),
              "the perspective ray starts on the near plane");
        Check(FiniteVec(origin) && FiniteVec(direction), "the ray is finite");
    }

    // --- Rays: orthographic rays are parallel, corners span the viewport. ---
    {
        eg::CameraView view = UnitCamera();
        view.projectionBlend = 1.0F;
        eg::Vec3 leftOrigin{};
        eg::Vec3 leftDirection{};
        eg::Vec3 rightOrigin{};
        eg::Vec3 rightDirection{};
        Check(eg::MakeRay(view, 0.0F, 300.0F, 800.0F, 600.0F, leftOrigin, leftDirection),
              "the left ortho ray builds");
        Check(eg::MakeRay(view, 800.0F, 300.0F, 800.0F, 600.0F, rightOrigin, rightDirection),
              "the right ortho ray builds");
        Check(NearlyVec(leftDirection, rightDirection, 1.0e-4F),
              "ortho rays are parallel");
        Check(NearlyVec(leftDirection, {0.0F, 0.0F, 1.0F}, 1.0e-4F),
              "ortho rays point along forward");
        Check(rightOrigin.x > leftOrigin.x, "ortho origins span the viewport width");
    }

    // --- Rays: bad input fails cleanly. ---
    {
        const eg::CameraView view = UnitCamera();
        eg::Vec3 origin{};
        eg::Vec3 direction{};
        Check(!eg::MakeRay(view, nan, 0.0F, 100.0F, 100.0F, origin, direction),
              "a NaN screen point is rejected");
        Check(!eg::MakeRay(view, 0.0F, 0.0F, 0.0F, 100.0F, origin, direction),
              "a zero width is rejected");
        Check(!eg::MakeRay(view, 0.0F, 0.0F, 100.0F, -1.0F, origin, direction),
              "a negative height is rejected");
    }

    // --- Frustum: planes are unit length and classify boxes correctly. ---
    {
        const eg::CameraView view = UnitCamera();
        float viewProjection[16]{};
        Check(eg::BuildViewProjection(view, 4.0F / 3.0F, viewProjection),
              "the frustum view projection builds");
        eg::FrustumPlanes planes;
        Check(eg::ExtractFrustumPlanes(viewProjection, planes), "the planes extract");
        const eg::Vec3 frustumCenter{0.0F, 0.0F, 50.0F};
        for (int index = 0; index < 6; ++index) {
            const eg::Vec3 normal{planes.planes[index][0], planes.planes[index][1],
                                  planes.planes[index][2]};
            Check(NearlyEqual(Length(normal), 1.0F), "every plane normal is unit length");
            Check(Dot(normal, frustumCenter) + planes.planes[index][3] >= 0.0F,
                  "the frustum center is inside every plane");
        }
        Check(eg::AabbIntersectsFrustum(planes, {-1.0F, -1.0F, 1.0F}, {1.0F, 1.0F, 5.0F}),
              "a box in front of the camera intersects");
        Check(eg::AabbIntersectsFrustum(planes, {-100.0F, -100.0F, 0.2F},
                                       {100.0F, 100.0F, 99.0F}),
              "a box surrounding the frustum intersects");
        Check(!eg::AabbIntersectsFrustum(planes, {-1.0F, -1.0F, -30.0F},
                                        {1.0F, 1.0F, -20.0F}),
              "a box behind the camera misses");
        Check(!eg::AabbIntersectsFrustum(planes, {50.0F, 50.0F, 1.0F},
                                        {60.0F, 60.0F, 5.0F}),
              "a box beside the frustum misses");
        Check(!eg::AabbIntersectsFrustum(planes, {-1.0F, -1.0F, 200.0F},
                                        {1.0F, 1.0F, 300.0F}),
              "a box beyond the far plane misses");
        Check(!eg::AabbIntersectsFrustum(planes, {nan, 0.0F, 0.0F}, {1.0F, 1.0F, 1.0F}),
              "a NaN box never intersects");
    }

    // --- Corners: eight finite points ordered right/top/far. ---
    {
        const eg::CameraView view = UnitCamera();
        eg::Vec3 corners[8]{};
        Check(eg::FrustumCorners(view, 4.0F / 3.0F, corners), "the corners build");
        for (int index = 0; index < 8; ++index) {
            Check(FiniteVec(corners[index]), "every corner is finite");
            const float depth = Dot(Subtract(corners[index], view.position), view.forward);
            const bool far = (index & 4) != 0;
            Check(NearlyEqual(depth, far ? view.farClip : view.nearClip, 1.0e-2F),
                  "corners sit on the near or far plane");
        }
        const eg::Vec3 right =
            eg::NormalizeOr(Cross(view.up, view.forward), {1.0F, 0.0F, 0.0F});
        for (int index = 0; index < 8; index += 2) {
            Check(Dot(Subtract(corners[index + 1], corners[index]), right) > 0.0F,
                  "bit 0 selects the right corner");
        }
        for (int index = 0; index < 8; ++index) {
            if ((index & 2) == 0) {
                Check(corners[index | 2].y > corners[index].y,
                      "bit 1 selects the top corner");
            }
        }
    }

    // --- Lerp: exact endpoints, midpoint position, safe opposite blend. ---
    {
        eg::CameraView from = UnitCamera();
        from.position = {0.0F, 0.0F, 0.0F};
        eg::CameraView to = UnitCamera();
        to.position = {10.0F, 4.0F, -2.0F};
        to.fovDegrees = 30.0F;

        const eg::CameraView start = eg::LerpCameraView(from, to, 0.0F);
        Check(NearlyVec(start.position, from.position) &&
                  start.fovDegrees == from.fovDegrees,
              "t = 0 returns the start view");
        const eg::CameraView end = eg::LerpCameraView(from, to, 1.0F);
        Check(NearlyVec(end.position, to.position) && end.fovDegrees == to.fovDegrees,
              "t = 1 returns the end view");
        const eg::CameraView middle = eg::LerpCameraView(from, to, 0.5F);
        Check(NearlyVec(middle.position, {5.0F, 2.0F, -1.0F}),
              "the midpoint blends the position");
        Check(NearlyEqual(middle.fovDegrees, 60.0F), "the midpoint blends the FOV");

        eg::CameraView opposite = to;
        opposite.forward = {0.0F, 0.0F, -1.0F};
        const eg::CameraView halfTurn = eg::LerpCameraView(from, opposite, 0.5F);
        Check(FiniteVec(halfTurn.forward) &&
                  NearlyEqual(Length(halfTurn.forward), 1.0F),
              "opposite directions blend to a finite unit forward");

        const eg::CameraView nanT = eg::LerpCameraView(from, to, nan);
        Check(NearlyVec(nanT.position, from.position), "a NaN t keeps the start view");
    }

    // --- A camera object maps its transform into the view. ---
    {
        eg::SceneObject object;
        object.transform.position = {4.0F, 5.0F, 6.0F};
        object.transform.rotation = {0.0F, 90.0F, 0.0F};
        const eg::CameraView view = eg::CameraViewFromObject(object);
        Check(NearlyVec(view.position, {4.0F, 5.0F, 6.0F}),
              "the camera object position carries over");
        Check(NearlyVec(view.forward, eg::DirectionFromEulerDegrees({0.0F, 90.0F, 0.0F})),
              "the camera forward follows the object rotation");
        Check(view.fovDegrees == 60.0F, "a camera object starts with the default lens");
        Check(NearlyEqual(Length(view.forward), 1.0F), "the object forward is unit length");
    }

    std::cout << "All camera math checks passed\n";
    return EXIT_SUCCESS;
}
