#include <eg/engine/Expression.hpp>

#include <eg/engine/AngleMath.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/MathKernel.hpp>
#include <eg/engine/Scene.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>

namespace eg {

namespace {

constexpr std::uint64_t kDefaultRandomSeed = 0x9e3779b97f4a7c15ULL;

bool IsDigit(const char c) { return c >= '0' && c <= '9'; }
bool IsIdentifierStart(const char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool IsIdentifierChar(const char c) { return IsIdentifierStart(c) || IsDigit(c); }

bool EqualsIgnoreCase(const std::string_view left, const std::string_view right)
{
    if (left.size() != right.size())
        return false;
    for (std::size_t index = 0; index < left.size(); ++index) {
        const char a = left[index] >= 'A' && left[index] <= 'Z' ? static_cast<char>(left[index] + 32) : left[index];
        const char b = right[index] >= 'A' && right[index] <= 'Z' ? static_cast<char>(right[index] + 32) : right[index];
        if (a != b)
            return false;
    }
    return true;
}

bool StartsWithIgnoreCase(const std::string_view text, const std::string_view prefix)
{
    if (prefix.size() > text.size())
        return false;
    return EqualsIgnoreCase(text.substr(0, prefix.size()), prefix);
}

// Keeps the closest related candidate (prefix match either way) for
// "did you mean" hints.
void ConsiderSuggestion(const std::string_view input, const std::string_view candidate,
                        std::string& suggestion, std::size_t& bestDifference)
{
    if (!StartsWithIgnoreCase(candidate, input) && !StartsWithIgnoreCase(input, candidate))
        return;
    const std::size_t difference = candidate.size() > input.size()
        ? candidate.size() - input.size()
        : input.size() - candidate.size();
    if (difference < bestDifference) {
        bestDifference = difference;
        suggestion = std::string(candidate);
    }
}

std::string ToLower(const std::string_view text)
{
    std::string result(text);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + 32);
    }
    return result;
}

struct FunctionInfo {
    std::string_view name;
    ExprFunction function;
    std::uint8_t arity;
};

constexpr std::array kFunctions{
    FunctionInfo{"abs", ExprFunction::Abs, 1},
    FunctionInfo{"sign", ExprFunction::Sign, 1},
    FunctionInfo{"sqrt", ExprFunction::Sqrt, 1},
    FunctionInfo{"pow", ExprFunction::Pow, 2},
    FunctionInfo{"exp", ExprFunction::Exp, 1},
    FunctionInfo{"ln", ExprFunction::Ln, 1},
    FunctionInfo{"log10", ExprFunction::Log10, 1},
    FunctionInfo{"sin", ExprFunction::Sin, 1},
    FunctionInfo{"cos", ExprFunction::Cos, 1},
    FunctionInfo{"tan", ExprFunction::Tan, 1},
    FunctionInfo{"asin", ExprFunction::Asin, 1},
    FunctionInfo{"acos", ExprFunction::Acos, 1},
    FunctionInfo{"atan", ExprFunction::Atan, 1},
    FunctionInfo{"atan2", ExprFunction::Atan2, 2},
    FunctionInfo{"floor", ExprFunction::Floor, 1},
    FunctionInfo{"ceil", ExprFunction::Ceil, 1},
    FunctionInfo{"round", ExprFunction::Round, 1},
    FunctionInfo{"trunc", ExprFunction::Trunc, 1},
    FunctionInfo{"frac", ExprFunction::Frac, 1},
    FunctionInfo{"min", ExprFunction::Min, 2},
    FunctionInfo{"max", ExprFunction::Max, 2},
    FunctionInfo{"clamp", ExprFunction::Clamp, 3},
    FunctionInfo{"lerp", ExprFunction::Lerp, 3},
    FunctionInfo{"mod", ExprFunction::Mod, 2},
    FunctionInfo{"deg", ExprFunction::Deg, 1},
    FunctionInfo{"rad", ExprFunction::Rad, 1},
    FunctionInfo{"wrap180", ExprFunction::Wrap180, 1},
    FunctionInfo{"wrap360", ExprFunction::Wrap360, 1},
    FunctionInfo{"anglediff", ExprFunction::AngleDiff, 2},
    FunctionInfo{"anglelerp", ExprFunction::AngleLerp, 3},
    FunctionInfo{"azimuth", ExprFunction::Azimuth, 2},
    FunctionInfo{"elevation", ExprFunction::Elevation, 3},
};

const FunctionInfo* FindFunction(const std::string_view name)
{
    const auto found = std::find_if(kFunctions.begin(), kFunctions.end(),
                                   [name](const FunctionInfo& info) { return info.name == name; });
    return found == kFunctions.end() ? nullptr : &*found;
}

// Numeric scene functions: handled by ParseSceneCall, never in kFunctions
// (their argument is a scene name, not a number).
struct SceneFunctionInfo {
    std::string_view name; // lower-case
    SceneQuery query;
    bool takesArgument;
};

constexpr std::array kSceneFunctions{
    SceneFunctionInfo{"sceneloadingprogress", SceneQuery::LoadingProgress, true},
    SceneFunctionInfo{"scenepreloaded", SceneQuery::Preloaded, true},
    SceneFunctionInfo{"sceneexists", SceneQuery::Exists, true},
    SceneFunctionInfo{"isscenepaused", SceneQuery::Paused, true},
    SceneFunctionInfo{"sceneindex", SceneQuery::Index, true},
    SceneFunctionInfo{"scenecount", SceneQuery::Count, false},
    SceneFunctionInfo{"scenestackdepth", SceneQuery::StackDepth, false},
};

const SceneFunctionInfo* FindSceneFunction(const std::string_view lowered)
{
    const auto found = std::find_if(kSceneFunctions.begin(), kSceneFunctions.end(),
                                    [lowered](const SceneFunctionInfo& info) {
                                        return info.name == lowered;
                                    });
    return found == kSceneFunctions.end() ? nullptr : &*found;
}

struct PropertyName {
    std::string_view name;
    ObjectProperty property;
};

constexpr std::array kExpressionProperties{
    PropertyName{"X", ObjectProperty::PositionX},
    PropertyName{"Y", ObjectProperty::PositionY},
    PropertyName{"Z", ObjectProperty::PositionZ},
    PropertyName{"CenterX", ObjectProperty::CenterX},
    PropertyName{"CenterY", ObjectProperty::CenterY},
    PropertyName{"CenterZ", ObjectProperty::CenterZ},
    PropertyName{"BoundsLeft", ObjectProperty::BoundsLeft},
    PropertyName{"BoundsRight", ObjectProperty::BoundsRight},
    PropertyName{"BoundsBottom", ObjectProperty::BoundsBottom},
    PropertyName{"BoundsTop", ObjectProperty::BoundsTop},
    PropertyName{"BoundsBack", ObjectProperty::BoundsBack},
    PropertyName{"BoundsFront", ObjectProperty::BoundsFront},
    PropertyName{"Width", ObjectProperty::Width},
    PropertyName{"Height", ObjectProperty::Height},
    PropertyName{"Depth", ObjectProperty::Depth},
    PropertyName{"Scale", ObjectProperty::Scale},
    PropertyName{"ScaleX", ObjectProperty::ScaleX},
    PropertyName{"ScaleY", ObjectProperty::ScaleY},
    PropertyName{"ScaleZ", ObjectProperty::ScaleZ},
    PropertyName{"Pitch", ObjectProperty::RotationX},
    PropertyName{"Yaw", ObjectProperty::RotationY},
    PropertyName{"Roll", ObjectProperty::RotationZ},
    PropertyName{"LightIntensity", ObjectProperty::LightIntensity},
    PropertyName{"LightColorR", ObjectProperty::LightColorR},
    PropertyName{"LightColorG", ObjectProperty::LightColorG},
    PropertyName{"LightColorB", ObjectProperty::LightColorB},
    PropertyName{"LightShadowStrength", ObjectProperty::LightShadowStrength},
    PropertyName{"LightShadowBias", ObjectProperty::LightShadowBias},
};

std::optional<ObjectProperty> PropertyFromName(const std::string_view name)
{
    for (const PropertyName& entry : kExpressionProperties) {
        if (EqualsIgnoreCase(entry.name, name))
            return entry.property;
    }
    // Also accept the stable file-format names (position_y, bounds_left, ...).
    return ObjectPropertyFromString(name);
}

float ApplyBinary(const ExprOpCode opcode, const float left, const float right)
{
    switch (opcode) {
    case ExprOpCode::Add: return AddStrict(left, right);
    case ExprOpCode::Subtract: return SubStrict(left, right);
    case ExprOpCode::Multiply: return MulStrict(left, right);
    case ExprOpCode::Divide: return DivStrict(left, right);
    case ExprOpCode::Modulo: return ModStrict(left, right);
    case ExprOpCode::Power: return PowStrict(left, right);
    default: return 0.0F;
    }
}

float ApplyFunction(const ExprFunction function, const float* args)
{
    switch (function) {
    case ExprFunction::Abs: return Finite(std::abs(args[0]));
    case ExprFunction::Sign: return SignNaN(args[0]);
    case ExprFunction::Sqrt: return SqrtStrict(args[0]);
    case ExprFunction::Pow: return PowStrict(args[0], args[1]);
    case ExprFunction::Exp: return ExpStrict(args[0]);
    case ExprFunction::Ln: return LnStrict(args[0]);
    case ExprFunction::Log10: return Log10Strict(args[0]);
    case ExprFunction::Sin: return SinDeg(args[0]);
    case ExprFunction::Cos: return CosDeg(args[0]);
    case ExprFunction::Tan: return TanDeg(args[0]);
    case ExprFunction::Asin: return AsinDeg(args[0]);
    case ExprFunction::Acos: return AcosDeg(args[0]);
    case ExprFunction::Atan: return AtanDeg(args[0]);
    case ExprFunction::Atan2: return Atan2Deg(args[0], args[1]);
    case ExprFunction::Floor: return Finite(std::floor(args[0]));
    case ExprFunction::Ceil: return Finite(std::ceil(args[0]));
    case ExprFunction::Round: return Finite(std::round(args[0]));
    case ExprFunction::Trunc: return Finite(std::trunc(args[0]));
    case ExprFunction::Frac: return Finite(args[0] - std::trunc(args[0]));
    case ExprFunction::Min: return MinNaN(args[0], args[1]);
    case ExprFunction::Max: return MaxNaN(args[0], args[1]);
    case ExprFunction::Clamp: return SafeClamp(args[0], args[1], args[2]);
    case ExprFunction::Lerp: return Finite(args[0] + (args[1] - args[0]) * args[2]);
    case ExprFunction::Mod: return ModStrict(args[0], args[1]);
    case ExprFunction::Deg: return Finite(args[0] * detail::kRadiansToDegrees);
    case ExprFunction::Rad: return Finite(args[0] * detail::kDegreesToRadians);
    case ExprFunction::Wrap180: return Finite(WrapDegrees180(args[0]));
    case ExprFunction::Wrap360: return Finite(WrapDegrees360(args[0]));
    case ExprFunction::AngleDiff: return Finite(ShortestAngleDelta(args[0], args[1]));
    case ExprFunction::AngleLerp:
        return Finite(WrapDegrees180(args[0] + ShortestAngleDelta(args[0], args[1]) * args[2]));
    case ExprFunction::Azimuth: return Atan2Deg(args[1], args[0]);
    case ExprFunction::Elevation:
        if (!std::isfinite(args[0]) || !std::isfinite(args[1]) || !std::isfinite(args[2]))
            return QuietNaN();
        return Atan2Deg(args[1], std::hypot(args[0], args[2]));
    default: return 0.0F;
    }
}

// One plain sentence per folded-invalid case; "NaN" and "Infinity" never
// appear in text the user can see.
const char* ConstantErrorMessage(const ExprOpCode opcode, const float left, const float right)
{
    switch (opcode) {
    case ExprOpCode::Divide:
        return std::abs(right) < kDivisionEpsilon ? "Division by zero"
                                                  : "The result is too large";
    case ExprOpCode::Modulo: return "Division by zero";
    case ExprOpCode::Power:
        if (left == 0.0F && right < 0.0F)
            return "Zero cannot be raised to a negative power";
        if (left < 0.0F && right != std::floor(right))
            return "A negative number cannot be raised to a fractional power";
        return "The result is too large";
    default: return "The result is too large";
    }
}

const char* ConstantErrorMessage(const ExprFunction function)
{
    switch (function) {
    case ExprFunction::Sqrt: return "Square root of a negative number";
    case ExprFunction::Ln:
    case ExprFunction::Log10: return "Logarithm of zero or a negative number";
    case ExprFunction::Asin:
    case ExprFunction::Acos: return "asin/acos needs a value between -1 and 1";
    case ExprFunction::Tan: return "tan is undefined at 90 degrees";
    case ExprFunction::Pow:
        return "Invalid power (negative base with a fractional exponent, or zero to a "
               "negative power)";
    case ExprFunction::Exp: return "The result is too large";
    case ExprFunction::Atan2: return "atan2(0, 0) is undefined";
    case ExprFunction::Azimuth:
        return "The azimuth is undefined for a straight up or down direction";
    case ExprFunction::Elevation: return "The direction has no length";
    default: return "Invalid math result";
    }
}

enum class DomainStatus : std::uint8_t { Valid, Warning, Error };

DomainStatus ClassifyDomain(const ValueRange& range, const float minimum, const float maximum)
{
    if (range.hi < minimum || range.lo > maximum)
        return DomainStatus::Error;
    if (range.lo < minimum || range.hi > maximum)
        return DomainStatus::Warning;
    return DomainStatus::Valid;
}

bool RangeTouchesTanPole(const ValueRange& range)
{
    if (range.hi - range.lo >= 180.0F)
        return true;
    const float first = 90.0F + 180.0F * std::ceil((range.lo - 90.0F) / 180.0F);
    return first <= range.hi;
}

// Conservative overflow estimate for base ^ exponent: the largest
// log10 magnitude over the corners of both ranges. 38.2 is just above
// log10(FLT_MAX).
bool PowerCanOverflow(const ValueRange& base, const ValueRange& exponent)
{
    const float magnitudes[2] = {(std::max)(std::abs(base.lo), 1.0e-30F),
                                 (std::max)(std::abs(base.hi), 1.0e-30F)};
    float worst = 0.0F;
    for (const float magnitude : magnitudes) {
        const float logarithm = std::log10(magnitude);
        worst = (std::max)(worst, exponent.hi * logarithm);
        worst = (std::max)(worst, exponent.lo * logarithm);
    }
    return worst > 38.2F;
}

namespace analysis_text {

constexpr std::string_view kDivisionByZero = "Division by zero.";
constexpr std::string_view kDivisorCanBeZero =
    "The divisor can be zero; the action is skipped on those ticks.";
constexpr std::string_view kSqrtNegative = "Square root of a negative number.";
constexpr std::string_view kSqrtCanBeNegative = "The value can be negative.";
constexpr std::string_view kLogNonPositive = "Logarithm of zero or a negative number.";
constexpr std::string_view kLogCanBeNonPositive = "The value can be zero or negative.";
constexpr std::string_view kAsinDomain = "asin/acos needs a value between -1 and 1.";
constexpr std::string_view kTanUndefined = "tan is undefined at 90 degrees.";
constexpr std::string_view kTanMayBeUndefined = "tan can be undefined at 90 + 180k degrees.";
constexpr std::string_view kPowerInvalid =
    "Invalid power (negative base with a fractional exponent, or zero to a negative power).";
constexpr std::string_view kPowerMayBeInvalid = "The power can be invalid for some values.";
constexpr std::string_view kExpTooLarge = "The result is too large.";
constexpr std::string_view kExpMayBeTooLarge = "The result can be too large.";
constexpr std::string_view kAtan2Undefined = "atan2(0, 0) is undefined.";
constexpr std::string_view kAtan2MayBeUndefined =
    "atan2 can be undefined when both values are zero.";
constexpr std::string_view kAzimuthUndefined =
    "The azimuth is undefined for a straight up or down direction.";
constexpr std::string_view kAzimuthMayBeUndefined =
    "The azimuth can be undefined when the horizontal direction is zero.";
constexpr std::string_view kElevationUndefined = "The direction has no length.";
constexpr std::string_view kElevationMayBeUndefined = "The direction can have no length.";

} // namespace analysis_text

// Range of a function result: always a superset of the real values.
ValueRange FunctionRange(const ExprFunction function, const ValueRange* args)
{
    constexpr float kMax = (std::numeric_limits<float>::max)();
    const float tiny = std::numeric_limits<float>::denorm_min();
    switch (function) {
    case ExprFunction::Abs: return AbsRange(args[0]);
    case ExprFunction::Sign: return {-1.0F, 1.0F};
    case ExprFunction::Sqrt:
        return args[0].hi < 0.0F
            ? ValueRange::Unbounded()
            : ValueRange{0.0F, std::sqrt((std::max)(args[0].hi, 0.0F))};
    case ExprFunction::Pow:
        return args[0].lo >= 0.0F && args[1].lo >= 0.0F ? ValueRange{0.0F, kMax}
                                                        : ValueRange::Unbounded();
    case ExprFunction::Exp:
        return {SaturateRangeValue(std::exp(args[0].lo)),
                SaturateRangeValue(std::exp(args[0].hi))};
    case ExprFunction::Ln:
        return args[0].hi <= 0.0F
            ? ValueRange::Unbounded()
            : ValueRange{std::log((std::max)(args[0].lo, tiny)), std::log(args[0].hi)};
    case ExprFunction::Log10:
        return args[0].hi <= 0.0F
            ? ValueRange::Unbounded()
            : ValueRange{std::log10((std::max)(args[0].lo, tiny)), std::log10(args[0].hi)};
    case ExprFunction::Sin:
    case ExprFunction::Cos: return {-1.0F, 1.0F};
    case ExprFunction::Tan: return ValueRange::Unbounded();
    case ExprFunction::Asin: return {-90.0F, 90.0F};
    case ExprFunction::Acos: return {0.0F, 180.0F};
    case ExprFunction::Atan: return {-90.0F, 90.0F};
    case ExprFunction::Atan2: return {-180.0F, 180.0F};
    case ExprFunction::Floor: return {std::floor(args[0].lo), std::floor(args[0].hi)};
    case ExprFunction::Ceil: return {std::ceil(args[0].lo), std::ceil(args[0].hi)};
    case ExprFunction::Round: return {std::round(args[0].lo), std::round(args[0].hi)};
    case ExprFunction::Trunc: return {std::trunc(args[0].lo), std::trunc(args[0].hi)};
    case ExprFunction::Frac: return {-1.0F, 1.0F};
    case ExprFunction::Min: return MinRange(args[0], args[1]);
    case ExprFunction::Max: return MaxRange(args[0], args[1]);
    case ExprFunction::Clamp:
        // clamp(x, a, b) always lands between the two bounds (swapped if
        // reversed), whatever x is.
        return {(std::min)(args[1].lo, args[2].lo), (std::max)(args[1].hi, args[2].hi)};
    case ExprFunction::Lerp:
        return AddRange(args[0], MulRange(SubRange(args[1], args[0]), args[2]));
    case ExprFunction::Mod: {
        if (args[1].ContainsNearZero(kDivisionEpsilon))
            return ValueRange::Unbounded();
        const float magnitude = (std::max)(std::abs(args[1].lo), std::abs(args[1].hi));
        return {-magnitude, magnitude};
    }
    case ExprFunction::Deg: return MulRange(args[0], ValueRange::Point(detail::kRadiansToDegrees));
    case ExprFunction::Rad: return MulRange(args[0], ValueRange::Point(detail::kDegreesToRadians));
    case ExprFunction::Wrap180: return {-180.0F, 180.0F};
    case ExprFunction::Wrap360: return {0.0F, 360.0F};
    case ExprFunction::AngleDiff: return {-180.0F, 180.0F};
    case ExprFunction::AngleLerp: return {-180.0F, 180.0F};
    case ExprFunction::Azimuth: return {-180.0F, 180.0F};
    case ExprFunction::Elevation: return {-90.0F, 90.0F};
    default: return ValueRange::Unbounded();
    }
}

std::uint64_t NextRandom(std::uint64_t& state)
{
    if (state == 0)
        state = kDefaultRandomSeed;
    state ^= state >> 12;
    state ^= state << 25;
    state ^= state >> 27;
    return state * 2685821657736338717ULL;
}

float RandomUnit(std::uint64_t& state)
{
    return static_cast<float>(NextRandom(state) >> 40) * (1.0F / 16777216.0F);
}

class Parser {
public:
    Parser(const std::string_view text, const ExpressionContext& context,
           CompiledExpression& result, ExpressionAnalysis* analysis)
        : m_text(text), m_context(context), m_result(result), m_analysis(analysis)
    {
    }

