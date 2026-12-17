#pragma once

#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/ObjectMetrics.hpp>

#include <cmath>
#include <limits>

namespace eg {

// Shared rotation and angle math for the event system. Header-only, no
// allocation. Angles are degrees, rotations are Mat3 in the engine's
// row-vector convention (the same layout as XMMatrixRotationRollPitchYaw),
// and Euler angles are always combined as matrices - never by adding
// Euler components together.

inline constexpr float kAnglePi = 3.14159265358979323846F;
inline constexpr float kDegreesToRadians = kAnglePi / 180.0F;
inline constexpr float kRadiansToDegrees = 180.0F / kAnglePi;

// [-180, 180)
inline float WrapDegrees180(const float angle)
{
    if (!std::isfinite(angle))
        return angle;
    return angle - 360.0F * std::floor((angle + 180.0F) / 360.0F);
}

// [0, 360)
inline float WrapDegrees360(const float angle)
{
    if (!std::isfinite(angle))
        return angle;
    return angle - 360.0F * std::floor(angle / 360.0F);
}

// Shortest signed difference to - from, in [-180, 180).
inline float ShortestAngleDelta(const float from, const float to)
{
    return WrapDegrees180(to - from);
}

// Steps current toward target along the shortest arc, never overshooting.
inline float MoveTowardAngle(const float current, const float target, const float maxStep)
{
    if (!std::isfinite(current) || !std::isfinite(target) || !std::isfinite(maxStep) ||
        maxStep < 0.0F)
        return current;
    const float delta = ShortestAngleDelta(current, target);
    if (std::abs(delta) <= maxStep)
        return WrapDegrees180(target);
    return WrapDegrees180(current + (delta > 0.0F ? maxStep : -maxStep));
}

// Row-vector product: a point is transformed by a first, then by b.
inline Mat3 Multiply(const Mat3& a, const Mat3& b)
{
    Mat3 result;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            float sum = 0.0F;
            for (int inner = 0; inner < 3; ++inner)
                sum += a.m[row][inner] * b.m[inner][column];
            result.m[row][column] = sum;
        }
    }
    return result;
}

inline Mat3 Transposed(const Mat3& matrix)
{
    Mat3 result;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column)
            result.m[row][column] = matrix.m[column][row];
    }
    return result;
}

// Rotation about one axis (0 = X, 1 = Y, 2 = Z).
inline Mat3 AxisRotation(const int axis, const float degrees)
{
    Vec3 euler{};
    if (axis == 0)
        euler.x = degrees;
    else if (axis == 1)
        euler.y = degrees;
    else
        euler.z = degrees;
    return RotationMatrix(euler);
}

// Inverse of RotationMatrix. At gimbal lock the roll is folded into the yaw
// (roll = 0), which reproduces the same matrix.
inline Vec3 EulerFromMatrix(const Mat3& matrix)
{
    const float clamped = SafeClamp(matrix.m[2][1], -1.0F, 1.0F);
    const float pitch = std::asin(-clamped) * kRadiansToDegrees;
    float yaw = 0.0F;
    float roll = 0.0F;
    if (std::abs(matrix.m[2][1]) > 0.99999F) {
        roll = 0.0F;
        yaw = std::atan2(-matrix.m[0][2], matrix.m[0][0]) * kRadiansToDegrees;
    } else {
        yaw = std::atan2(matrix.m[2][0], matrix.m[2][2]) * kRadiansToDegrees;
        roll = std::atan2(matrix.m[0][1], matrix.m[1][1]) * kRadiansToDegrees;
    }
    return {WrapDegrees180(pitch), WrapDegrees180(yaw), WrapDegrees180(roll)};
}

// Direction for an azimuth (XZ plane, from +X toward +Z) and an elevation
// (up from the XZ plane), both degrees. Shared by Put around and the angle
// conditions so they stay inverses.
inline Vec3 DirectionFromAzimuthElevation(const float azimuthDegrees,
                                          const float elevationDegrees)
{
    const float azimuth = azimuthDegrees * kDegreesToRadians;
    const float elevation = elevationDegrees * kDegreesToRadians;
    return {
        std::cos(elevation) * std::cos(azimuth),
        std::sin(elevation),
        std::cos(elevation) * std::sin(azimuth),
    };
}

// False for a zero-length direction.
inline bool AzimuthElevationFromDirection(const Vec3& direction, float& azimuthDegrees,
                                          float& elevationDegrees)
{
    const float horizontal = std::hypot(direction.x, direction.z);
    const float length = std::hypot(horizontal, direction.y);
    if (!std::isfinite(length) || length < 1.0e-6F)
        return false;
    azimuthDegrees = WrapDegrees180(std::atan2(direction.z, direction.x) * kRadiansToDegrees);
    elevationDegrees = std::atan2(direction.y, horizontal) * kRadiansToDegrees;
    return true;
}

// Euler angles that make local Forward (+Z) point along direction. Keeps
// currentYaw when the direction is (almost) vertical and returns false for a
// zero-length direction.
inline bool LookAtEuler(const Vec3& direction, const float currentYaw, Vec3& euler)
{
    const float horizontal = std::hypot(direction.x, direction.z);
    const float length = std::hypot(horizontal, direction.y);
    if (!std::isfinite(length) || length < 1.0e-6F)
        return false;
    const float yaw = horizontal < 1.0e-6F
        ? currentYaw
        : std::atan2(direction.x, direction.z) * kRadiansToDegrees;
    const float pitch = -std::atan2(direction.y, horizontal) * kRadiansToDegrees;
    euler = {WrapDegrees180(pitch), WrapDegrees180(yaw), 0.0F};
    return true;
}

// Degrees between two directions (0..180); NaN for a zero-length input.
inline float AngleBetweenDirections(const Vec3& a, const Vec3& b)
{
    const float lengthA = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    const float lengthB = std::sqrt(b.x * b.x + b.y * b.y + b.z * b.z);
    if (lengthA < 1.0e-6F || lengthB < 1.0e-6F)
        return std::numeric_limits<float>::quiet_NaN();
    const float dot = (a.x * b.x + a.y * b.y + a.z * b.z) / (lengthA * lengthB);
    return std::acos(SafeClamp(dot, -1.0F, 1.0F)) * kRadiansToDegrees;
}

// Angle of the rotation that takes orientation a to b (0..180 degrees),
// independent of Euler representation (no gimbal issues).
inline float OrientationAngle(const Mat3& a, const Mat3& b)
{
    float trace = 0.0F;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column)
            trace += a.m[row][column] * b.m[row][column];
    }
    const float cosine = SafeClamp((trace - 1.0F) * 0.5F, -1.0F, 1.0F);
    return std::acos(cosine) * kRadiansToDegrees;
}

} // namespace eg
