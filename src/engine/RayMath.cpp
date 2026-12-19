#include <eg/engine/RayMath.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace eg {

bool RayBox(const Vec3& origin, const Vec3& direction, const Vec3& minimum,
            const Vec3& maximum, float& distance)
{
    float nearT = 0.0F;
    float farT = FLT_MAX;
    const float origins[] = {origin.x, origin.y, origin.z};
    const float directions[] = {direction.x, direction.y, direction.z};
    const float minimums[] = {minimum.x, minimum.y, minimum.z};
    const float maximums[] = {maximum.x, maximum.y, maximum.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(directions[axis]) < 1.0e-6F) {
            if (origins[axis] < minimums[axis] || origins[axis] > maximums[axis])
                return false;
            continue;
        }
        float first = (minimums[axis] - origins[axis]) / directions[axis];
        float second = (maximums[axis] - origins[axis]) / directions[axis];
        if (first > second)
            std::swap(first, second);
        nearT = (std::max)(nearT, first);
        farT = (std::min)(farT, second);
        if (nearT > farT)
            return false;
    }
    distance = nearT;
    return farT >= 0.0F && std::isfinite(nearT);
}

bool RaySphere(const Vec3& origin, const Vec3& direction, const Vec3& center,
               const float radius, float& distance)
{
    const float x = origin.x - center.x;
    const float y = origin.y - center.y;
    const float z = origin.z - center.z;
    const float b = x * direction.x + y * direction.y + z * direction.z;
    const float c = x * x + y * y + z * z - radius * radius;
    const float discriminant = b * b - c;
    if (discriminant < 0.0F)
        return false;
    const float root = std::sqrt(discriminant);
    const float nearHit = -b - root;
    distance = nearHit >= 0.0F ? nearHit : -b + root;
    return distance >= 0.0F && std::isfinite(distance);
}

bool RayCylinder(const Vec3& origin, const Vec3& direction, float& distance)
{
    float nearest = FLT_MAX;
    const float a = direction.x * direction.x + direction.z * direction.z;
    if (a > 1.0e-6F) {
        const float b = origin.x * direction.x + origin.z * direction.z;
        const float c = origin.x * origin.x + origin.z * origin.z - 0.25F;
        const float discriminant = b * b - a * c;
        if (discriminant >= 0.0F) {
            const float root = std::sqrt(discriminant);
            const float candidates[] = {(-b - root) / a, (-b + root) / a};
            for (const float candidate : candidates) {
                const float y = origin.y + candidate * direction.y;
                if (candidate >= 0.0F && y >= -0.5F && y <= 0.5F)
                    nearest = (std::min)(nearest, candidate);
            }
        }
    }
    if (std::abs(direction.y) > 1.0e-6F) {
        for (const float capY : {-0.5F, 0.5F}) {
            const float candidate = (capY - origin.y) / direction.y;
            const float x = origin.x + candidate * direction.x;
            const float z = origin.z + candidate * direction.z;
            if (candidate >= 0.0F && x * x + z * z <= 0.25F)
                nearest = (std::min)(nearest, candidate);
        }
    }
    distance = nearest;
    return nearest < FLT_MAX && std::isfinite(nearest);
}

bool RayCapsule(const Vec3& origin, const Vec3& direction, float& distance)
{
    float nearest = FLT_MAX;
    const float a = direction.x * direction.x + direction.z * direction.z;
    if (a > 1.0e-6F) {
        const float b = origin.x * direction.x + origin.z * direction.z;
        const float c = origin.x * origin.x + origin.z * origin.z - 0.25F;
        const float discriminant = b * b - a * c;
        if (discriminant >= 0.0F) {
            const float first = (-b - std::sqrt(discriminant)) / a;
            const float second = (-b + std::sqrt(discriminant)) / a;
            const float firstY = origin.y + first * direction.y;
            const float secondY = origin.y + second * direction.y;
            if (first >= 0.0F && firstY >= -0.5F && firstY <= 0.5F)
                nearest = first;
            else if (second >= 0.0F && secondY >= -0.5F && secondY <= 0.5F)
                nearest = second;
        }
    }
    float capHit = 0.0F;
    if (RaySphere(origin, direction, {0.0F, -0.5F, 0.0F}, 0.5F, capHit))
        nearest = (std::min)(nearest, capHit);
    if (RaySphere(origin, direction, {0.0F, 0.5F, 0.0F}, 0.5F, capHit))
        nearest = (std::min)(nearest, capHit);
    distance = nearest;
    return nearest < FLT_MAX && std::isfinite(nearest);
}

} // namespace eg