    bool Parse(ExpressionError& error)
    {
        SkipWhitespace();
        if (!ParseSum())
            return Fail(error);
        SkipWhitespace();
        if (m_position != m_text.size()) {
            SetError("Unexpected character");
            return Fail(error);
        }
        if (m_depth != 1) {
            SetError("Expression is incomplete");
            return Fail(error);
        }
        if (static_cast<std::size_t>(m_maxDepth) > kMaxExpressionStackDepth) {
            SetError("Expression is too deeply nested");
            return Fail(error);
        }
        if (!m_error.empty())
            return Fail(error);
        m_result.isConstant =
            m_result.code.size() == 1 && m_result.code[0].opcode == ExprOpCode::PushConstant;
        if (m_result.isConstant)
            m_result.constantValue = m_result.code[0].constant;
        if (m_analysis != nullptr)
            m_analysis->range = m_ranges.empty() ? ValueRange::Unbounded() : m_ranges.back();
        return true;
    }

private:
    char Peek(const std::size_t offset = 0) const
    {
        const std::size_t at = m_position + offset;
        return at < m_text.size() ? m_text[at] : '\0';
    }

    void SkipWhitespace()
    {
        while (m_position < m_text.size()) {
            const char c = m_text[m_position];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                break;
            ++m_position;
        }
    }

