#include <eg/engine/EventAnalysis.hpp>

#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/Expression.hpp>
#include <eg/engine/MathKernel.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/ValueRange.hpp>

#include <cmath>
#include <limits>

namespace eg {

namespace {

constexpr float kMaximum = (std::numeric_limits<float>::max)();

void Add(std::vector<RowDiagnostic>& diagnostics, const RowDiagnosticSeverity severity,
         std::string message)
{
    diagnostics.push_back({severity, std::move(message)});
}

bool ConstantArgument(const Action& action, const std::size_t index, float& value)
{
    if (index >= action.args.size())
        return false;
    CompiledExpression expression;
    ExpressionError error;
    if (!CompileExpression(action.args[index], {}, expression, &error) ||
        !expression.isConstant)
        return false;
    value = expression.constantValue;
    return true;
}

bool ArgumentRange(const Action& action, const std::size_t index, ValueRange& range)
{
    if (index >= action.args.size())
        return false;
    CompiledExpression expression;
    ExpressionError error;
    ExpressionAnalysis analysis;
    if (!CompileExpression(action.args[index], {}, expression, &error, &analysis))
        return false;
    range = analysis.range;
    return true;
}

// True when the comparison is decided by the two ranges alone.
bool CompareRanges(const ValueRange& left, const CompareOp compare, const ValueRange& right,
                   bool& alwaysTrue, bool& alwaysFalse)
{
    alwaysTrue = false;
    alwaysFalse = false;
    switch (compare) {
    case CompareOp::Equal:
        if (left.hi < right.lo || right.hi < left.lo)
            alwaysFalse = true;
        else if (left.IsPoint() && right.IsPoint() && left.lo == right.lo)
            alwaysTrue = true;
        break;
    case CompareOp::NotEqual:
        if (left.hi < right.lo || right.hi < left.lo)
            alwaysTrue = true;
        else if (left.IsPoint() && right.IsPoint() && left.lo == right.lo)
            alwaysFalse = true;
        break;
    case CompareOp::Less:
        if (left.hi < right.lo)
            alwaysTrue = true;
        else if (left.lo >= right.hi)
            alwaysFalse = true;
        break;
    case CompareOp::LessEqual:
        if (left.hi <= right.lo)
            alwaysTrue = true;
        else if (left.lo > right.hi)
            alwaysFalse = true;
        break;
    case CompareOp::Greater:
        if (left.lo > right.hi)
            alwaysTrue = true;
        else if (left.hi <= right.lo)
            alwaysFalse = true;
        break;
    case CompareOp::GreaterEqual:
        if (left.lo >= right.hi)
            alwaysTrue = true;
        else if (left.hi < right.lo)
            alwaysFalse = true;
        break;
    default: break;
    }
    return alwaysTrue || alwaysFalse;
}

bool IsSizeProperty(const ObjectProperty property)
{
    return property == ObjectProperty::Width || property == ObjectProperty::Height ||
        property == ObjectProperty::Depth;
}

bool IsScaleProperty(const ObjectProperty property)
{
    return property == ObjectProperty::Scale || property == ObjectProperty::ScaleX ||
        property == ObjectProperty::ScaleY || property == ObjectProperty::ScaleZ;
}

bool IsRotationProperty(const ObjectProperty property)
{
    return property == ObjectProperty::RotationX ||
        property == ObjectProperty::RotationY || property == ObjectProperty::RotationZ;
}

} // namespace

std::vector<RowDiagnostic> AnalyzeCondition(const Scene& scene, const Condition& condition)
{
    std::vector<RowDiagnostic> diagnostics;
    if (condition.kind == ConditionKind::ObjectCollision ||
        condition.kind == ConditionKind::ObjectCollisionStarted ||
        condition.kind == ConditionKind::ObjectCollisionEnded ||
        condition.kind == ConditionKind::ObjectInside) {
        if (condition.objectId != 0 && condition.objectId == condition.otherObjectId)
            Add(diagnostics, RowDiagnosticSeverity::Error,
                "An object cannot collide with itself.");
        if (condition.mode == 2) {
            const SceneObject* first = scene.FindObject(condition.objectId);
            const SceneObject* second = scene.FindObject(condition.otherObjectId);
            if ((first != nullptr && first->type == ObjectType::DirectionalLight) ||
                (second != nullptr && second->type == ObjectType::DirectionalLight))
                Add(diagnostics, RowDiagnosticSeverity::Warning,
                    "A light has no shape to collide with; this condition is never true.");
        }
    }
    if (condition.value.empty())
        return diagnostics;
    CompiledExpression expression;
    ExpressionError error;
    ExpressionAnalysis analysis;
    // A value that does not compile is already reported by the field itself.
    if (!CompileExpression(condition.value, {}, expression, &error, &analysis))
        return diagnostics;

    ValueRange leftRange{};
    switch (condition.kind) {
    case ConditionKind::ObjectNumber: leftRange = PropertyRange(condition.property); break;
    case ConditionKind::ObjectDistance: leftRange = {0.0F, kMaximum}; break;
    case ConditionKind::ObjectAngle: leftRange = {-180.0F, 180.0F}; break;
    case ConditionKind::ObjectFacingObject:
    case ConditionKind::ObjectAngleBetween: leftRange = {0.0F, 180.0F}; break;
    default: return diagnostics;
    }

    bool alwaysTrue = false;
    bool alwaysFalse = false;
    if (!CompareRanges(leftRange, condition.compare, analysis.range, alwaysTrue, alwaysFalse))
        return diagnostics;
    if (condition.negate)
        std::swap(alwaysTrue, alwaysFalse);
    if (!alwaysTrue && !alwaysFalse)
        return diagnostics;

    const bool sizeOrDistance = condition.kind == ConditionKind::ObjectDistance ||
        (condition.kind == ConditionKind::ObjectNumber &&
         IsSizeProperty(condition.property));
    if (sizeOrDistance && analysis.range.hi < 0.0F) {
        Add(diagnostics, RowDiagnosticSeverity::Warning,
            std::string("A size or distance is never negative, so this is always ") +
                (alwaysTrue ? "true." : "false."));
    } else if (condition.kind == ConditionKind::ObjectNumber &&
               IsRotationProperty(condition.property) &&
               (analysis.range.hi < -180.0F || analysis.range.lo >= 180.0F)) {
        Add(diagnostics, RowDiagnosticSeverity::Warning,
            "Rotation values read between -180 and 180; use -90 instead of 270.");
    } else if ((condition.kind == ConditionKind::ObjectFacingObject ||
                condition.kind == ConditionKind::ObjectAngleBetween) &&
               (analysis.range.hi < 0.0F || analysis.range.lo > 180.0F)) {
        Add(diagnostics, RowDiagnosticSeverity::Warning,
            "This angle is always between 0 and 180.");
    } else {
        Add(diagnostics, RowDiagnosticSeverity::Warning,
            alwaysTrue ? "This condition is always true."
                       : "This condition is never true.");
    }
    return diagnostics;
}

std::vector<RowDiagnostic> AnalyzeAction(const Scene&, const Action& action)
{
    std::vector<RowDiagnostic> diagnostics;
    const auto argument = [&action](const std::size_t index, float& value) {
        return ConstantArgument(action, index, value);
    };

    switch (action.kind) {
    case ActionKind::SeparateObjects:
        if (action.objectId != 0 && action.objectId == action.otherObjectId)
            Add(diagnostics, RowDiagnosticSeverity::Warning,
                "An object cannot separate from itself.");
        break;
    case ActionKind::ObjectNumber: {
        float value = 0.0F;
        if (action.modify == ModifyOp::Divide) {
            if (argument(0, value) && !(std::abs(value) >= kDivisionEpsilon)) {
                Add(diagnostics, RowDiagnosticSeverity::Error, "Division by zero.");
            } else {
                ValueRange range;
                if (ArgumentRange(action, 0, range) && range.ContainsNearZero(kDivisionEpsilon))
                    Add(diagnostics, RowDiagnosticSeverity::Warning,
                        "The divisor can be zero; the action is skipped on those ticks.");
            }
        }
        if ((action.modify == ModifyOp::Set || action.modify == ModifyOp::Multiply) &&
            argument(0, value)) {
            if (IsSizeProperty(action.property) && value <= 0.0F) {
                Add(diagnostics, RowDiagnosticSeverity::Error,
                    "A size must be greater than zero.");
            } else if (IsScaleProperty(action.property) &&
                       std::abs(value) < kMinimumScale) {
                Add(diagnostics, RowDiagnosticSeverity::Error,
                    "A scale of zero makes the object disappear or become unrenderable.");
            }
        }
        if (action.modify == ModifyOp::Multiply && IsScaleProperty(action.property)) {
            ValueRange range;
            if (ArgumentRange(action, 0, range) && range.ContainsZero())
                Add(diagnostics, RowDiagnosticSeverity::Warning,
                    "A scale can become zero; the object would disappear.");
        }
        if ((action.property == ObjectProperty::PositionX ||
             action.property == ObjectProperty::PositionY ||
             action.property == ObjectProperty::PositionZ ||
             action.property == ObjectProperty::CenterX ||
             action.property == ObjectProperty::CenterY ||
             action.property == ObjectProperty::CenterZ) &&
            argument(0, value) && std::abs(value) > kMaximumTransformValue) {
            Add(diagnostics, RowDiagnosticSeverity::Error,
                "Position values are limited to ±10,000,000.");
        }
        break;
    }
    case ActionKind::SetSize: {
        for (std::size_t index = 0; index < 3; ++index) {
            float value = 0.0F;
            if (argument(index, value) && value <= 0.0F) {
                Add(diagnostics, RowDiagnosticSeverity::Error,
                    "A size must be greater than zero.");
                break;
            }
        }
        break;
    }
    case ActionKind::SetScale: {
        for (std::size_t index = 0; index < 3; ++index) {
            float value = 0.0F;
            if (argument(index, value) && std::abs(value) < kMinimumScale) {
                Add(diagnostics, RowDiagnosticSeverity::Error,
                    "A scale of zero makes the object disappear or become unrenderable.");
                break;
            }
        }
        break;
    }
    case ActionKind::SetPosition:
    case ActionKind::SetCenterPosition: {
        for (std::size_t index = 0; index < 3; ++index) {
            float value = 0.0F;
            if (argument(index, value) && std::abs(value) > kMaximumTransformValue) {
                Add(diagnostics, RowDiagnosticSeverity::Error,
                    "Position values are limited to ±10,000,000.");
                break;
            }
        }
        break;
    }
    default: break;
    }
    return diagnostics;
}

} // namespace eg
