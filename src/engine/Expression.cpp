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
           CompiledExpression& result)
        : m_text(text), m_context(context), m_result(result)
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

    void Push(const ExprOp& op)
    {
        m_result.code.push_back(op);
        ++m_depth;
        m_maxDepth = (std::max)(m_maxDepth, m_depth);
    }

    void EmitBinary(const ExprOpCode opcode)
    {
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
    }

    void EmitNegate()
    {
        std::vector<ExprOp>& code = m_result.code;
        if (m_context.foldConstants && !code.empty() &&
            code.back().opcode == ExprOpCode::PushConstant) {
            const float negated = -code.back().constant;
            if (std::isnan(negated)) {
                SetError("Invalid math result");
                return;
            }
            code.back().constant = negated;
            return;
        }
        ExprOp op;
        op.opcode = ExprOpCode::Negate;
        code.push_back(op);
    }

    void EmitCall(const ExprFunction function, const std::size_t argumentCount)
    {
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
    }

    void EmitRandom(const bool integer)
    {
        ExprOp op;
        op.opcode = integer ? ExprOpCode::RandomInt : ExprOpCode::Random;
        op.operandCount = 2;
        m_result.code.push_back(op);
        --m_depth;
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
        Push(op);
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
        Push(op);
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

    bool ParseCall(const std::string_view name)
    {
        const std::string lowered = ToLower(name);
        if (lowered == "obj")
            return ParseObjCall();
        const FunctionInfo* info = FindFunction(lowered);
        const bool isRandom = lowered == "random" || lowered == "randomint";
        if (info == nullptr && !isRandom) {
            std::string suggestion;
            std::size_t bestDifference = std::string::npos;
            for (const FunctionInfo& candidate : kFunctions)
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
            Push(op);
            return true;
        }
        if (lowered == "timedelta" || lowered == "timeelapsed" || lowered == "tickcount") {
            ExprOp op;
            op.opcode = lowered == "timedelta" ? ExprOpCode::PushTimeDelta
                : lowered == "timeelapsed"       ? ExprOpCode::PushTimeElapsed
                                                : ExprOpCode::PushTickCount;
            Push(op);
            return true;
        }
        std::string suggestion;
        std::size_t bestDifference = std::string::npos;
        for (const std::string_view candidate :
             {"pi", "tau", "e", "TimeDelta", "TimeElapsed", "TickCount"})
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

bool CompileExpression(const std::string_view text, const ExpressionContext& context,
                       CompiledExpression& result, ExpressionError* error)
{
    result = CompiledExpression{};
    Parser parser(text, context, result);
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