    void SetError(std::string message, const std::size_t column = std::string::npos)
    {
        if (!m_error.empty())
            return;
        m_error = std::move(message);
        m_errorColumn = column == std::string::npos ? m_position + 1 : column;
    }

    bool Fail(ExpressionError& error) const
    {
        error.message = m_error;
        error.column = m_errorColumn;
        return false;
    }

    bool CountNode()
    {
        if (++m_nodeCount > kMaxExpressionNodes) {
            SetError("Expression is too long");
            return false;
        }
        return true;
    }

    void Push(const ExprOp& op, const ValueRange& range)
    {
        m_result.code.push_back(op);
        ++m_depth;
        m_maxDepth = (std::max)(m_maxDepth, m_depth);
        m_ranges.push_back(range);
    }

    ValueRange PopRange()
    {
        // A fold error stops pushing ranges while the parse continues; an
        // empty stack must never be indexed. The compile already failed.
        if (m_ranges.empty())
            return ValueRange::Unbounded();
        const ValueRange range = m_ranges.back();
        m_ranges.pop_back();
        return range;
    }

    void Report(const DiagnosticSeverity severity, const std::string_view message)
    {
        if (m_analysis == nullptr || m_analysis->diagnostics.size() >= 16)
            return;
        m_analysis->diagnostics.push_back({severity, std::string(message), m_position + 1});
        if (severity == DiagnosticSeverity::Error && m_error.empty())
            SetError(std::string(message));
    }

