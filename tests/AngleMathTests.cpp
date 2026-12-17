#include <eg/engine/AngleMath.hpp>

#include <chrono>
#include <cmath>
#include <cstdint>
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

bool MatricesNearlyEqual(const eg::Mat3& left, const eg::Mat3& right,
                         const float tolerance = 1.0e-4F)
{
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            if (!NearlyEqual(left.m[row][column], right.m[row][column], tolerance))
                return false;
        }
    }
    return true;
}

} // namespace

int main()
{
    const float nan = std::numeric_limits<float>::quiet_NaN();

    const struct {
        float input;
        float wrapped;
    } wrapGrid[] = {
        {-540.0F, -180.0F}, {-180.0F, -180.0F}, {-179.999F, -179.999F}, {0.0F, 0.0F},
        {179.999F, 179.999F}, {180.0F, -180.0F}, {360.0F, 0.0F}, {725.0F, 5.0F},
    };
    for (const auto& item : wrapGrid)
        Check(NearlyEqual(eg::WrapDegrees180(item.input), item.wrapped),
              "wrap180 matches the grid");
    Check(NearlyEqual(eg::WrapDegrees180(180.0F), -180.0F), "180 wraps to -180");
    Check(NearlyEqual(eg::WrapDegrees360(-90.0F), 270.0F), "wrap360 keeps values positive");
    Check(std::isnan(eg::WrapDegrees180(nan)), "wrapping NaN stays NaN");

    Check(NearlyEqual(eg::MoveTowardAngle(170.0F, -170.0F, 15.0F), -175.0F),
          "moves across the seam the short way");
    Check(NearlyEqual(eg::MoveTowardAngle(170.0F, -170.0F, 5.0F), 175.0F),
          "a small step does not jump the seam");
    Check(NearlyEqual(eg::MoveTowardAngle(10.0F, 20.0F, 100.0F), 20.0F),
          "never overshoots the target");
    Check(std::isnan(eg::MoveTowardAngle(nan, 20.0F, 5.0F)), "a NaN angle stays NaN");

    for (float pitch = -89.0F; pitch <= 89.0F; pitch += 11.0F) {
        for (float yaw = -180.0F; yaw < 180.0F; yaw += 23.0F) {
            for (float roll = -180.0F; roll < 180.0F; roll += 23.0F) {
                const eg::Mat3 original = eg::RotationMatrix({pitch, yaw, roll});
                const eg::Vec3 euler = eg::EulerFromMatrix(original);
                Check(MatricesNearlyEqual(eg::RotationMatrix(euler), original),
                      "Euler extraction reproduces the matrix");
            }
        }
    }
    for (const float pitch : {90.0F, -90.0F, 89.9999F}) {
        const eg::Mat3 original = eg::RotationMatrix({pitch, 37.0F, -63.0F});
        Check(MatricesNearlyEqual(eg::RotationMatrix(eg::EulerFromMatrix(original)),
                                  original, 1.0e-3F),
              "gimbal lock still round trips as a matrix");
    }

    const eg::Vec3 forward =
        eg::RotateVector(eg::AxisRotation(1, 90.0F), {0.0F, 0.0F, 1.0F});
    Check(NearlyEqual(forward.x, 1.0F) && NearlyEqual(forward.y, 0.0F) &&
              NearlyEqual(forward.z, 0.0F),
          "yaw 90 sends local forward to world +X");

    const eg::Mat3 base = eg::RotationMatrix({25.0F, 40.0F, -15.0F});
    const eg::Mat3 delta = eg::AxisRotation(1, 30.0F);
    const eg::Vec3 up = {0.0F, 1.0F, 0.0F};
    const eg::Vec3 baseUp = eg::RotateVector(base, up);
    const eg::Vec3 localUp = eg::RotateVector(eg::Multiply(delta, base), up);
    Check(NearlyEqual(localUp.x, baseUp.x) && NearlyEqual(localUp.y, baseUp.y) &&
              NearlyEqual(localUp.z, baseUp.z),
          "a local rotation keeps the object's own axis fixed");
    const eg::Vec3 point = {0.3F, -0.4F, 0.5F};
    const eg::Vec3 worldResult = eg::RotateVector(eg::Multiply(base, delta), point);
    const eg::Vec3 expected = eg::RotateVector(delta, eg::RotateVector(base, point));
    Check(NearlyEqual(worldResult.x, expected.x) && NearlyEqual(worldResult.y, expected.y) &&
              NearlyEqual(worldResult.z, expected.z),
          "a world rotation applies after the object's rotation");

    std::uint32_t rng = 12345;
    const auto next = [&rng]() {
        rng = rng * 1664525U + 1013904223U;
        return static_cast<float>(rng >> 8) / 16777216.0F * 2.0F - 1.0F;
    };
    for (int sample = 0; sample < 50; ++sample) {
        const eg::Vec3 direction{next(), next(), next()};
        eg::Vec3 euler{};
        Check(eg::LookAtEuler(direction, 10.0F, euler), "a non-zero direction can be looked at");
        const eg::Vec3 lookedAt =
            eg::RotateVector(eg::RotationMatrix(euler), {0.0F, 0.0F, 1.0F});
        // 0.1 degree: acos loses precision near zero, this is a float artifact.
        Check(eg::AngleBetweenDirections(lookedAt, direction) <= 0.1F,
              "look-at points local forward at the direction");
    }
    eg::Vec3 unused{};
    Check(!eg::LookAtEuler({0.0F, 0.0F, 0.0F}, 0.0F, unused),
          "a zero direction cannot be looked at");
    Check(eg::LookAtEuler({0.0F, 1.0F, 0.0F}, 33.0F, unused) && NearlyEqual(unused.y, 33.0F) &&
              NearlyEqual(unused.x, -90.0F),
          "looking straight up keeps the yaw and pitches up");

    for (float azimuth = -150.0F; azimuth <= 150.0F; azimuth += 30.0F) {
        for (float elevation = -89.0F; elevation <= 89.0F; elevation += 20.0F) {
            const eg::Vec3 direction = eg::DirectionFromAzimuthElevation(azimuth, elevation);
            float readAzimuth = 0.0F;
            float readElevation = 0.0F;
            Check(eg::AzimuthElevationFromDirection(direction, readAzimuth, readElevation),
                  "a direction converts back to angles");
            Check(NearlyEqual(eg::WrapDegrees180(readAzimuth), eg::WrapDegrees180(azimuth)) &&
                      NearlyEqual(readElevation, elevation),
                  "azimuth/elevation round trip");
        }
    }
    Check(!eg::AzimuthElevationFromDirection({0.0F, 0.0F, 0.0F}, unused.x, unused.y),
          "a zero direction has no azimuth or elevation");

    const eg::Mat3 identity = eg::RotationMatrix({0.0F, 0.0F, 0.0F});
    Check(NearlyEqual(eg::OrientationAngle(identity, identity), 0.0F),
          "the same orientation has a zero angle");
    for (const float angle : {10.0F, 45.0F, 90.0F, 170.0F}) {
        Check(NearlyEqual(eg::OrientationAngle(identity, eg::RotationMatrix({0.0F, angle, 0.0F})),
                          angle, 0.01F),
              "a single-axis rotation measures its own angle");
    }

    Check(NearlyEqual(eg::AngleBetweenDirections({1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}), 90.0F),
          "perpendicular directions are 90 degrees apart");
    Check(std::isnan(eg::AngleBetweenDirections({0.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F})),
          "a zero direction gives a NaN angle");

    // Micro benchmark: the hot path of a rotation action (compose a delta,
    // extract Euler). Printed for comparison between runs, never asserted.
    {
        constexpr int kIterations = 200000;
        const eg::Mat3 base = eg::RotationMatrix({20.0F, 30.0F, 40.0F});
        float sink = 0.0F;
        const auto start = std::chrono::steady_clock::now();
        for (int iteration = 0; iteration < kIterations; ++iteration) {
            const eg::Mat3 combined = eg::Multiply(eg::AxisRotation(1, 45.0F), base);
            sink += eg::EulerFromMatrix(combined).y;
        }
        const auto end = std::chrono::steady_clock::now();
        const double milliseconds =
            std::chrono::duration<double, std::milli>(end - start).count();
        std::cout << "Benchmark: rotation compose + extract x" << kIterations << " in "
                  << milliseconds << " ms\n";
        Check(std::isfinite(sink), "the rotation benchmark produces finite values");
    }

    std::cout << "All angle math checks passed\n";
    return EXIT_SUCCESS;
}
