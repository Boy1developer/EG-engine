#pragma once

#include <eg/engine/EventSheet.hpp>
#include <eg/engine/MathKernel.hpp>
#include <eg/engine/Vec3.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace eg {

// One numeric policy for the event system. Every value that flows from an
// expression into a condition or a transform goes through these helpers, so
// invalid values are rejected in one place instead of being written and
// recovered from later.

// Largest magnitude an action may write into a transform component.
inline constexpr float kMaximumTransformValue = 1.0e7F;

inline bool IsFiniteValue(const float value)
{
    return std::isfinite(value);
}

// Clamps without std::clamp: reversed bounds are swapped (std::clamp with
// lo > hi is undefined behavior) and any non-finite argument returns NaN.
inline float SafeClamp(const float value, const float low, const float high)
{
    if (!std::isfinite(value) || !std::isfinite(low) || !std::isfinite(high))
        return std::numeric_limits<float>::quiet_NaN();
    const float minimum = (std::min)(low, high);
    const float maximum = (std::max)(low, high);
    if (value < minimum)
        return minimum;
    if (value > maximum)
        return maximum;
    return value;
}

// Tolerance-based equality used by = and !=.
inline bool NearlyEqual(const float left, const float right)
{
    const float largest = (std::max)(std::abs(left), std::abs(right));
    const float scale = largest > 1.0F ? largest : 1.0F;
    return std::abs(left - right) <= 1.0e-5F * scale;
}

// A non-finite operand never satisfies a comparison, not even NotEqual: an
// invalid value cannot make a condition true.
inline bool Compare(const float left, const CompareOp op, const float right)
{
    if (!std::isfinite(left) || !std::isfinite(right))
        return false;
    switch (op) {
    case CompareOp::Equal: return NearlyEqual(left, right);
    case CompareOp::NotEqual: return !NearlyEqual(left, right);
    case CompareOp::Less: return left < right;
    case CompareOp::Greater: return left > right;
    case CompareOp::LessEqual: return left <= right;
    case CompareOp::GreaterEqual: return left >= right;
    default: return false;
    }
}

// False for a near-zero divisor or a non-finite quotient; the caller skips
// the action and reports it.
inline bool SafeDivide(const float numerator, const float denominator, float& result)
{
    if (!(std::abs(denominator) >= kDivisionEpsilon))
        return false;
    const float quotient = numerator / denominator;
    if (!std::isfinite(quotient))
        return false;
    result = quotient;
    return true;
}

// The only way an action may write a transform value: finite and within the
// supported magnitude, otherwise nothing is written.
inline bool CheckedWrite(float& target, const float value)
{
    if (!std::isfinite(value) || std::abs(value) > kMaximumTransformValue)
        return false;
    target = value;
    return true;
}

inline bool CheckedWrite(Vec3& target, const Vec3& value)
{
    if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z) ||
        std::abs(value.x) > kMaximumTransformValue ||
        std::abs(value.y) > kMaximumTransformValue ||
        std::abs(value.z) > kMaximumTransformValue)
        return false;
    target = value;
    return true;
}

// Applies a modify operator to one value. A divide by zero (or a non-finite
// quotient) yields NaN so the caller rejects the write instead of storing it.
inline float ApplyModify(const float current, const ModifyOp modify, const float value)
{
    switch (modify) {
    case ModifyOp::Set: return value;
    case ModifyOp::Add: return current + value;
    case ModifyOp::Subtract: return current - value;
    case ModifyOp::Multiply: return current * value;
    case ModifyOp::Divide: {
        float result = 0.0F;
        return SafeDivide(current, value, result)
            ? result
            : std::numeric_limits<float>::quiet_NaN();
    }
    default: return current;
    }
}

// Tween easing, t in [0, 1]: polynomials only (no pow/sin), deterministic.
inline float EasingFloat(const std::uint8_t easing, const float t)
{
    const float clamped = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
    switch (easing) {
    case 1: return clamped * clamped * (3.0F - 2.0F * clamped); // smooth step
    case 2: return clamped * clamped; // ease in
    case 3: return clamped * (2.0F - clamped); // ease out
    default: return clamped; // linear
    }
}

} // namespace eg