    static ValueRange BinaryRange(const ExprOpCode opcode, const ValueRange& left,
                                  const ValueRange& right)
    {
        switch (opcode) {
        case ExprOpCode::Add: return AddRange(left, right);
        case ExprOpCode::Subtract: return SubRange(left, right);
        case ExprOpCode::Multiply: return MulRange(left, right);
        case ExprOpCode::Divide: return DivRange(left, right);
        case ExprOpCode::Modulo: {
            if (right.ContainsNearZero(kDivisionEpsilon))
                return ValueRange::Unbounded();
            const float magnitude = (std::max)(std::abs(right.lo), std::abs(right.hi));
            return {-magnitude, magnitude};
        }
        case ExprOpCode::Power:
            return left.lo >= 0.0F && right.lo >= 0.0F
                ? ValueRange{0.0F, (std::numeric_limits<float>::max)()}
                : ValueRange::Unbounded();
        default: return ValueRange::Unbounded();
        }
    }

    void AnalyzeBinary(const ExprOpCode opcode, const ValueRange& left,
                       const ValueRange& right)
    {
        switch (opcode) {
        case ExprOpCode::Divide:
        case ExprOpCode::Modulo:
            if (right.hi <= kDivisionEpsilon && right.lo >= -kDivisionEpsilon)
                Report(DiagnosticSeverity::Error, analysis_text::kDivisionByZero);
            else if (right.ContainsNearZero(kDivisionEpsilon))
                Report(DiagnosticSeverity::Warning, analysis_text::kDivisorCanBeZero);
            break;
        case ExprOpCode::Power:
            if ((left.hi < 0.0F && right.IsPoint() && right.lo != std::floor(right.lo)) ||
                (left.IsPoint() && left.lo == 0.0F && right.hi < 0.0F))
                Report(DiagnosticSeverity::Error, analysis_text::kPowerInvalid);
            else if ((left.lo < 0.0F && !right.IsPoint()) ||
                     (left.lo < 0.0F && right.lo != std::floor(right.lo)) ||
                     (left.ContainsZero() && right.lo < 0.0F))
                Report(DiagnosticSeverity::Warning, analysis_text::kPowerMayBeInvalid);
            else if ((left.hi > 1.0F && right.hi > 88.7F) ||
                     (left.lo < 1.0F && right.lo < -88.7F) ||
                     PowerCanOverflow(left, right))
                Report(DiagnosticSeverity::Warning, analysis_text::kExpMayBeTooLarge);
            break;
        default: break;
        }
    }

    void AnalyzeFunction(const ExprFunction function, const ValueRange* args)
    {
        switch (function) {
        case ExprFunction::Sqrt: {
            const DomainStatus status =
                ClassifyDomain(args[0], 0.0F, (std::numeric_limits<float>::max)());
            if (status == DomainStatus::Error)
                Report(DiagnosticSeverity::Error, analysis_text::kSqrtNegative);
            else if (status == DomainStatus::Warning)
                Report(DiagnosticSeverity::Warning, analysis_text::kSqrtCanBeNegative);
            break;
        }
        case ExprFunction::Ln:
        case ExprFunction::Log10:
            if (args[0].hi <= 0.0F)
                Report(DiagnosticSeverity::Error, analysis_text::kLogNonPositive);
            else if (args[0].lo <= 0.0F)
                Report(DiagnosticSeverity::Warning, analysis_text::kLogCanBeNonPositive);
            break;
        case ExprFunction::Asin:
        case ExprFunction::Acos: {
            const float tolerance = 1.0F + kDomainTolerance;
            if (args[0].hi < -tolerance || args[0].lo > tolerance)
                Report(DiagnosticSeverity::Error, analysis_text::kAsinDomain);
            else if (args[0].lo < -1.0F || args[0].hi > 1.0F)
                Report(DiagnosticSeverity::Warning, analysis_text::kAsinDomain);
            break;
        }
        case ExprFunction::Tan:
            if (args[0].IsPoint() && std::isnan(TanDeg(args[0].lo)))
                Report(DiagnosticSeverity::Error, analysis_text::kTanUndefined);
            else if (RangeTouchesTanPole(args[0]))
                Report(DiagnosticSeverity::Warning, analysis_text::kTanMayBeUndefined);
            break;
        case ExprFunction::Pow:
            if ((args[0].hi < 0.0F && args[1].IsPoint() &&
                 args[1].lo != std::floor(args[1].lo)) ||
                (args[0].IsPoint() && args[0].lo == 0.0F && args[1].hi < 0.0F))
                Report(DiagnosticSeverity::Error, analysis_text::kPowerInvalid);
            else if ((args[0].lo < 0.0F && !args[1].IsPoint()) ||
                     (args[0].lo < 0.0F && args[1].lo != std::floor(args[1].lo)) ||
                     (args[0].ContainsZero() && args[1].lo < 0.0F))
                Report(DiagnosticSeverity::Warning, analysis_text::kPowerMayBeInvalid);
            else if ((args[0].hi > 1.0F && args[1].hi > 88.7F) ||
                     (args[0].lo < 1.0F && args[1].lo < -88.7F) ||
                     PowerCanOverflow(args[0], args[1]))
                Report(DiagnosticSeverity::Warning, analysis_text::kExpMayBeTooLarge);
            break;
        case ExprFunction::Mod:
            if (args[1].hi <= kDivisionEpsilon && args[1].lo >= -kDivisionEpsilon)
                Report(DiagnosticSeverity::Error, analysis_text::kDivisionByZero);
            else if (args[1].ContainsNearZero(kDivisionEpsilon))
                Report(DiagnosticSeverity::Warning, analysis_text::kDivisorCanBeZero);
            break;
        case ExprFunction::Exp:
            if (args[0].lo > 88.7F)
                Report(DiagnosticSeverity::Error, analysis_text::kExpTooLarge);
            else if (args[0].hi > 88.7F)
                Report(DiagnosticSeverity::Warning, analysis_text::kExpMayBeTooLarge);
            break;
        case ExprFunction::Atan2:
            if (args[0].IsPoint() && args[0].lo == 0.0F && args[1].IsPoint() &&
                args[1].lo == 0.0F)
                Report(DiagnosticSeverity::Error, analysis_text::kAtan2Undefined);
            else if (args[0].ContainsZero() && args[1].ContainsZero())
                Report(DiagnosticSeverity::Warning, analysis_text::kAtan2MayBeUndefined);
            break;
        case ExprFunction::Azimuth:
            if (args[0].IsPoint() && args[0].lo == 0.0F && args[1].IsPoint() &&
                args[1].lo == 0.0F)
                Report(DiagnosticSeverity::Error, analysis_text::kAzimuthUndefined);
            else if (args[0].ContainsZero() && args[1].ContainsZero())
                Report(DiagnosticSeverity::Warning, analysis_text::kAzimuthMayBeUndefined);
            break;
        case ExprFunction::Elevation:
            if (args[0].IsPoint() && args[0].lo == 0.0F && args[1].IsPoint() &&
                args[1].lo == 0.0F && args[2].IsPoint() && args[2].lo == 0.0F)
                Report(DiagnosticSeverity::Error, analysis_text::kElevationUndefined);
            else if (args[0].ContainsZero() && args[1].ContainsZero() &&
                     args[2].ContainsZero())
                Report(DiagnosticSeverity::Warning, analysis_text::kElevationMayBeUndefined);
            break;
        default: break;
        }
    }

