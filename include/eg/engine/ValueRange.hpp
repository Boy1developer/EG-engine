#pragma once

#include <eg/engine/EventSheet.hpp>
#include <eg/engine/MathKernel.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace eg {

// Interval of values a sub-expression can produce. Used only at compile and
// edit time (never per tick). Bounds are always finite: +/-FLT_MAX means
// "unbounded". Every operation returns a superset of the real result range,
// which is what makes the analysis sound: a value that can be produced is
// always inside the reported range.

struct ValueRange {
    float lo = -(std::numeric_limits<float>::max)();
    float hi = (std::numeric_limits<float>::max)();

    static ValueRange Point(const float value) { return {value, value}; }
    static ValueRange Unbounded() { return {}; }
    static ValueRange Between(const float first, const float second)
    {
        return {(std::min)(first, second), (std::max)(first, second)};
    }

    bool IsPoint() const { return lo == hi; }
    bool Contains(const float value) const { return value >= lo && value <= hi; }
    bool ContainsZero() const { return Contains(0.0F); }
    bool ContainsNearZero(const float epsilon) const { return hi >= -epsilon && lo <= epsilon; }
};

// Clamps to finite bounds (a NaN intermediate becomes 0, the analysis never
// produces NaN inside a range).
inline float SaturateRangeValue(const float value)
{
    if (std::isnan(value))
        return 0.0F;
    constexpr float kMax = (std::numeric_limits<float>::max)();
    return (std::max)(-kMax, (std::min)(kMax, value));
}

inline ValueRange AddRange(const ValueRange& a, const ValueRange& b)
{
    return {SaturateRangeValue(a.lo + b.lo), SaturateRangeValue(a.hi + b.hi)};
}

inline ValueRange SubRange(const ValueRange& a, const ValueRange& b)
{
    return {SaturateRangeValue(a.lo - b.hi), SaturateRangeValue(a.hi - b.lo)};
}

inline ValueRange MulRange(const ValueRange& a, const ValueRange& b)
{
    const float p1 = SaturateRangeValue(a.lo * b.lo);
    const float p2 = SaturateRangeValue(a.lo * b.hi);
    const float p3 = SaturateRangeValue(a.hi * b.lo);
    const float p4 = SaturateRangeValue(a.hi * b.hi);
    return {(std::min)((std::min)(p1, p2), (std::min)(p3, p4)),
            (std::max)((std::max)(p1, p2), (std::max)(p3, p4))};
}

inline ValueRange DivRange(const ValueRange& a, const ValueRange& b)
{
    if (b.ContainsNearZero(kDivisionEpsilon))
        return ValueRange::Unbounded();
    const float q1 = SaturateRangeValue(a.lo / b.lo);
    const float q2 = SaturateRangeValue(a.lo / b.hi);
    const float q3 = SaturateRangeValue(a.hi / b.lo);
    const float q4 = SaturateRangeValue(a.hi / b.hi);
    return {(std::min)((std::min)(q1, q2), (std::min)(q3, q4)),
            (std::max)((std::max)(q1, q2), (std::max)(q3, q4))};
}

inline ValueRange NegateRange(const ValueRange& value)
{
    return {-value.hi, -value.lo};
}

inline ValueRange AbsRange(const ValueRange& value)
{
    if (value.lo >= 0.0F)
        return value;
    if (value.hi <= 0.0F)
        return {-value.hi, -value.lo};
    return {0.0F, (std::max)(-value.lo, value.hi)};
}

inline ValueRange MinRange(const ValueRange& a, const ValueRange& b)
{
    return {(std::min)(a.lo, b.lo), (std::min)(a.hi, b.hi)};
}

inline ValueRange MaxRange(const ValueRange& a, const ValueRange& b)
{
    return {(std::max)(a.lo, b.lo), (std::max)(a.hi, b.hi)};
}

inline ValueRange UnionRange(const ValueRange& a, const ValueRange& b)
{
    return {(std::min)(a.lo, b.lo), (std::max)(a.hi, b.hi)};
}

// Range of an object property as an expression reads it. Sizes are never
// negative and rotations read wrapped; everything else is unbounded.
inline ValueRange PropertyRange(const ObjectProperty property)
{
    switch (property) {
    case ObjectProperty::Width:
    case ObjectProperty::Height:
    case ObjectProperty::Depth:
        return {0.0F, (std::numeric_limits<float>::max)()};
    case ObjectProperty::RotationX:
    case ObjectProperty::RotationY:
    case ObjectProperty::RotationZ:
        return {-180.0F, 180.0F};
    case ObjectProperty::Opacity:
    case ObjectProperty::AlphaCutoff:
    case ObjectProperty::Transmission:
        return {0.0F, 1.0F};
    case ObjectProperty::LightIntensity:
        return {0.0F, 16.0F};
    case ObjectProperty::LightColorR:
    case ObjectProperty::LightColorG:
    case ObjectProperty::LightColorB:
    case ObjectProperty::LightShadowStrength:
        return {0.0F, 1.0F};
    case ObjectProperty::LightShadowBias:
        return {0.0F, 0.1F};
    default: return ValueRange::Unbounded();
    }
}

} // namespace eg
