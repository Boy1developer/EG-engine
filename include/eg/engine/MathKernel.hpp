#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

namespace eg {

// One numeric kernel for the event system: the single implementation of
// every arithmetic and math function used by constant folding, the run-time
// evaluator and the editor analysis. Header-only, no allocation.
//
// Invariant: an operation returns either a finite number or NaN. Infinity is
// converted to NaN at its source (Finite), NaN propagates through every
// function (including min/max/sign/clamp), and domain violations return NaN.
// Callers decide what NaN means: a compile error, a warning, or a skipped
// action/condition.

inline constexpr float kDivisionEpsilon = 1.0e-12F; // |divisor| below this is "zero"
inline constexpr float kDomainTolerance = 1.0e-6F;  // asin/acos rounding slack
inline constexpr float kMinimumScale = 1.0e-6F;     // |scale| below this is degenerate

inline float QuietNaN() { return std::numeric_limits<float>::quiet_NaN(); }

inline bool IsValid(const float value) { return std::isfinite(value); }

// The only way an infinity may leave an operation: it becomes NaN.
inline float Finite(const float result) { return std::isfinite(result) ? result : QuietNaN(); }

// std::min/max/sign swallow NaN depending on the argument order; these never.
// A non-finite operand (possible only from a hostile reader) is invalid too.
inline float MinNaN(const float a, const float b)
{
    if (!std::isfinite(a) || !std::isfinite(b))
        return QuietNaN();
    return (std::min)(a, b);
}

inline float MaxNaN(const float a, const float b)
{
    if (!std::isfinite(a) || !std::isfinite(b))
        return QuietNaN();
    return (std::max)(a, b);
}

inline float SignNaN(const float value)
{
    if (!std::isfinite(value))
        return QuietNaN();
    return static_cast<float>((value > 0.0F) - (value < 0.0F));
}

namespace detail {

inline constexpr float kPi = 3.14159265358979323846F;
inline constexpr float kDegreesToRadians = kPi / 180.0F;
inline constexpr float kRadiansToDegrees = 180.0F / kPi;

// Degrees mapped to [-180, 180]. Exact at multiples of 90 for every finite
// input: small angles use plain arithmetic (cheap), large ones fmod (exact).
inline float ReduceDegrees(const float degrees)
{
    if (!std::isfinite(degrees))
        return QuietNaN();
    if (degrees >= -180.0F && degrees <= 180.0F)
        return degrees; // the common case: already reduced, exactly
    float reduced = 0.0F;
    if (std::abs(degrees) < 1.0e5F) {
        reduced = degrees - 360.0F * std::floor((degrees + 180.0F) / 360.0F);
    } else {
        reduced = std::fmod(degrees, 360.0F);
        if (reduced > 180.0F)
            reduced -= 360.0F;
        else if (reduced < -180.0F)
            reduced += 360.0F;
    }
    return reduced;
}

inline bool IsCardinal(const float reduced, const float degrees)
{
    return reduced == degrees;
}

} // namespace detail

// Exact at cardinal angles (0, +/-90, +/-180 after reduction) so that
// cos(90) is exactly 0 and can never compare as negative.
inline float SinDeg(const float degrees)
{
    const float reduced = detail::ReduceDegrees(degrees);
    if (std::isnan(reduced))
        return QuietNaN();
    if (detail::IsCardinal(reduced, 0.0F) || detail::IsCardinal(reduced, 180.0F) ||
        detail::IsCardinal(reduced, -180.0F))
        return 0.0F;
    if (detail::IsCardinal(reduced, 90.0F))
        return 1.0F;
    if (detail::IsCardinal(reduced, -90.0F))
        return -1.0F;
    return std::sin(reduced * detail::kDegreesToRadians);
}

inline float CosDeg(const float degrees)
{
    const float reduced = detail::ReduceDegrees(degrees);
    if (std::isnan(reduced))
        return QuietNaN();
    if (detail::IsCardinal(reduced, 0.0F))
        return 1.0F;
    if (detail::IsCardinal(reduced, 180.0F) || detail::IsCardinal(reduced, -180.0F))
        return -1.0F;
    if (detail::IsCardinal(reduced, 90.0F) || detail::IsCardinal(reduced, -90.0F))
        return 0.0F;
    return std::cos(reduced * detail::kDegreesToRadians);
}

// Undefined at 90 + 180k.
inline float TanDeg(const float degrees)
{
    const float reduced = detail::ReduceDegrees(degrees);
    if (std::isnan(reduced))
        return QuietNaN();
    if (detail::IsCardinal(reduced, 0.0F) || detail::IsCardinal(reduced, 180.0F) ||
        detail::IsCardinal(reduced, -180.0F))
        return 0.0F;
    if (detail::IsCardinal(reduced, 90.0F) || detail::IsCardinal(reduced, -90.0F))
        return QuietNaN();
    return std::tan(reduced * detail::kDegreesToRadians);
}

// Strict [-1, 1] with rounding slack only.
inline float AsinDeg(const float value)
{
    if (std::isnan(value))
        return QuietNaN();
    const float magnitude = std::abs(value);
    if (magnitude <= 1.0F)
        return std::asin(value) * detail::kRadiansToDegrees;
    if (magnitude <= 1.0F + kDomainTolerance)
        return value > 0.0F ? 90.0F : -90.0F;
    return QuietNaN();
}

inline float AcosDeg(const float value)
{
    if (std::isnan(value))
        return QuietNaN();
    const float magnitude = std::abs(value);
    if (magnitude <= 1.0F)
        return std::acos(value) * detail::kRadiansToDegrees;
    if (magnitude <= 1.0F + kDomainTolerance)
        return value > 0.0F ? 0.0F : 180.0F;
    return QuietNaN();
}

inline float AtanDeg(const float value)
{
    if (!std::isfinite(value))
        return QuietNaN();
    return std::atan(value) * detail::kRadiansToDegrees;
}

// Undefined for (0, 0).
inline float Atan2Deg(const float y, const float x)
{
    if (!std::isfinite(y) || !std::isfinite(x) || (y == 0.0F && x == 0.0F))
        return QuietNaN();
    return std::atan2(y, x) * detail::kRadiansToDegrees;
}

inline float SqrtStrict(const float value)
{
    if (!std::isfinite(value) || value < 0.0F)
        return QuietNaN();
    return std::sqrt(value);
}

inline float LnStrict(const float value)
{
    if (!std::isfinite(value) || !(value > 0.0F))
        return QuietNaN();
    return std::log(value);
}

inline float Log10Strict(const float value)
{
    if (!std::isfinite(value) || !(value > 0.0F))
        return QuietNaN();
    return std::log10(value);
}

inline float ExpStrict(const float value)
{
    if (std::isnan(value))
        return QuietNaN();
    return Finite(std::exp(value));
}

// Domain table: b > 0 always; b == 0 needs e > 0 (or e == 0, which is 1);
// b < 0 needs an integer exponent. Overflow becomes NaN.
inline float PowStrict(const float base, const float exponent)
{
    if (!std::isfinite(base) || !std::isfinite(exponent))
        return QuietNaN();
    if (base > 0.0F)
        return Finite(std::pow(base, exponent));
    if (base == 0.0F) {
        if (exponent > 0.0F)
            return 0.0F;
        if (exponent == 0.0F)
            return 1.0F;
        return QuietNaN();
    }
    if (!std::isfinite(exponent) || exponent != std::floor(exponent))
        return QuietNaN();
    return Finite(std::pow(base, exponent));
}

inline float DivStrict(const float numerator, const float denominator)
{
    if (!std::isfinite(numerator) || !std::isfinite(denominator))
        return QuietNaN();
    if (!(std::abs(denominator) >= kDivisionEpsilon))
        return QuietNaN();
    return Finite(numerator / denominator);
}

inline float ModStrict(const float numerator, const float denominator)
{
    if (!std::isfinite(numerator) || !std::isfinite(denominator))
        return QuietNaN();
    if (!(std::abs(denominator) >= kDivisionEpsilon))
        return QuietNaN();
    return Finite(std::fmod(numerator, denominator));
}

inline float AddStrict(const float left, const float right) { return Finite(left + right); }
inline float SubStrict(const float left, const float right) { return Finite(left - right); }
inline float MulStrict(const float left, const float right) { return Finite(left * right); }

} // namespace eg