    void EmitBinary(const ExprOpCode opcode)
    {
        const ValueRange rightRange = PopRange();
        const ValueRange leftRange = PopRange();
        AnalyzeBinary(opcode, leftRange, rightRange);
        std::vector<ExprOp>& code = m_result.code;
        if (m_context.foldConstants && code.size() >= 2 &&
            code[code.size() - 1].opcode == ExprOpCode::PushConstant &&
            code[code.size() - 2].opcode == ExprOpCode::PushConstant) {
            const float right = code.back().constant;
            code.pop_back();
            const float left = code.back().constant;
            code.pop_back();
            if ((opcode == ExprOpCode::Divide || opcode == ExprOpCode::Modulo) &&
                std::abs(right) < kDivisionEpsilon) {
                SetError("Division by zero");
                return;
            }
            ExprOp folded;
            folded.opcode = ExprOpCode::PushConstant;
            folded.constant = ApplyBinary(opcode, left, right);
            if (std::isnan(folded.constant)) {
                SetError(ConstantErrorMessage(opcode, left, right));
                return;
            }
            code.push_back(folded);
        } else {
            ExprOp op;
            op.opcode = opcode;
            code.push_back(op);
        }
        --m_depth;
        m_ranges.push_back(BinaryRange(opcode, leftRange, rightRange));
    }

    void EmitNegate()
    {
        const ValueRange range = PopRange();
        std::vector<ExprOp>& code = m_result.code;
        if (m_context.foldConstants && !code.empty() &&
            code.back().opcode == ExprOpCode::PushConstant) {
            const float negated = -code.back().constant;
            if (std::isnan(negated)) {
                SetError("Invalid math result");
                return;
            }
            code.back().constant = negated;
        } else {
            ExprOp op;
            op.opcode = ExprOpCode::Negate;
            code.push_back(op);
        }
        m_ranges.push_back(NegateRange(range));
    }

    void EmitCall(const ExprFunction function, const std::size_t argumentCount)
    {
        ValueRange argumentRanges[kMaxExpressionStackDepth]{};
        for (std::size_t index = 0; index < argumentCount; ++index)
            argumentRanges[argumentCount - 1 - index] = PopRange();
        std::vector<ExprOp>& code = m_result.code;
        bool allConstant = code.size() >= argumentCount;
        for (std::size_t index = 0; allConstant && index < argumentCount; ++index)
            allConstant = code[code.size() - 1 - index].opcode == ExprOpCode::PushConstant;
        if (allConstant && function == ExprFunction::Mod &&
            std::abs(code.back().constant) < kDivisionEpsilon) {
            SetError("Division by zero");
            return;
        }
        if (allConstant && m_context.foldConstants) {
            float args[kMaxExpressionStackDepth]{};
            for (std::size_t index = 0; index < argumentCount; ++index) {
                args[argumentCount - 1 - index] = code.back().constant;
                code.pop_back();
            }
            ExprOp folded;
            folded.opcode = ExprOpCode::PushConstant;
            folded.constant = ApplyFunction(function, args);
            if (std::isnan(folded.constant)) {
                SetError(ConstantErrorMessage(function));
                return;
            }
            code.push_back(folded);
        } else {
            ExprOp op;
            op.opcode = ExprOpCode::Call;
            op.function = static_cast<std::uint8_t>(function);
            op.operandCount = static_cast<std::uint8_t>(argumentCount);
            code.push_back(op);
        }
        m_depth -= static_cast<int>(argumentCount) - 1;
        AnalyzeFunction(function, argumentRanges);
        m_ranges.push_back(FunctionRange(function, argumentRanges));
    }

    void EmitRandom(const bool integer)
    {
        const ValueRange high = PopRange();
        const ValueRange low = PopRange();
        ExprOp op;
        op.opcode = integer ? ExprOpCode::RandomInt : ExprOpCode::Random;
        op.operandCount = 2;
        m_result.code.push_back(op);
        --m_depth;
        m_ranges.push_back(UnionRange(low, high));
    }

    bool ParseSum()
    {
        if (!ParseProduct())
            return false;
        for (;;) {
            SkipWhitespace();
            if (Peek() == '+') {
                ++m_position;
                if (!CountNode() || !ParseProduct())
                    return false;
                EmitBinary(ExprOpCode::Add);
            } else if (Peek() == '-') {
                ++m_position;
                if (!CountNode() || !ParseProduct())
                    return false;
                EmitBinary(ExprOpCode::Subtract);
            } else {
                return true;
            }
        }
    }

    bool ParseProduct()
    {
        if (!ParseUnary())
            return false;
        for (;;) {
            SkipWhitespace();
            const char c = Peek();
            if (c == '*') {
                ++m_position;
                if (!CountNode() || !ParseUnary())
                    return false;
                EmitBinary(ExprOpCode::Multiply);
            } else if (c == '/') {
                ++m_position;
                if (!CountNode() || !ParseUnary())
                    return false;
                EmitBinary(ExprOpCode::Divide);
            } else if (c == '%') {
                ++m_position;
                if (!CountNode() || !ParseUnary())
                    return false;
                EmitBinary(ExprOpCode::Modulo);
            } else {
                return true;
            }
        }
    }

    bool ParseUnary()
    {
        SkipWhitespace();
        if (Peek() == '+') {
            ++m_position;
            return ParseUnary();
        }
        if (Peek() == '-') {
            ++m_position;
            if (!CountNode() || !ParseUnary())
                return false;
            EmitNegate();
            return true;
        }
        return ParsePower();
    }

    bool ParsePower()
    {
        if (!ParsePrimary())
            return false;
        SkipWhitespace();
        if (Peek() == '^') {
            ++m_position;
            if (!CountNode() || !ParseUnary())
                return false;
            EmitBinary(ExprOpCode::Power);
        }
        return true;
    }

    bool ParseNumber()
    {
        const std::size_t start = m_position;
        bool hasDigits = false;
        while (IsDigit(Peek())) {
            ++m_position;
            hasDigits = true;
        }
        if (Peek() == '.') {
            ++m_position;
            while (IsDigit(Peek())) {
                ++m_position;
                hasDigits = true;
            }
        }
        if (!hasDigits) {
            SetError("Invalid number", start + 1);
            return false;
        }
        if (Peek() == 'e' || Peek() == 'E') {
            const std::size_t exponentStart = m_position;
            ++m_position;
            if (Peek() == '+' || Peek() == '-')
                ++m_position;
            if (!IsDigit(Peek())) {
                m_position = exponentStart;
            } else {
                while (IsDigit(Peek()))
                    ++m_position;
            }
        }
        const std::string token(m_text.substr(start, m_position - start));
        char* end = nullptr;
        const float value = std::strtof(token.c_str(), &end);
        if (end != token.c_str() + token.size()) {
            SetError("Invalid number", start + 1);
            return false;
        }
        if (!std::isfinite(value)) {
            SetError("Number too large", start + 1);
            return false;
        }
        ExprOp op;
        op.opcode = ExprOpCode::PushConstant;
        op.constant = value;
        Push(op, ValueRange::Point(value));
        return true;
    }

