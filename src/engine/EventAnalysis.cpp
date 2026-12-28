#include <eg/engine/EventAnalysis.hpp>

#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/Expression.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/MaterialQuery.hpp>
#include <eg/engine/MathKernel.hpp>
#include <eg/engine/ObjectMetrics.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/ValueRange.hpp>

#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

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

// Compact range text for material diagnostics, for example "0..1".
std::string RangeText(const float minimum, const float maximum)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(4) << minimum;
    if (maximum >= kMaximum)
        return stream.str() + " and up";
    stream << ".." << maximum;
    return stream.str();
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
    if (condition.kind == ConditionKind::MouseOverObject ||
        condition.kind == ConditionKind::MouseOverStarted ||
        condition.kind == ConditionKind::MouseOverEnded ||
        condition.kind == ConditionKind::ObjectClicked ||
        condition.kind == ConditionKind::ObjectDragging) {
        if (condition.objectId == 0)
            Add(diagnostics, RowDiagnosticSeverity::Warning,
                "No object is selected; this condition is never true.");
        else if (scene.FindObject(condition.objectId) == nullptr)
            Add(diagnostics, RowDiagnosticSeverity::Warning,
                "The object does not exist in this scene; this condition is never true.");
        if ((condition.kind == ConditionKind::ObjectClicked ||
             condition.kind == ConditionKind::ObjectDragging) &&
            condition.button == MouseButton::None)
            Add(diagnostics, RowDiagnosticSeverity::Warning,
                "No mouse button is selected; this condition is never true.");
    }
    if (condition.kind == ConditionKind::MaterialNumber ||
        condition.kind == ConditionKind::MaterialColor ||
        condition.kind == ConditionKind::MaterialChoice ||
        condition.kind == ConditionKind::MaterialTexture ||
        condition.kind == ConditionKind::MaterialTweening) {
        if (const SceneObject* object = scene.FindObject(condition.objectId)) {
            if (object->type != ObjectType::DirectionalLight) {
                const std::size_t slotCount =
                    object->type == ObjectType::Model && !object->materialSlots.empty()
                    ? object->materialSlots.size() : 1;
                if (condition.slot > slotCount) {
                    Add(diagnostics, RowDiagnosticSeverity::Error,
                        "Slot " + std::to_string(condition.slot) +
                            " does not exist on this object.");
                }
            }
        }
    }
    if (condition.kind == ConditionKind::CompareNumbers) {
        if (condition.value.empty() || condition.secondValue.empty())
            return diagnostics;
        CompiledExpression left;
        CompiledExpression right;
        ExpressionError error;
        ExpressionAnalysis leftAnalysis;
        ExpressionAnalysis rightAnalysis;
        if (!CompileExpression(condition.value, {}, left, &error, &leftAnalysis) ||
            !CompileExpression(condition.secondValue, {}, right, &error, &rightAnalysis))
            return diagnostics;
        bool alwaysTrue = false;
        bool alwaysFalse = false;
        if (!CompareRanges(leftAnalysis.range, condition.compare, rightAnalysis.range,
                           alwaysTrue, alwaysFalse))
            return diagnostics;
        if (condition.negate)
            std::swap(alwaysTrue, alwaysFalse);
        if (alwaysTrue || alwaysFalse)
            Add(diagnostics, RowDiagnosticSeverity::Warning,
                alwaysTrue ? "This condition is always true."
                           : "This condition is never true.");
        return diagnostics;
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
    case ConditionKind::MaterialNumber:
    case ConditionKind::MaterialColor: {
        const MaterialPropertyInfo* property =
            MaterialPropertyAt(condition.materialProperty);
        if (property == nullptr)
            return diagnostics;
        if (condition.kind == ConditionKind::MaterialNumber &&
            property->type != MaterialPropertyType::Number)
            return diagnostics;
        if (condition.kind == ConditionKind::MaterialColor &&
            property->type != MaterialPropertyType::Color)
            return diagnostics;
        leftRange = {property->minimum, property->maximum};
        break;
    }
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

std::vector<RowDiagnostic> AnalyzeAction(const Scene& scene, const Action& action)
{
    std::vector<RowDiagnostic> diagnostics;
    const auto argument = [&action](const std::size_t index, float& value) {
        return ConstantArgument(action, index, value);
    };

    switch (action.kind) {
    case ActionKind::SetCursorMode:
        if (action.mode == static_cast<std::uint8_t>(CursorMode::Locked)) {
            bool hasRelease = false;
            for (const Event& event : scene.Events().events) {
                for (const Action& row : event.actions) {
                    hasRelease = hasRelease ||
                        (row.kind == ActionKind::SetCursorMode &&
                         row.mode == static_cast<std::uint8_t>(CursorMode::Normal));
                }
            }
            if (!hasRelease)
                Add(diagnostics, RowDiagnosticSeverity::Warning,
                    "No Set cursor mode (Normal) row exists in this sheet; Alt, Pause, "
                    "Stop and focus loss always release the cursor.");
        }
        break;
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
        if (IsLightProperty(action.property) && action.modify == ModifyOp::Set &&
            argument(0, value) && !PropertyRange(action.property).Contains(value)) {
            Add(diagnostics, RowDiagnosticSeverity::Warning,
                "The light value is clamped to its allowed range.");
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
    case ActionKind::SetMaterialNumber:
    case ActionKind::SetMaterialColor:
    case ActionKind::TweenMaterialNumber:
    case ActionKind::TweenMaterialColor: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr)
            break;
        const bool color = action.kind == ActionKind::SetMaterialColor ||
            action.kind == ActionKind::TweenMaterialColor;
        const bool tween = action.kind == ActionKind::TweenMaterialNumber ||
            action.kind == ActionKind::TweenMaterialColor;
        if ((color && property->type != MaterialPropertyType::Color) ||
            (!color && property->type != MaterialPropertyType::Number))
            break;
        const float span = property->maximum - property->minimum;
        bool clamped = false;
        const std::size_t valueCount = color ? 3 : 1;
        for (std::size_t index = 0; index < valueCount; ++index) {
            ValueRange range;
            if (!ArgumentRange(action, index, range))
                continue;
            if (action.kind == ActionKind::SetMaterialNumber ||
                action.kind == ActionKind::SetMaterialColor) {
                if (action.modify == ModifyOp::Set
                        ? (range.lo < property->minimum || range.hi > property->maximum)
                        : (range.lo < -span || range.hi > span))
                    clamped = true;
            }
        }
        if (clamped) {
            Add(diagnostics, RowDiagnosticSeverity::Warning,
                "The value is clamped to the material range " +
                    RangeText(property->minimum, property->maximum) + ".");
        }
        if (tween) {
            const std::size_t durationIndex = color ? 3 : 1;
            float duration = 0.0F;
            if (ConstantArgument(action, durationIndex, duration) && !(duration > 0.0F)) {
                Add(diagnostics, RowDiagnosticSeverity::Error,
                    "A tween duration must be greater than zero.");
            } else {
                ValueRange range;
                if (ArgumentRange(action, durationIndex, range) && range.lo <= 0.0F) {
                    Add(diagnostics, RowDiagnosticSeverity::Warning,
                        "The tween duration can be zero or negative; the tween then snaps.");
                }
            }
        }
        if (action.kind == ActionKind::SetMaterialNumber &&
            action.modify == ModifyOp::Divide) {
            float divisor = 0.0F;
            if (argument(0, divisor) && !(std::abs(divisor) >= kDivisionEpsilon))
                Add(diagnostics, RowDiagnosticSeverity::Error, "Division by zero.");
        }
        if (const SceneObject* object = scene.FindObject(action.objectId)) {
            if (object->type != ObjectType::DirectionalLight) {
                const std::size_t slotCount =
                    object->type == ObjectType::Model && !object->materialSlots.empty()
                    ? object->materialSlots.size() : 1;
                if (action.slot > slotCount) {
                    Add(diagnostics, RowDiagnosticSeverity::Error,
                        "Slot " + std::to_string(action.slot) +
                            " does not exist on this object.");
                }
                bool separateMaps = false;
                bool promotes = false;
                bool cutout = false;
                ForEachTargetSlot(*object, action.slot, [&](const std::uint8_t actualSlot) {
                    const Material* material = MaterialForSlot(*object, actualSlot);
                    if (material == nullptr)
                        return;
                    if (!material->roughnessMap.empty() || !material->metallicMap.empty() ||
                        !material->aoMap.empty())
                        separateMaps = true;
                    if (material->surfaceType == SurfaceType::Opaque)
                        promotes = true;
                    if (material->surfaceType == SurfaceType::Cutout)
                        cutout = true;
                });
                if ((property->id == "roughness" || property->id == "metallic") &&
                    separateMaps) {
                    Add(diagnostics, RowDiagnosticSeverity::Warning,
                        "This slot has separate channel maps; the write is ignored while "
                        "the renderer bakes the scalars into the packed texture.");
                }
                if (property->id == "opacity") {
                    if (promotes) {
                        Add(diagnostics, RowDiagnosticSeverity::Warning,
                            "An opaque surface switches to Fade while its opacity is below 1.");
                    }
                    if (cutout) {
                        Add(diagnostics, RowDiagnosticSeverity::Warning,
                            "Cutout surfaces pop at the cutoff; they do not fade. "
                            "Use Fade or Transparent.");
                    }
                }
            }
        }
        if (property->id == "castShadow") {
            Add(diagnostics, RowDiagnosticSeverity::Warning,
                "Changing cast shadow re-renders that light's shadow map once.");
        }
        break;
    }
    case ActionKind::SetMaterialChoice:
    case ActionKind::ResetMaterialProperty: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property != nullptr && property->id == "castShadow") {
            Add(diagnostics, RowDiagnosticSeverity::Warning,
                "Changing cast shadow re-renders that light's shadow map once.");
        }
        break;
    }
    default: break;
    }
    return diagnostics;
}

} // namespace eg