    bool ParseQuotedName(std::string& result)
    {
        const std::size_t start = m_position;
        ++m_position; // opening quote
        while (m_position < m_text.size()) {
            const char c = m_text[m_position++];
            if (c == '"')
                return true;
            if (c == '\\') {
                if (m_position >= m_text.size())
                    break;
                const char escaped = m_text[m_position++];
                result.push_back(escaped == 'n' ? '\n' : escaped);
            } else {
                result.push_back(c);
            }
        }
        SetError("Unterminated object name", start + 1);
        return false;
    }

    bool ParseObjectProperty(const std::optional<std::uint64_t> id, const std::string_view name)
    {
        SkipWhitespace();
        if (!IsIdentifierStart(Peek())) {
            SetError("Expected a property name");
            return false;
        }
        const std::size_t start = m_position;
        while (m_position < m_text.size() && IsIdentifierChar(m_text[m_position]))
            ++m_position;
        const std::string_view propertyName = m_text.substr(start, m_position - start);
        const auto property = PropertyFromName(propertyName);
        if (!property) {
            std::string suggestion;
            std::size_t bestDifference = std::string::npos;
            for (const PropertyName& entry : kExpressionProperties)
                ConsiderSuggestion(propertyName, entry.name, suggestion, bestDifference);
            std::string message =
                "Unknown object property '" + std::string(propertyName) + "'";
            if (!suggestion.empty())
                message += " - did you mean '" + suggestion + "'?";
            SetError(std::move(message), start + 1);
            return false;
        }
        std::uint64_t objectId = 0;
        if (id) {
            objectId = *id;
        } else {
            if (m_context.resolveObject == nullptr) {
                SetError("Object names are not available here");
                return false;
            }
            objectId = m_context.resolveObject(m_context.objectContext, name);
            if (objectId == 0) {
                SetError("Unknown object '" + std::string(name) + "'");
                return false;
            }
        }
        ExprOp op;
        op.opcode = ExprOpCode::PushObject;
        op.object = objectId;
        op.property = *property;
        Push(op, PropertyRange(*property));
        return true;
    }

    bool ParseObjCall()
    {
        SkipWhitespace();
        const std::size_t start = m_position;
        std::uint64_t id = 0;
        while (IsDigit(Peek())) {
            const auto digit = static_cast<std::uint64_t>(Peek() - '0');
            if (id > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
                SetError("Object id is too large", start + 1);
                return false;
            }
            id = id * 10 + digit;
            ++m_position;
        }
        if (m_position == start) {
            SetError("Expected an object id");
            return false;
        }
        SkipWhitespace();
        if (Peek() != ')') {
            SetError("Missing ')'");
            return false;
        }
        ++m_position;
        SkipWhitespace();
        if (Peek() != '.') {
            SetError("Expected '.' after an object reference");
            return false;
        }
        ++m_position;
        return ParseObjectProperty(id, {});
    }

    // The single argument of a scene function: a quoted literal (only \" and
    // \\ escapes, like the string language), SceneName()/CurrentSceneName()
    // or PreviousSceneName(). No concatenation, no numbers.
    bool ParseSceneArgument(const std::string_view functionName, SceneArgument& argument)
    {
        SkipWhitespace();
        const std::size_t argStart = m_position;
        const std::string needs = std::string(functionName) +
            " needs \"name\", SceneName() or PreviousSceneName()";
        if (Peek() == '"') {
            ++m_position;
            std::string literal;
            for (;;) {
                if (m_position >= m_text.size()) {
                    SetError("Unterminated scene name", argStart + 1);
                    return false;
                }
                const char c = m_text[m_position++];
                if (c == '"')
                    break;
                if (c == '\\') {
                    if (m_position >= m_text.size()) {
                        SetError("Unterminated scene name", argStart + 1);
                        return false;
                    }
                    const char escaped = m_text[m_position++];
                    if (escaped != '"' && escaped != '\\') {
                        SetError("Only \" and \\ escapes are supported in a scene name",
                                 m_position);
                        return false;
                    }
                    literal.push_back(escaped);
                } else {
                    literal.push_back(c);
                }
            }
            argument.source = SceneArgument::Source::Literal;
            argument.literal = std::move(literal);
            return true;
        }
        if (IsIdentifierStart(Peek())) {
            const std::size_t wordStart = m_position;
            while (m_position < m_text.size() && IsIdentifierChar(m_text[m_position]))
                ++m_position;
            const std::string_view word = m_text.substr(wordStart, m_position - wordStart);
            const std::string lowered = ToLower(word);
            if (lowered == "scenename" || lowered == "currentscenename")
                argument.source = SceneArgument::Source::Current;
            else if (lowered == "previousscenename")
                argument.source = SceneArgument::Source::Previous;
            else {
                SetError(needs, argStart + 1);
                return false;
            }
            SkipWhitespace();
            if (Peek() != '(') {
                SetError(needs, argStart + 1);
                return false;
            }
            ++m_position;
            SkipWhitespace();
            if (Peek() != ')') {
                SetError(needs, argStart + 1);
                return false;
            }
            ++m_position;
            return true;
        }
        SetError(needs, argStart + 1);
        return false;
    }

    bool ParseSceneCall(const std::string_view name, const SceneFunctionInfo& info)
    {
        SceneArgument argument;
        argument.query = info.query;
        if (info.takesArgument) {
            if (!ParseSceneArgument(name, argument))
                return false;
            SkipWhitespace();
            if (Peek() != ')') {
                SetError(std::string(name) +
                             " needs \"name\", SceneName() or PreviousSceneName()",
                         m_position + 1);
                return false;
            }
            ++m_position;
        } else {
            SkipWhitespace();
            if (Peek() != ')') {
                SetError(std::string(name) + " takes no arguments");
                return false;
            }
            ++m_position;
        }
        ExprOp op;
        op.opcode = ExprOpCode::PushScene;
        op.function = static_cast<std::uint8_t>(info.query);
        op.object = m_result.sceneArguments.size();
        m_result.sceneArguments.push_back(std::move(argument));
        // Range analysis only: PushScene is never constant-folded here, the
        // runtime resolves the constant queries at Compile.
        ValueRange range{0.0F, 1.0F};
        switch (info.query) {
        case SceneQuery::Index: range = {0.0F, (std::numeric_limits<float>::max)()}; break;
        case SceneQuery::Count:
        case SceneQuery::StackDepth:
            range = {1.0F, (std::numeric_limits<float>::max)()};
            break;
        default: break;
        }
        Push(op, range);
        return true;
    }

    bool ParseCall(const std::string_view name)
    {
        const std::string lowered = ToLower(name);
        if (lowered == "obj")
            return ParseObjCall();
        if (const SceneFunctionInfo* sceneInfo = FindSceneFunction(lowered))
            return ParseSceneCall(name, *sceneInfo);
        const FunctionInfo* info = FindFunction(lowered);
        const bool isRandom = lowered == "random" || lowered == "randomint";
        if (info == nullptr && !isRandom) {
            std::string suggestion;
            std::size_t bestDifference = std::string::npos;
            for (const FunctionInfo& candidate : kFunctions)
                ConsiderSuggestion(name, candidate.name, suggestion, bestDifference);
            for (const SceneFunctionInfo& candidate : kSceneFunctions)
                ConsiderSuggestion(name, candidate.name, suggestion, bestDifference);
            std::string message = "Unknown function '" + std::string(name) + "'";
            if (!suggestion.empty())
                message += " - did you mean '" + suggestion + "'?";
            SetError(std::move(message));
            return false;
        }
        const std::size_t argumentCount = isRandom ? 2 : info->arity;
        for (std::size_t index = 0; index < argumentCount; ++index) {
            if (index != 0) {
                SkipWhitespace();
                if (Peek() == ')') {
                    SetError(std::string(name) + " needs " + std::to_string(argumentCount) +
                             " arguments");
                    return false;
                }
                if (Peek() != ',') {
                    SetError("Expected ',' between arguments");
                    return false;
                }
                ++m_position;
            }
            if (!ParseSum())
                return false;
        }
        SkipWhitespace();
        if (Peek() != ')') {
            SetError("Missing ')' after arguments");
            return false;
        }
        ++m_position;
        if (isRandom)
            EmitRandom(lowered == "randomint");
        else
            EmitCall(info->function, argumentCount);
        return true;
    }

    bool ParseNameValue(const std::string_view word)
    {
        const std::string lowered = ToLower(word);
        if (lowered == "pi" || lowered == "tau" || lowered == "e") {
            ExprOp op;
            op.opcode = ExprOpCode::PushConstant;
            op.constant = lowered == "pi" ? kAnglePi : lowered == "tau" ? 2.0F * kAnglePi : 2.718281828F;
            Push(op, ValueRange::Point(op.constant));
            return true;
        }
        if (lowered == "timedelta" || lowered == "timeelapsed" || lowered == "tickcount") {
            ExprOp op;
            op.opcode = lowered == "timedelta" ? ExprOpCode::PushTimeDelta
                : lowered == "timeelapsed"       ? ExprOpCode::PushTimeElapsed
                                                : ExprOpCode::PushTickCount;
            Push(op, lowered == "timedelta"
                    ? ValueRange{1.0e-6F, 1.0F}
                    : ValueRange{0.0F, (std::numeric_limits<float>::max)()});
            return true;
        }
        struct MouseNameEntry {
            std::string_view name;
            MouseChannel channel;
            float minimum;
            float maximum;
        };
        // The ranges EventAnalysis uses for "always/never true" warnings.
        static constexpr MouseNameEntry mouseNames[] = {
            {"mousex", MouseChannel::X, 0.0F, 65536.0F},
            {"mousey", MouseChannel::Y, 0.0F, 65536.0F},
            {"mousenx", MouseChannel::NX, 0.0F, 1.0F},
            {"mouseny", MouseChannel::NY, 0.0F, 1.0F},
            {"mousedx", MouseChannel::DX, -kMaxMouseDeltaPerFrame, kMaxMouseDeltaPerFrame},
            {"mousedy", MouseChannel::DY, -kMaxMouseDeltaPerFrame, kMaxMouseDeltaPerFrame},
            {"mousewheel", MouseChannel::Wheel, -kMaxMouseWheelPerFrame, kMaxMouseWheelPerFrame},
            {"mousegroundx", MouseChannel::GroundX, -1.0e6F, 1.0e6F},
            {"mousegroundz", MouseChannel::GroundZ, -1.0e6F, 1.0e6F},
        };
        for (const MouseNameEntry& entry : mouseNames) {
            if (lowered != entry.name)
                continue;
            ExprOp op;
            op.opcode = ExprOpCode::PushMouse;
            op.function = static_cast<std::uint8_t>(entry.channel);
            Push(op, ValueRange{entry.minimum, entry.maximum});
            return true;
        }
        std::string suggestion;
        std::size_t bestDifference = std::string::npos;
        for (const std::string_view candidate :
             {"pi", "tau", "e", "TimeDelta", "TimeElapsed", "TickCount", "MouseX", "MouseY",
              "MouseNX", "MouseNY", "MouseDX", "MouseDY", "MouseWheel", "MouseGroundX",
              "MouseGroundZ"})
            ConsiderSuggestion(word, candidate, suggestion, bestDifference);
        std::string message = "Unknown name '" + std::string(word) + "'";
        if (!suggestion.empty())
            message += " - did you mean '" + suggestion + "'?";
        SetError(std::move(message));
        return false;
    }

    bool ParsePrimary()
    {
        SkipWhitespace();
        if (m_position >= m_text.size()) {
            SetError("Unexpected end of expression");
            return false;
        }
        const char c = m_text[m_position];
        if (c == '(') {
            ++m_position;
            if (!CountNode() || !ParseSum())
                return false;
            SkipWhitespace();
            if (Peek() != ')') {
                SetError("Missing ')'");
                return false;
            }
            ++m_position;
            return true;
        }
        if (c == '"') {
            std::string name;
            if (!ParseQuotedName(name))
                return false;
            SkipWhitespace();
            if (Peek() != '.') {
                SetError("Expected '.' after an object name");
                return false;
            }
            ++m_position;
            return ParseObjectProperty(std::nullopt, name);
        }
        if (IsDigit(c) || (c == '.' && IsDigit(Peek(1)))) {
            if (!CountNode())
                return false;
            return ParseNumber();
        }
        if (IsIdentifierStart(c)) {
            const std::size_t start = m_position;
            while (m_position < m_text.size() && IsIdentifierChar(m_text[m_position]))
                ++m_position;
            const std::string_view word = m_text.substr(start, m_position - start);
            if (!CountNode())
                return false;
            SkipWhitespace();
            if (Peek() == '(') {
                ++m_position;
                return ParseCall(word);
            }
            if (Peek() == '.') {
                ++m_position;
                return ParseObjectProperty(std::nullopt, word);
            }
            return ParseNameValue(word);
        }
        SetError("Unexpected character");
        return false;
    }

    std::string_view m_text;
    const ExpressionContext& m_context;
    CompiledExpression& m_result;
    ExpressionAnalysis* m_analysis = nullptr;
    std::vector<ValueRange> m_ranges;
    std::size_t m_position = 0;
    std::size_t m_nodeCount = 0;
    int m_depth = 0;
    int m_maxDepth = 0;
    std::string m_error;
    std::size_t m_errorColumn = 0;
};

bool IsValidIdentifier(const std::string_view name)
{
    if (name.empty() || !IsIdentifierStart(name.front()))
        return false;
    return std::all_of(name.begin() + 1, name.end(),
                       [](const char c) { return IsIdentifierChar(c); });
}

void AppendDisplayName(std::string& output, const std::string& name)
{
    if (IsValidIdentifier(name)) {
        output += name;
        return;
    }
    output.push_back('"');
    for (const char c : name) {
        if (c == '"' || c == '\\')
            output.push_back('\\');
        output.push_back(c);
    }
    output.push_back('"');
}

std::optional<std::uint64_t> ResolveObjectName(const Scene& scene, const std::string_view name,
                                              std::string* error)
{
    std::uint64_t foundId = 0;
    std::size_t matches = 0;
    for (const SceneObject& object : scene.Objects()) {
        if (object.name == name) {
            foundId = object.id;
            ++matches;
        }
    }
    if (matches == 0) {
        if (error != nullptr)
            *error = "Unknown object name '" + std::string(name) + "'.";
        return std::nullopt;
    }
    if (matches > 1) {
        if (error != nullptr)
            *error = "Name '" + std::string(name) +
                "' is used by several objects; insert it from the fx palette.";
        return std::nullopt;
    }
    return foundId;
}

} // namespace

bool ExpressionAnalysis::HasError() const
{
    for (const ExpressionDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.severity == DiagnosticSeverity::Error)
            return true;
    }
    return false;
}

bool ExpressionAnalysis::HasWarning() const
{
    for (const ExpressionDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.severity == DiagnosticSeverity::Warning)
            return true;
    }
    return false;
}

bool CompileExpression(const std::string_view text, const ExpressionContext& context,
                       CompiledExpression& result, ExpressionError* error,
                       ExpressionAnalysis* analysis)
{
    result = CompiledExpression{};
    if (analysis != nullptr)
        *analysis = ExpressionAnalysis{};
    Parser parser(text, context, result, analysis);
    ExpressionError parseError;
    if (!parser.Parse(parseError)) {
        if (error != nullptr)
            *error = std::move(parseError);
        result = CompiledExpression{};
        return false;
    }
    if (error != nullptr) {
        error->message.clear();
        error->column = 0;
    }
    return true;
}

float EvaluateExpression(const CompiledExpression& expression,
                         const ExpressionEnvironment& environment)
{
    return EvaluateExpression(expression.code.data(), expression.code.size(), environment);
}

float EvaluateExpression(const ExprOp* const code, const std::size_t length,
                         const ExpressionEnvironment& environment)
{    float stack[kMaxExpressionStackDepth]{};
    std::size_t depth = 0;
    std::uint64_t localRandomState = kDefaultRandomSeed;
    std::uint64_t& randomState =
        environment.randomState != nullptr ? *environment.randomState : localRandomState;
    for (std::size_t index = 0; index < length; ++index) {
        const ExprOp& op = code[index];
        switch (op.opcode) {
        case ExprOpCode::PushConstant: stack[depth++] = op.constant; break;
        case ExprOpCode::PushTimeDelta: stack[depth++] = environment.timeDelta; break;
        case ExprOpCode::PushTimeElapsed: stack[depth++] = environment.timeElapsed; break;
        case ExprOpCode::PushTickCount:
            stack[depth++] = static_cast<float>(environment.tickCount);
            break;
        case ExprOpCode::PushObject:
            stack[depth++] = environment.readObject != nullptr
                ? environment.readObject(environment.objectContext, op.object, op.property)
                : 0.0F;
            break;
        case ExprOpCode::PushMouse: {
            const MouseSnapshot* mouse = environment.mouse;
            float value = 0.0F;
            if (mouse != nullptr) {
                const auto channel = static_cast<MouseChannel>(op.function);
                switch (channel) {
                case MouseChannel::X: value = mouse->x; break;
                case MouseChannel::Y: value = mouse->y; break;
                case MouseChannel::NX: value = mouse->nx; break;
                case MouseChannel::NY: value = mouse->ny; break;
                case MouseChannel::DX: value = mouse->deltaX; break;
                case MouseChannel::DY: value = mouse->deltaY; break;
                case MouseChannel::Wheel: value = mouse->wheel; break;
                case MouseChannel::GroundX:
                case MouseChannel::GroundZ: {
                    float groundX = 0.0F;
                    float groundZ = 0.0F;
                    if (MouseGroundPosition(*mouse, groundX, groundZ))
                        value = channel == MouseChannel::GroundX ? groundX : groundZ;
                    break;
                }
                case MouseChannel::Count: break;
                }
            }
            stack[depth++] = value;
            break;
        }
        case ExprOpCode::PushScene: {
            const auto query = static_cast<SceneQuery>(op.function);
            float value = QuietNaN();
            if (environment.readScene != nullptr)
                value = Finite(environment.readScene(environment.sceneContext, query, op.object));
            stack[depth++] = value;
            break;
        }
        case ExprOpCode::Add: --depth; stack[depth - 1] = AddStrict(stack[depth - 1], stack[depth]); break;
        case ExprOpCode::Subtract:
            --depth;
            stack[depth - 1] = SubStrict(stack[depth - 1], stack[depth]);
            break;
        case ExprOpCode::Multiply:
            --depth;
            stack[depth - 1] = MulStrict(stack[depth - 1], stack[depth]);
            break;
        case ExprOpCode::Divide:
            --depth;
            stack[depth - 1] = DivStrict(stack[depth - 1], stack[depth]);
            break;
        case ExprOpCode::Modulo:
            --depth;
            stack[depth - 1] = ModStrict(stack[depth - 1], stack[depth]);
            break;
        case ExprOpCode::Power:
            --depth;
            stack[depth - 1] = PowStrict(stack[depth - 1], stack[depth]);
            break;
        case ExprOpCode::Negate: stack[depth - 1] = Finite(-stack[depth - 1]); break;
        case ExprOpCode::Call: {
            const auto argumentCount = static_cast<std::size_t>(op.operandCount);
            const float value = ApplyFunction(static_cast<ExprFunction>(op.function),
                                              stack + depth - argumentCount);
            depth -= argumentCount - 1;
            stack[depth - 1] = value;
            break;
        }
        case ExprOpCode::Random:
        case ExprOpCode::RandomInt: {
            float low = stack[depth - 2];
            float high = stack[depth - 1];
            if (high < low)
                std::swap(low, high);
            const float unit = RandomUnit(randomState);
            float value = low + (high - low) * unit;
            if (op.opcode == ExprOpCode::RandomInt)
                value = std::floor(low + unit * (high - low + 1.0F));
            --depth;
            stack[depth - 1] = SafeClamp(value, low, high);
            break;
        }
        default: break;
        }
    }
    return depth == 1 ? stack[0] : 0.0F;
}

std::string ToDisplayForm(const std::string_view text, const Scene& scene)
{
    std::string output;
    std::size_t position = 0;
    while (position < text.size()) {
        if (text.compare(position, 4, "obj(") == 0) {
            std::size_t cursor = position + 4;
            std::uint64_t id = 0;
            bool hasDigit = false;
            while (cursor < text.size() && IsDigit(text[cursor])) {
                id = id * 10 + static_cast<std::uint64_t>(text[cursor] - '0');
                hasDigit = true;
                ++cursor;
            }
            if (hasDigit && cursor < text.size() && text[cursor] == ')') {
                const auto found = std::find_if(
                    scene.Objects().begin(), scene.Objects().end(),
                    [id](const SceneObject& object) { return object.id == id; });
                if (found != scene.Objects().end()) {
                    AppendDisplayName(output, found->name);
                    position = cursor + 1;
                    continue;
                }
            }
        }
        output.push_back(text[position]);
        ++position;
    }
    return output;
}

bool ToStorageForm(const std::string_view text, const Scene& scene, std::string& result,
                   std::string* error)
{
    result.clear();
    std::size_t position = 0;
    while (position < text.size()) {
        const char c = text[position];
        if (c == '"') {
            const std::size_t start = position;
            std::string name;
            bool closed = false;
            ++position;
            while (position < text.size()) {
                const char current = text[position++];
                if (current == '"') {
                    closed = true;
                    break;
                }
                if (current == '\\' && position < text.size())
                    name.push_back(text[position++]);
                else
                    name.push_back(current);
            }
            if (!closed) {
                result.append(text.substr(start));
                break;
            }
            if (position < text.size() && text[position] == '.') {
                const auto id = ResolveObjectName(scene, name, error);
                if (!id)
                    return false;
                result += "obj(" + std::to_string(*id) + ")";
            } else {
                result.append(text.substr(start, position - start));
            }
            continue;
        }
        if (IsIdentifierStart(c)) {
            const std::size_t start = position;
            while (position < text.size() && IsIdentifierChar(text[position]))
                ++position;
            const std::string_view word = text.substr(start, position - start);
            const bool alreadyStorage =
                word == "obj" && position < text.size() && text[position] == '(';
            if (!alreadyStorage && position < text.size() && text[position] == '.') {
                const auto id = ResolveObjectName(scene, word, error);
                if (!id)
                    return false;
                result += "obj(" + std::to_string(*id) + ")";
            } else {
                result.append(word);
            }
            continue;
        }
        result.push_back(c);
        ++position;
    }
    if (error != nullptr)
        error->clear();
    return true;
}

std::span<const ExpressionFunctionInfo> ExpressionFunctions()
{
    static const std::vector<ExpressionFunctionInfo> functions = [] {
        std::vector<ExpressionFunctionInfo> result;
        result.reserve(kFunctions.size());
        for (const FunctionInfo& info : kFunctions)
            result.push_back({info.name, info.arity});
        return result;
    }();
    return functions;
}

} // namespace eg
