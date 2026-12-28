#include <eg/editor/EventSheetPanel.hpp>

#include <eg/editor/EditorInputGuards.hpp>
#include <eg/engine/EventAnalysis.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/Expression.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/StringExpression.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <string>
#include <utility>

namespace eg::editor {

namespace {

constexpr float kEventPadding = 6.0F;
constexpr float kNumberGutter = 28.0F;
constexpr float kColumnGap = 8.0F;
constexpr float kMinimumSplit = 0.2F;
constexpr float kIndentWidth = 22.0F;

int ImGuiId(const std::uint64_t id)
{
    return static_cast<int>(id);
}

void AddDashedRect(ImDrawList* drawList, const ImVec2 minimum, const ImVec2 maximum,
                   const ImU32 color)
{
    constexpr float dash = 6.0F;
    constexpr float gap = 4.0F;
    const auto segment = [&](const ImVec2 from, const ImVec2 to) {
        const float dx = to.x - from.x;
        const float dy = to.y - from.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        if (length <= 0.0F)
            return;
        const float stepX = dx / length;
        const float stepY = dy / length;
        for (float at = 0.0F; at < length; at += dash + gap) {
            const float end = (std::min)(at + dash, length);
            drawList->AddLine({from.x + stepX * at, from.y + stepY * at},
                              {from.x + stepX * end, from.y + stepY * end}, color, 1.5F);
        }
    };
    segment({minimum.x, minimum.y}, {maximum.x, minimum.y});
    segment({maximum.x, minimum.y}, {maximum.x, maximum.y});
    segment({maximum.x, maximum.y}, {minimum.x, maximum.y});
    segment({minimum.x, maximum.y}, {minimum.x, minimum.y});
}

bool Compiles(const std::string& text)
{
    if (text.empty())
        return false;
    eg::CompiledExpression expression;
    eg::ExpressionError error;
    return CompileExpression(text, {}, expression, &error);
}

// The string-expression counterpart for the Others rows: object names in
// ToString(...) resolve against the scene, like the picker's field check.
bool StringCompiles(const std::string& text, const eg::Scene& scene)
{
    if (text.empty())
        return false;
    eg::ExpressionContext context;
    context.resolveObject = [](void* userContext, const std::string_view name) {
        const eg::Scene& resolvedScene = *static_cast<const eg::Scene*>(userContext);
        for (const eg::SceneObject& object : resolvedScene.Objects()) {
            if (object.name == name)
                return object.id;
        }
        return std::uint64_t{0};
    };
    context.objectContext = const_cast<eg::Scene*>(&scene);
    eg::CompiledStringExpression compiled;
    eg::StringExpressionError error;
    return CompileStringExpression(text, context, "", "", compiled, &error);
}

// First expression error for a stored value, plus the first warning.
std::string FirstExpressionError(const std::string& text, std::string& warning)
{
    if (text.empty())
        return {};
    eg::CompiledExpression expression;
    eg::ExpressionError error;
    eg::ExpressionAnalysis analysis;
    if (!CompileExpression(text, {}, expression, &error, &analysis))
        return error.message;
    for (const eg::ExpressionDiagnostic& diagnostic : analysis.diagnostics) {
        if (diagnostic.severity == eg::DiagnosticSeverity::Error)
            return diagnostic.message;
        if (warning.empty())
            warning = diagnostic.message;
    }
    return {};
}

std::string ConditionIncompleteReason(const Condition& condition, const Scene& scene)
{
    if (condition.objectId != 0 && scene.FindObject(condition.objectId) == nullptr)
        return "The object no longer exists.";
    if (condition.otherObjectId != 0 && scene.FindObject(condition.otherObjectId) == nullptr)
        return "The other object no longer exists.";
    if (const SceneObject* object = scene.FindObject(condition.objectId)) {
        if (object->type == ObjectType::DirectionalLight &&
            (condition.property == ObjectProperty::Width ||
             condition.property == ObjectProperty::Height ||
             condition.property == ObjectProperty::Depth ||
             condition.property == ObjectProperty::Scale ||
             condition.property == ObjectProperty::ScaleX ||
             condition.property == ObjectProperty::ScaleY ||
             condition.property == ObjectProperty::ScaleZ))
            return "A light has no size or scale.";
        if (object->type == ObjectType::DirectionalLight &&
            IsMaterialConditionKind(condition.kind))
            return "A light has no material.";
    }
    if (condition.kind == ConditionKind::ObjectCollision ||
        condition.kind == ConditionKind::ObjectCollisionStarted ||
        condition.kind == ConditionKind::ObjectCollisionEnded ||
        condition.kind == ConditionKind::ObjectInside) {
        if (condition.objectId == 0)
            return "No object is selected.";
        if (condition.otherObjectId == 0)
            return "No other object is selected.";
        return {};
    }
    if (condition.kind == ConditionKind::ObjectSurfaceType ||
        condition.kind == ConditionKind::ObjectTransparencyState) {
        if (condition.objectId == 0)
            return "No object is selected.";
        return {};
    }
    if (condition.kind == ConditionKind::ObjectNumber ||
        condition.kind == ConditionKind::ObjectDistance ||
        condition.kind == ConditionKind::ObjectAngle ||
        condition.kind == ConditionKind::ObjectFacingObject ||
        condition.kind == ConditionKind::ObjectAngleBetween) {
        if (condition.objectId == 0)
            return "No object is selected.";
        if ((condition.kind == ConditionKind::ObjectDistance ||
             condition.kind == ConditionKind::ObjectFacingObject ||
             condition.kind == ConditionKind::ObjectAngleBetween) &&
            condition.otherObjectId == 0)
            return "No other object is selected.";
        if (condition.value.empty())
            return "The value to compare is empty.";
        if (!Compiles(condition.value))
            return "The value is not a valid expression.";
        return {};
    }
    if (condition.kind == ConditionKind::MaterialNumber ||
        condition.kind == ConditionKind::MaterialColor ||
        condition.kind == ConditionKind::MaterialChoice ||
        condition.kind == ConditionKind::MaterialTexture ||
        condition.kind == ConditionKind::MaterialTweening) {
        if (condition.objectId == 0)
            return "No object is selected.";
        if (condition.kind != ConditionKind::MaterialTweening &&
            condition.materialProperty == 0)
            return "No material property is selected.";
        if (condition.kind == ConditionKind::MaterialNumber ||
            condition.kind == ConditionKind::MaterialColor) {
            if (condition.value.empty())
                return "The value to compare is empty.";
            if (!Compiles(condition.value))
                return "The value is not a valid expression.";
        }
        if (!condition.text.empty() && !IsValidMaterialTexturePath(condition.text))
            return "The texture path is not a project image path.";
        return {};
    }
    if (condition.kind == ConditionKind::MouseButtonJustPressed ||
        condition.kind == ConditionKind::MouseButtonPressed ||
        condition.kind == ConditionKind::MouseButtonReleased ||
        condition.kind == ConditionKind::ObjectClicked ||
        condition.kind == ConditionKind::ObjectDragging) {
        if ((condition.kind == ConditionKind::ObjectClicked ||
             condition.kind == ConditionKind::ObjectDragging) &&
            condition.objectId == 0)
            return "No object is selected.";
        if (condition.button == MouseButton::None)
            return "No mouse button is selected.";
        return {};
    }
    if (condition.kind == ConditionKind::MouseOverObject ||
        condition.kind == ConditionKind::MouseOverStarted ||
        condition.kind == ConditionKind::MouseOverEnded) {
        if (condition.objectId == 0)
            return "No object is selected.";
        return {};
    }
    if (condition.kind == ConditionKind::AnyMouseButtonPressed ||
        condition.kind == ConditionKind::AnyMouseButtonReleased ||
        condition.kind == ConditionKind::MouseWheel ||
        condition.kind == ConditionKind::MouseMoved ||
        condition.kind == ConditionKind::MouseInViewport ||
        condition.kind == ConditionKind::MouseOnGround ||
        condition.kind == ConditionKind::CursorLocked)
        return {};
    if (condition.kind == ConditionKind::LightEnabled ||
        condition.kind == ConditionKind::LightShadowsEnabled ||
        condition.kind == ConditionKind::LightShadowQuality) {
        const SceneObject* object = scene.FindObject(condition.objectId);
        if (object == nullptr || object->type != ObjectType::DirectionalLight)
            return "This condition needs a light object.";
        return {};
    }
    if (condition.kind == ConditionKind::And || condition.kind == ConditionKind::Or ||
        condition.kind == ConditionKind::Not ||
        condition.kind == ConditionKind::TriggerOnceWhileTrue ||
        condition.kind == ConditionKind::AtBeginningOfScene ||
        condition.kind == ConditionKind::GameJustResumed ||
        condition.kind == ConditionKind::SceneJustResumed)
        return {};
    if (condition.kind == ConditionKind::CompareNumbers) {
        if (condition.value.empty() || condition.secondValue.empty())
            return "A value to compare is empty.";
        if (!Compiles(condition.value) || !Compiles(condition.secondValue))
            return "A value is not a valid expression.";
        return {};
    }
    if (condition.kind == ConditionKind::CompareStrings) {
        if (condition.value.empty() || condition.secondValue.empty())
            return "A text to compare is empty.";
        if (!StringCompiles(condition.value, scene) ||
            !StringCompiles(condition.secondValue, scene))
            return "A text is not a valid text expression.";
        return {};
    }
    if (condition.kind == ConditionKind::SceneExists ||
        condition.kind == ConditionKind::ScenePreloaded) {
        if (condition.value.empty())
            return "No scene name is given.";
        if (!StringCompiles(condition.value, scene))
            return "The scene name is not a valid text expression.";
        return {};
    }
    if (condition.kind == ConditionKind::ObjectPreloaded) {
        if (condition.objectId == 0)
            return "No object is selected.";
        return {};
    }
    if (condition.kind == ConditionKind::SceneLoadingProgress) {
        if (condition.value.empty() || condition.secondValue.empty())
            return "No scene name or progress value is given.";
        if (!StringCompiles(condition.value, scene))
            return "The scene name is not a valid text expression.";
        if (!Compiles(condition.secondValue))
            return "The progress value is not a valid expression.";
        return {};
    }
    if (condition.kind != ConditionKind::AnyKeyPressed &&
        condition.kind != ConditionKind::AnyKeyReleased &&
        condition.key == KeyCode::None)
        return "No key is selected.";
    return {};
}

std::string ActionIncompleteReason(const Action& action, const Scene& scene)
{
    if (action.kind == ActionKind::SetCursorMode) {
        if (action.mode >= static_cast<std::uint8_t>(CursorMode::Count))
            return "The cursor mode is invalid.";
        return {};
    }
    if (action.kind == ActionKind::ReturnToPreviousScene)
        return {};
    if (action.kind == ActionKind::ChangeScene ||
        action.kind == ActionKind::PauseSceneAndStart ||
        action.kind == ActionKind::PreloadScene) {
        if (action.text.empty())
            return "No scene name is given.";
        if (!StringCompiles(action.text, scene))
            return "The scene name is not a valid text expression.";
        return {};
    }
    if (action.kind == ActionKind::PreloadObject) {
        if (action.objectId == 0)
            return "No object is selected.";
        return {};
    }
    if (action.objectId == 0 || scene.FindObject(action.objectId) == nullptr)
        return "The object no longer exists.";
    if (action.otherObjectId != 0 && scene.FindObject(action.otherObjectId) == nullptr)
        return "The other object no longer exists.";
    if (const SceneObject* object = scene.FindObject(action.objectId)) {
        if (object->type == ObjectType::DirectionalLight &&
            (action.kind == ActionKind::SetSize || action.kind == ActionKind::SetScale ||
             action.property == ObjectProperty::Width ||
             action.property == ObjectProperty::Height ||
             action.property == ObjectProperty::Depth ||
             action.property == ObjectProperty::Scale ||
             action.property == ObjectProperty::ScaleX ||
             action.property == ObjectProperty::ScaleY ||
             action.property == ObjectProperty::ScaleZ))
            return "A light has no size or scale.";
        if (object->type == ObjectType::DirectionalLight &&
            IsMaterialActionKind(action.kind))
            return "A light has no material.";
    }
    if (action.kind == ActionKind::SetLightColor ||
        action.kind == ActionKind::SetLightEnabled ||
        action.kind == ActionKind::SetLightShadowsEnabled ||
        action.kind == ActionKind::SetLightShadowQuality) {
        const SceneObject* object = scene.FindObject(action.objectId);
        if (object == nullptr || object->type != ObjectType::DirectionalLight)
            return "This action needs a light object.";
        return {};
    }
    if (ActionNeedsOtherObject(action.kind) && action.otherObjectId == 0)
        return "No other object is selected.";
    if (action.kind == ActionKind::SetMaterialNumber ||
        action.kind == ActionKind::SetMaterialColor ||
        action.kind == ActionKind::SetMaterialChoice ||
        action.kind == ActionKind::SetMaterialTexture ||
        action.kind == ActionKind::TweenMaterialNumber ||
        action.kind == ActionKind::TweenMaterialColor) {
        if (action.materialProperty == 0)
            return "No material property is selected.";
    }
    if (action.kind == ActionKind::SetMaterialTexture && !action.text.empty() &&
        !IsValidMaterialTexturePath(action.text))
        return "The texture path is not a project image path.";
    for (const std::string& argument : action.args) {
        if (argument.empty())
            return "A value is empty.";
        if (!Compiles(argument))
            return "A value is not a valid expression.";
    }
    return {};
}

std::size_t NameSignature(const Scene& scene)
{
    // Cheap per-frame scan over the object list: any rename/add/remove
    // rebuilds the cached sentences instead of formatting every row.
    std::size_t signature = scene.Objects().size() * 1099511628211ULL;
    for (const SceneObject& object : scene.Objects()) {
        signature ^= static_cast<std::size_t>(object.id) + 0x9e3779b97f4a7c15ULL;
        for (const char c : object.name)
            signature = (signature ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    }
    return signature;
}

} // namespace

void EventSheetPanel::Reset()
{
    m_layoutDirty = true;
    m_rows.clear();
    m_nameSignature = 0;
    m_pending = PendingEdit{};
    ClearSelection();
    m_collapsed.clear();
    m_statusMessage.clear();
}

void EventSheetPanel::RefreshAfterHistory(const EventSheet& sheet)
{
    m_layoutDirty = true;
    m_rows.clear();
    m_nameSignature = 0;
    m_pending = PendingEdit{};
    PruneSelection(sheet);
}

float EventSheetPanel::RowHeight() const
{
    return ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y + 2.0F;
}

namespace {

// Number of wrapped lines ImGui will use for the text in the given width.
int WrappedLines(const std::string& text, const float width)
{
    if (width <= 1.0F || text.empty())
        return 1;
    const ImVec2 size = ImGui::CalcTextSize(text.c_str(), nullptr, false, width);
    const float lineHeight = ImGui::GetTextLineHeight();
    const int lines = lineHeight > 0.0F
        ? static_cast<int>(std::round(size.y / lineHeight))
        : 1;
    return (std::max)(1, lines);
}

} // namespace

float EventSheetPanel::EventHeight(const Event& event, const float rowHeight,
                                   const float conditionWidth, const float actionWidth,
                                   Scene& scene)
{
    const std::size_t rowCount = (std::max)(event.conditions.size(), event.actions.size());
    int lines = 0;
    for (std::size_t row = 0; row < rowCount; ++row) {
        int conditionLines = 1;
        int actionLines = 1;
        if (row < event.conditions.size()) {
            const Condition& condition = event.conditions[row];
            conditionLines = WrappedLines(Row(scene, condition.id, condition).sentence,
                                          conditionWidth);
        }
        if (row < event.actions.size()) {
            const Action& action = event.actions[row];
            actionLines =
                WrappedLines(Row(scene, action.id, action).sentence, actionWidth);
        }
        lines += (std::max)(conditionLines, actionLines);
    }
    return kEventPadding + static_cast<float>(lines + 1) * rowHeight + 2.0F;
}

void EventSheetPanel::RebuildLayout(EventSheet& sheet, Scene& scene, const float usableWidth)
{
    // One pass over the events: hierarchical numbers, collapsed-subtree
    // hiding (hidden events keep a zero height so offsets stay monotonic and
    // the binary search keeps working) and per-event widths from the indent.
    const float rowHeight = RowHeight();
    m_offsets.assign(sheet.events.size() + 1, 0.0F);
    m_heights.assign(sheet.events.size(), 0.0F);
    m_hidden.assign(sheet.events.size(), false);
    m_hiddenCounts.assign(sheet.events.size(), 0);
    m_numbers.resize(sheet.events.size());
    std::vector<int> counters;
    int collapsedDepth = -1;
    std::size_t collapsedIndex = EventSheet::npos;
    float total = 0.0F;
    for (std::size_t index = 0; index < sheet.events.size(); ++index) {
        const Event& event = sheet.events[index];
        if (collapsedDepth >= 0 && event.depth <= collapsedDepth)
            collapsedDepth = -1;
        const bool hidden = collapsedDepth >= 0;
        m_hidden[index] = hidden;
        m_offsets[index] = total;
        // 1, 1.1, 1.2, 2, 2.1.1: one counter per level, no per-frame strings.
        counters.resize(static_cast<std::size_t>(event.depth) + 1);
        ++counters[event.depth];
        counters.resize(static_cast<std::size_t>(event.depth) + 1);
        std::string number;
        for (std::size_t level = 0; level <= event.depth; ++level) {
            if (level != 0)
                number.push_back('.');
            number += std::to_string(counters[level]);
        }
        m_numbers[index] = std::move(number);
        if (hidden) {
            if (collapsedIndex != EventSheet::npos)
                ++m_hiddenCounts[collapsedIndex];
            continue;
        }
        if (m_collapsed.contains(event.id)) {
            collapsedDepth = event.depth;
            collapsedIndex = index;
        }
        const float indent = static_cast<float>(event.depth) * kIndentWidth;
        const float eventWidth = usableWidth - indent;
        const float conditionWidth = eventWidth * m_split - kColumnGap;
        const float actionWidth = eventWidth - conditionWidth - kColumnGap;
        const float height =
            EventHeight(event, rowHeight, conditionWidth, actionWidth, scene);
        m_heights[index] = height;
        total += height + 4.0F;
    }
    m_offsets.back() = total;
    // Collapsed parents show how many events they hide; built here so the
    // draw loop never formats a string.
    for (std::size_t index = 0; index < sheet.events.size(); ++index) {
        if (m_hiddenCounts[index] > 0)
            m_numbers[index] += " (+" + std::to_string(m_hiddenCounts[index]) + ")";
    }
}

void EventSheetPanel::RefreshSentences(Scene& scene)
{
    const std::size_t signature = NameSignature(scene);
    if (signature != m_nameSignature) {
        m_nameSignature = signature;
        m_rows.clear();
    }
}

const EventSheetPanel::CachedRow& EventSheetPanel::Row(Scene& scene, const std::uint64_t id,
                                                       const Condition& condition)
{
    const auto found = m_rows.find(id);
    if (found != m_rows.end())
        return found->second;
    CachedRow row;
    row.sentence = DescribeCondition(scene, condition);
    row.reason = ConditionIncompleteReason(condition, scene);
    // String-expression rows are checked with the string compiler, never
    // the numeric one (their quoted literals are not numbers).
    const bool stringKind = condition.kind == ConditionKind::CompareStrings ||
        condition.kind == ConditionKind::SceneExists;
    std::string expressionError;
    if (stringKind) {
        ExpressionContext context;
        context.resolveObject = [](void* userContext, const std::string_view name) {
            const Scene& resolved = *static_cast<const Scene*>(userContext);
            std::uint64_t found = 0;
            std::size_t matches = 0;
            for (const SceneObject& object : resolved.Objects()) {
                if (object.name == name) {
                    found = object.id;
                    ++matches;
                }
            }
            return matches == 1 ? found : std::uint64_t{0};
        };
        context.objectContext = const_cast<Scene*>(&scene);
        const auto stringError = [&context](const std::string& text) {
            if (text.empty())
                return std::string("Enter a text expression");
            CompiledStringExpression compiled;
            StringExpressionError error;
            if (!CompileStringExpression(text, context, "", "", compiled, &error))
                return error.message.empty() ? std::string("Invalid text expression")
                                             : error.message;
            return std::string{};
        };
        expressionError = stringError(condition.value);
        if (expressionError.empty() && condition.kind == ConditionKind::CompareStrings)
            expressionError = stringError(condition.secondValue);
    } else {
        expressionError = FirstExpressionError(condition.value, row.warning);
        if (expressionError.empty() && condition.kind == ConditionKind::CompareNumbers)
            expressionError = FirstExpressionError(condition.secondValue, row.warning);
    }
    if (row.reason.empty() && !expressionError.empty())
        row.reason = expressionError;
    for (const RowDiagnostic& diagnostic : AnalyzeCondition(scene, condition)) {
        if (diagnostic.severity == RowDiagnosticSeverity::Error) {
            if (row.reason.empty())
                row.reason = diagnostic.message;
        } else if (row.warning.empty()) {
            row.warning = diagnostic.message;
        }
    }
    return m_rows.emplace(id, std::move(row)).first->second;
}

const EventSheetPanel::CachedRow& EventSheetPanel::Row(Scene& scene, const std::uint64_t id,
                                                       const Action& action)
{
    const auto found = m_rows.find(id);
    if (found != m_rows.end())
        return found->second;
    CachedRow row;
    row.sentence = DescribeAction(scene, action);
    row.reason = ActionIncompleteReason(action, scene);
    for (const std::string& argument : action.args) {
        const std::string expressionError = FirstExpressionError(argument, row.warning);
        if (row.reason.empty() && !expressionError.empty())
            row.reason = expressionError;
    }
    for (const RowDiagnostic& diagnostic : AnalyzeAction(scene, action)) {
        if (diagnostic.severity == RowDiagnosticSeverity::Error) {
            if (row.reason.empty())
                row.reason = diagnostic.message;
        } else if (row.warning.empty()) {
            row.warning = diagnostic.message;
        }
    }
    return m_rows.emplace(id, std::move(row)).first->second;
}

void EventSheetPanel::RequestEdit(const EditKind kind, const std::uint64_t eventId,
                                  const std::uint64_t rowId)
{
    if (m_pending.kind != EditKind::None)
        return; // one edit per frame keeps the sheet stable while drawing
    m_pending = {kind, eventId, rowId};
}

namespace {

std::size_t PayloadCount(const EventClipboardPayload& payload)
{
    switch (payload.kind) {
    case EventClipboardKind::Condition: return payload.conditions.size();
    case EventClipboardKind::Action: return payload.actions.size();
    case EventClipboardKind::Event: return payload.events.size();
    }
    return 0;
}

const char* PayloadNoun(const EventClipboardPayload& payload)
{
    switch (payload.kind) {
    case EventClipboardKind::Condition: return "condition";
    case EventClipboardKind::Action: return "action";
    case EventClipboardKind::Event: return "event";
    }
    return "row";
}

std::string PasteStatus(const EventClipboardPayload& payload,
                        const EventClipboardEditResult& edit)
{
    const std::size_t count = PayloadCount(payload);
    std::string message = "Pasted " + std::to_string(count) + " " + PayloadNoun(payload) +
        (count == 1 ? "" : "s");
    if (edit.remappedObjects == 0 && edit.clearedObjects == 0)
        return message;
    message += " (";
    if (edit.clearedObjects != 0) {
        message += std::to_string(edit.clearedObjects) + " object reference" +
            (edit.clearedObjects == 1 ? " was" : "s were") + " cleared";
        if (edit.remappedObjects != 0)
            message += ", ";
    }
    if (edit.remappedObjects != 0)
        message += std::to_string(edit.remappedObjects) + " object reference" +
            (edit.remappedObjects == 1 ? " was" : "s were") + " remapped";
    message += ")";
    return message;
}

} // namespace

bool EventSheetPanel::IsSelected(const std::uint64_t id) const
{
    return std::find(m_selectedIds.begin(), m_selectedIds.end(), id) !=
        m_selectedIds.end();
}

void EventSheetPanel::ClearSelection()
{
    m_selectionScope = SelectionScope::None;
    m_selectedIds.clear();
    m_anchorId = 0;
}

void EventSheetPanel::SetSelection(const SelectionScope scope,
                                   std::vector<std::uint64_t> ids)
{
    m_selectionScope = ids.empty() ? SelectionScope::None : scope;
    m_anchorId = ids.empty() ? 0 : ids.front();
    m_selectedIds = std::move(ids);
}

void EventSheetPanel::SelectOnly(const SelectionScope scope, const std::uint64_t eventId,
                                 const std::uint64_t id)
{
    m_selectionScope = scope;
    m_selectedIds.assign(1, id);
    m_anchorId = id;
    if (eventId != 0)
        m_selectedEventId = eventId;
}

void EventSheetPanel::ToggleSelection(const SelectionScope scope,
                                      const std::uint64_t eventId,
                                      const std::uint64_t id)
{
    if (m_selectionScope != scope) {
        SelectOnly(scope, eventId, id);
        return;
    }
    const auto found = std::find(m_selectedIds.begin(), m_selectedIds.end(), id);
    if (found == m_selectedIds.end())
        m_selectedIds.push_back(id);
    else
        m_selectedIds.erase(found);
    m_anchorId = id;
    if (m_selectedIds.empty())
        m_selectionScope = SelectionScope::None;
    if (eventId != 0)
        m_selectedEventId = eventId;
}

void EventSheetPanel::SelectRange(EventSheet& sheet, const SelectionScope scope,
                                  const std::uint64_t eventId, const std::uint64_t id)
{
    if (m_selectionScope != scope || m_anchorId == 0) {
        SelectOnly(scope, eventId, id);
        return;
    }
    if (scope == SelectionScope::Events) {
        std::size_t anchor = sheet.events.size();
        std::size_t target = sheet.events.size();
        for (std::size_t index = 0; index < sheet.events.size(); ++index) {
            if (sheet.events[index].id == m_anchorId)
                anchor = index;
            if (sheet.events[index].id == id)
                target = index;
        }
        if (anchor == sheet.events.size() || target == sheet.events.size()) {
            SelectOnly(scope, eventId, id);
            return;
        }
        m_selectedIds.clear();
        for (std::size_t index = (std::min)(anchor, target);
             index <= (std::max)(anchor, target); ++index)
            m_selectedIds.push_back(sheet.events[index].id);
        m_selectedEventId = eventId;
        return;
    }
    Event* event = sheet.FindEvent(eventId);
    if (event == nullptr) {
        SelectOnly(scope, eventId, id);
        return;
    }
    std::vector<std::uint64_t> column;
    if (scope == SelectionScope::Conditions)
        for (const Condition& condition : event->conditions)
            column.push_back(condition.id);
    else
        for (const Action& action : event->actions)
            column.push_back(action.id);
    std::size_t anchor = column.size();
    std::size_t target = column.size();
    for (std::size_t index = 0; index < column.size(); ++index) {
        if (column[index] == m_anchorId)
            anchor = index;
        if (column[index] == id)
            target = index;
    }
    if (anchor == column.size() || target == column.size()) {
        SelectOnly(scope, eventId, id);
        return;
    }
    m_selectedIds.clear();
    for (std::size_t index = (std::min)(anchor, target);
         index <= (std::max)(anchor, target); ++index)
        m_selectedIds.push_back(column[index]);
    m_selectedEventId = eventId;
}

void EventSheetPanel::SelectAll(const EventSheet& sheet)
{
    m_selectedIds.clear();
    if (m_selectionScope == SelectionScope::Conditions ||
        m_selectionScope == SelectionScope::Actions) {
        const Event* event = sheet.FindEvent(m_selectedEventId);
        if (event != nullptr) {
            if (m_selectionScope == SelectionScope::Conditions)
                for (const Condition& condition : event->conditions)
                    m_selectedIds.push_back(condition.id);
            else
                for (const Action& action : event->actions)
                    m_selectedIds.push_back(action.id);
        }
        if (m_selectedIds.empty()) {
            m_selectionScope = SelectionScope::None;
            m_anchorId = 0;
            return;
        }
    } else {
        m_selectionScope = SelectionScope::Events;
        for (const Event& event : sheet.events)
            m_selectedIds.push_back(event.id);
        if (!sheet.events.empty())
            m_selectedEventId = sheet.events.back().id;
    }
    m_anchorId = m_selectedIds.front();
}

void EventSheetPanel::PruneSelection(const EventSheet& sheet)
{
    const auto exists = [&sheet, this](const std::uint64_t id) {
        switch (m_selectionScope) {
        case SelectionScope::Events: return sheet.FindEvent(id) != nullptr;
        case SelectionScope::Conditions:
            for (const Event& event : sheet.events)
                for (const Condition& condition : event.conditions)
                    if (condition.id == id)
                        return true;
            return false;
        case SelectionScope::Actions:
            for (const Event& event : sheet.events)
                for (const Action& action : event.actions)
                    if (action.id == id)
                        return true;
            return false;
        case SelectionScope::None: return false;
        }
        return false;
    };
    std::erase_if(m_selectedIds, [&exists](const std::uint64_t id) { return !exists(id); });
    std::erase_if(m_collapsed, [&sheet](const std::uint64_t id) {
        return sheet.FindEvent(id) == nullptr;
    });
    if (m_selectedIds.empty()) {
        m_selectionScope = SelectionScope::None;
        m_anchorId = 0;
    } else if (!exists(m_anchorId)) {
        m_anchorId = 0;
    }
    if (m_selectedEventId != 0 && sheet.FindEvent(m_selectedEventId) == nullptr)
        m_selectedEventId = 0;
    if (m_selectionScope == SelectionScope::Events && m_selectedEventId == 0 &&
        !m_selectedIds.empty())
        m_selectedEventId = m_selectedIds.back();
}

std::string EventSheetPanel::ReadClipboardText() const
{
    // ImGui returns null when the host has no clipboard callbacks (headless
    // runs); the in-memory copy is the fallback.
    if (const char* text = ImGui::GetClipboardText())
        return text;
    return m_localClipboardText;
}

void EventSheetPanel::WriteClipboardText(const std::string& text)
{
    m_localClipboardText = text;
    ImGui::SetClipboardText(text.c_str());
}

const EventClipboardPayload* EventSheetPanel::CachedClipboard()
{
    if (!m_clipboardCached) {
        m_clipboardCached = true;
        m_clipboardError.clear();
        m_clipboard = ParseEventClipboard(ReadClipboardText(), &m_clipboardError);
    }
    return m_clipboard ? &*m_clipboard : nullptr;
}

void EventSheetPanel::InvalidateClipboardCache()
{
    m_clipboardCached = false;
    m_clipboard.reset();
    m_clipboardError.clear();
}

EventClipboardObjectContext EventSheetPanel::ObjectContext(Scene& scene) const
{
    EventClipboardObjectContext context;
    context.destinationOrigin = m_sceneOrigin;
    for (const SceneObject& object : scene.Objects())
        context.objects.emplace(object.id, object.name);
    return context;
}

void EventSheetPanel::CopySelection(Scene& scene)
{
    if (m_selectionScope == SelectionScope::None || m_selectedIds.empty())
        return;
    std::map<std::uint64_t, std::string> objectNames;
    for (const SceneObject& object : scene.Objects())
        objectNames.emplace(object.id, object.name);
    EventClipboardPayload payload;
    switch (m_selectionScope) {
    case SelectionScope::Events:
        payload = CopyEvents(scene.Events(), m_selectedIds, m_sceneOrigin, objectNames);
        break;
    case SelectionScope::Conditions:
        payload = CopyConditions(scene.Events(), m_selectedIds, m_sceneOrigin, objectNames);
        break;
    case SelectionScope::Actions:
        payload = CopyActions(scene.Events(), m_selectedIds, m_sceneOrigin, objectNames);
        break;
    case SelectionScope::None: return;
    }
    if (PayloadCount(payload) == 0)
        return;
    WriteClipboardText(SerializeEventClipboard(payload));
    InvalidateClipboardCache();
    m_statusMessage = "Copied " + std::to_string(PayloadCount(payload)) + " " +
        PayloadNoun(payload) + (PayloadCount(payload) == 1 ? "" : "s");
}

void EventSheetPanel::CutSelection(Scene& scene)
{
    if (m_selectionScope == SelectionScope::None || m_selectedIds.empty())
        return;
    CopySelection(scene);
    RemoveSelection();
}

void EventSheetPanel::PasteSelection(Scene& scene, const std::uint64_t eventId,
                                     const std::uint64_t afterRowId)
{
    if (m_pending.kind != EditKind::None)
        return;
    const EventClipboardPayload* payload = CachedClipboard();
    if (payload == nullptr) {
        m_statusMessage = m_clipboardError.empty() ? "The clipboard is empty."
                                                   : m_clipboardError;
        return;
    }
    if (payload->kind == EventClipboardKind::Event) {
        PasteEventSelection(scene, m_selectionScope == SelectionScope::Events &&
                !m_selectedIds.empty() ? m_selectedIds.back() : eventId);
        return;
    }
    if (eventId == 0) {
        m_statusMessage = "Select an event or a row to paste into";
        return;
    }
    PendingEdit pending;
    pending.kind = EditKind::PasteRows;
    pending.eventId = eventId;
    pending.rowId = afterRowId;
    pending.payload = *payload;
    pending.objectContext = ObjectContext(scene);
    m_pending = std::move(pending);
}

void EventSheetPanel::PasteEventSelection(Scene& scene, const std::uint64_t afterEventId)
{
    if (m_pending.kind != EditKind::None)
        return;
    const EventClipboardPayload* payload = CachedClipboard();
    if (payload == nullptr) {
        m_statusMessage = m_clipboardError.empty() ? "The clipboard is empty."
                                                   : m_clipboardError;
        return;
    }
    if (payload->kind != EventClipboardKind::Event) {
        m_statusMessage = "The clipboard does not hold events.";
        return;
    }
    PendingEdit pending;
    pending.kind = EditKind::PasteEvents;
    pending.eventId = afterEventId;
    pending.payload = *payload;
    pending.objectContext = ObjectContext(scene);
    m_pending = std::move(pending);
}

void EventSheetPanel::DuplicateSelection()
{
    if (m_selectionScope == SelectionScope::None || m_selectedIds.empty() ||
        m_pending.kind != EditKind::None)
        return;
    PendingEdit pending;
    pending.kind = EditKind::DuplicateSelection;
    pending.eventId = m_selectedEventId;
    pending.ids = m_selectedIds;
    m_pending = std::move(pending);
}

void EventSheetPanel::RemoveSelection()
{
    if (m_selectionScope == SelectionScope::None || m_selectedIds.empty() ||
        m_pending.kind != EditKind::None)
        return;
    PendingEdit pending;
    pending.kind = EditKind::RemoveSelection;
    pending.eventId = m_selectedEventId;
    pending.ids = m_selectedIds;
    m_pending = std::move(pending);
}

void EventSheetPanel::OpenPrimaryRow(Scene& scene)
{
    if (m_selectionScope != SelectionScope::Conditions &&
        m_selectionScope != SelectionScope::Actions)
        return;
    if (m_selectedIds.empty())
        return;
    const std::uint64_t rowId = m_selectedIds.back();
    Event* event = scene.Events().FindEvent(m_selectedEventId);
    if (event == nullptr)
        return;
    if (m_selectionScope == SelectionScope::Conditions) {
        for (Condition& condition : event->conditions) {
            if (condition.id == rowId) {
                m_picker.OpenForCondition(event->id, condition);
                return;
            }
        }
    } else {
        for (Action& action : event->actions) {
            if (action.id == rowId) {
                m_picker.OpenForAction(event->id, action);
                return;
            }
        }
    }
}

std::size_t EventSheetPanel::HoveredEventIndex(const EventSheet& sheet, const float y,
                                               const float originY) const
{
    if (m_offsets.empty())
        return EventSheet::npos;
    const auto found = std::upper_bound(m_offsets.begin(), m_offsets.end(), y - originY);
    if (found == m_offsets.begin())
        return EventSheet::npos;
    std::size_t index = static_cast<std::size_t>(found - m_offsets.begin() - 1);
    if (index >= sheet.events.size())
        return EventSheet::npos;
    while (index > 0 && m_hidden[index])
        --index;
    return m_hidden[index] ? EventSheet::npos : index;
}

void EventSheetPanel::UpdateEventDrag(Scene& scene, const EventSheetPanelContext& context,
                                      const float originX, const float originY,
                                      const float width, const float rowHeight)
{
    if (m_dragMode == DragMode::None)
        return;
    EventSheet& sheet = scene.Events();
    const ImGuiIO& io = ImGui::GetIO();
    const auto cancelDrag = [this]() {
        m_dragMode = DragMode::None;
        m_dragKind = DragKind::None;
        m_dropTarget = EventDropTarget{};
        m_rowDropEventId = 0;
        m_rowDropAfterId = 0;
        m_rowDropValid = false;
        m_dragLabel.clear();
        m_dragLabelWidth = 0.0F;
        m_dragGrabOffsetY = 0.0F;
    };
    if (context.readOnly || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        cancelDrag();
        return;
    }
    if (m_dragMode == DragMode::Pending) {
        const float dx = io.MousePos.x - m_dragStartX;
        const float dy = io.MousePos.y - m_dragStartY;
        if (dx * dx + dy * dy < 16.0F) { // 4 px
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
                m_dragMode = DragMode::None;
            return;
        }
        m_dragMode = DragMode::Active;
        m_dragCopy = io.KeyCtrl || io.KeySuper;
    }
    m_dragCopy = io.KeyCtrl || io.KeySuper;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        // Release: one edit through the pending path (one undo step).
        if (m_pending.kind == EditKind::None) {
            if (m_dragKind == DragKind::Row) {
                if (m_rowDropEventId != 0 && m_rowDropValid) {
                    PendingEdit pending;
                    pending.kind = EditKind::DropRows;
                    pending.eventId = m_rowDropEventId;
                    pending.rowId = m_rowDropAfterId;
                    pending.copy = m_dragCopy;
                    pending.ids = m_selectionScope == m_rowDragScope &&
                            IsSelected(m_dragSourceId)
                        ? m_selectedIds : std::vector<std::uint64_t>{m_dragSourceId};
                    std::map<std::uint64_t, std::string> objectNames;
                    for (const SceneObject& object : scene.Objects())
                        objectNames.emplace(object.id, object.name);
                    pending.payload = m_rowDragScope == SelectionScope::Conditions
                        ? CopyConditions(sheet, pending.ids, m_sceneOrigin, objectNames)
                        : CopyActions(sheet, pending.ids, m_sceneOrigin, objectNames);
                    pending.objectContext = ObjectContext(scene);
                    m_pending = std::move(pending);
                }
            } else if (m_dropTarget.valid) {
                PendingEdit pending;
                pending.kind = EditKind::DropEvent;
                pending.eventId = m_dragSourceId;
                pending.ids = {m_dropTarget.insertIndex};
                pending.rowId = m_dropTarget.depth;
                pending.copy = m_dragCopy;
                if (m_dragCopy)
                    pending.payload.events = sheet.CopySubtree(m_dragSourceId);
                m_pending = std::move(pending);
            }
        }
        m_dragMode = DragMode::None;
        m_dragKind = DragKind::None;
        m_dropTarget = EventDropTarget{};
        m_rowDropEventId = 0;
        m_rowDropAfterId = 0;
        m_rowDropValid = false;
        m_dragLabel.clear();
        m_dragLabelWidth = 0.0F;
        m_dragGrabOffsetY = 0.0F;
        return;
    }
    // Auto-scroll near the table edges; the speed grows toward the edge.
    const float viewTop = ImGui::GetWindowPos().y;
    const float viewBottom = viewTop + ImGui::GetWindowHeight();
    constexpr float kScrollZone = 40.0F;
    if (io.MousePos.y < viewTop + kScrollZone)
        ImGui::SetScrollY(ImGui::GetScrollY() -
                          (std::max)(2.0F, (viewTop + kScrollZone - io.MousePos.y) * 0.5F));
    else if (io.MousePos.y > viewBottom - kScrollZone)
        ImGui::SetScrollY(ImGui::GetScrollY() +
                          (std::max)(2.0F, (io.MousePos.y - viewBottom + kScrollZone) * 0.5F));

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    if (m_dragKind != DragKind::Row) {
        EventDropInput input;
        input.sourceId = m_dragSourceId;
        input.copy = io.KeyCtrl || io.KeySuper;
        input.hidden = &m_hidden;
        const std::size_t hovered = HoveredEventIndex(sheet, io.MousePos.y, originY);
        if (hovered != EventSheet::npos) {
            input.hoveredIndex = hovered;
            const float top = originY + m_offsets[hovered];
            const float height = (std::max)(m_heights[hovered], 1.0F);
            input.verticalFraction = std::clamp((io.MousePos.y - top) / height, 0.0F, 1.0F);
        } else if (io.MousePos.y < originY) {
            input.hoveredIndex = 0;
            input.verticalFraction = 0.0F;
        }
        input.horizontalDepth = (io.MousePos.x - originX) / kIndentWidth;
        m_dropTarget = ComputeEventDropTarget(sheet, input);

        const float lineY = originY + m_offsets[m_dropTarget.insertIndex];
        const float lineX = originX + static_cast<float>(m_dropTarget.depth) * kIndentWidth;
        const ImU32 lineColor = m_dropTarget.valid
            ? ImGui::GetColorU32(ImGuiCol_ButtonActive)
            : IM_COL32(230, 80, 80, 255);
        // Full-width boundary line with a depth tick, so the drop position
        // reads the same from anywhere in the row (like the reference UI).
        drawList->AddRectFilled({originX, lineY - 1.0F}, {originX + width, lineY + 1.0F},
                                lineColor, 1.0F);
        drawList->AddTriangleFilled({lineX, lineY - 5.0F}, {lineX, lineY + 5.0F},
                                   {lineX + 7.0F, lineY}, lineColor);
        if (!m_dropTarget.valid && !m_dropTarget.reason.empty())
            ImGui::SetTooltip("%s", m_dropTarget.reason.c_str());
    } else if (m_rowDropEventId != 0) {
        const std::size_t targetEvent = sheet.IndexOf(m_rowDropEventId);
        if (targetEvent != EventSheet::npos) {
            const float indent =
                static_cast<float>(sheet.events[targetEvent].depth) * kIndentWidth;
            const float leftX = originX + indent + kNumberGutter;
            const float usable = width - indent - kNumberGutter;
            const float columnWidth = usable * m_split - kColumnGap;
            const float rightX = leftX + columnWidth + kColumnGap;
            const float rightWidth = usable - columnWidth - kColumnGap;
            const bool conditions =
                m_rowDragScope == SelectionScope::Conditions;
            const float startX = conditions ? leftX : rightX;
            const float lineWidth = conditions ? columnWidth : rightWidth;
            const ImU32 color = m_rowDropValid
                ? ImGui::GetColorU32(ImGuiCol_ButtonActive)
                : IM_COL32(230, 80, 80, 255);
            drawList->AddRectFilled({startX, m_rowDropY - 1.0F},
                                    {startX + lineWidth, m_rowDropY + 1.0F}, color, 1.0F);
            drawList->AddTriangleFilled({startX, m_rowDropY - 5.0F},
                                       {startX, m_rowDropY + 5.0F},
                                       {startX + 7.0F, m_rowDropY}, color);
        }
    }
    // Ghost of the dragged block follows the pointer (width cached at drag
    // start, so this frame does no text measuring).
    const float ghostWidth = m_dragLabelWidth > 0.0F
        ? m_dragLabelWidth
        : ImGui::CalcTextSize(m_dragLabel.c_str()).x;
    const float ghostX = io.MousePos.x + 14.0F;
    const float ghostY = io.MousePos.y - m_dragGrabOffsetY + 2.0F;
    drawList->AddRectFilled({ghostX, ghostY}, {ghostX + 8.0F + ghostWidth, ghostY + rowHeight},
                            ImGui::GetColorU32(ImGuiCol_PopupBg, 0.92F), 3.0F);
    drawList->AddRect({ghostX, ghostY}, {ghostX + 8.0F + ghostWidth, ghostY + rowHeight},
                      ImGui::GetColorU32(ImGuiCol_Border), 3.0F);
    drawList->AddText({ghostX + 4.0F, ghostY}, ImGui::GetColorU32(ImGuiCol_Text),
                      m_dragLabel.c_str());
    if (m_dragCopy)
        ImGui::SetTooltip("Ctrl: copy on drop");
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
}

void EventSheetPanel::ApplyPendingEdit(EventSheet& sheet, EventSheetPanelOutput& output)
{
    const PendingEdit pending = m_pending;
    m_pending = PendingEdit{};
    const auto commit = [this, &sheet, &output]() {
        output.changed = true;
        output.after = sheet;
        m_layoutDirty = true;
        m_rows.clear();
    };
    switch (pending.kind) {
    case EditKind::None: return;
    case EditKind::AddEvent: sheet.AddEvent(); break;
    case EditKind::InsertEventAfter: sheet.InsertEventAfter(pending.eventId); break;
    case EditKind::AddChildEvent: {
        Event* child = sheet.AddChildEvent(pending.eventId);
        if (child == nullptr) {
            m_statusMessage = "Cannot add a sub-event: the depth limit is reached.";
            return;
        }
        SelectOnly(SelectionScope::Events, child->id, child->id);
        break;
    }
    case EditKind::IndentEvent:
        if (!sheet.Indent(pending.eventId)) {
            m_statusMessage =
                "Cannot indent: there is no previous sibling, or the depth limit is reached.";
            return;
        }
        break;
    case EditKind::OutdentEvent:
        if (!sheet.Outdent(pending.eventId)) {
            m_statusMessage = "Only the last child can outdent; drag the event instead.";
            return;
        }
        break;
    case EditKind::MoveEventUp: sheet.MoveEvent(pending.eventId, -1); break;
    case EditKind::MoveEventDown: sheet.MoveEvent(pending.eventId, 1); break;
    case EditKind::ToggleEvent:
        if (Event* event = sheet.FindEvent(pending.eventId))
            event->enabled = !event->enabled;
        break;
    case EditKind::MoveConditionUp: sheet.MoveCondition(pending.eventId, pending.rowId, -1); break;
    case EditKind::MoveConditionDown: sheet.MoveCondition(pending.eventId, pending.rowId, 1); break;
    case EditKind::InvertCondition:
        if (Event* event = sheet.FindEvent(pending.eventId)) {
            for (Condition& condition : event->conditions) {
                if (condition.id == pending.rowId)
                    condition.negate = !condition.negate;
            }
        }
        break;
    case EditKind::MoveActionUp: sheet.MoveAction(pending.eventId, pending.rowId, -1); break;
    case EditKind::MoveActionDown: sheet.MoveAction(pending.eventId, pending.rowId, 1); break;
    case EditKind::RemoveSelection: {
        std::size_t removed = 0;
        if (m_selectionScope == SelectionScope::Events)
            removed = RemoveEvents(sheet, pending.ids);
        else if (m_selectionScope == SelectionScope::Conditions)
            removed = RemoveConditions(sheet, pending.eventId, pending.ids);
        else if (m_selectionScope == SelectionScope::Actions)
            removed = RemoveActions(sheet, pending.eventId, pending.ids);
        if (removed == 0)
            return;
        const char* noun = m_selectionScope == SelectionScope::Events ? "event"
            : m_selectionScope == SelectionScope::Conditions ? "condition" : "action";
        m_statusMessage = "Deleted " + std::to_string(removed) + " " + noun +
            (removed == 1 ? "" : "s");
        ClearSelection();
        break;
    }
    case EditKind::DuplicateSelection: {
        EventSheet candidate = sheet;
        std::vector<std::uint64_t> created;
        bool ok = true;
        std::string error;
        if (m_selectionScope == SelectionScope::Events) {
            EventClipboardEditResult edit = DuplicateEvents(candidate, pending.ids);
            ok = edit.ok;
            error = std::move(edit.error);
            created = std::move(edit.createdIds);
        } else if (m_selectionScope == SelectionScope::Conditions ||
                   m_selectionScope == SelectionScope::Actions) {
            for (const Event& event : sheet.events) {
                std::vector<std::uint64_t> ids;
                for (const std::uint64_t id : pending.ids) {
                    const bool inEvent = m_selectionScope == SelectionScope::Conditions
                        ? std::any_of(event.conditions.begin(), event.conditions.end(),
                                      [id](const Condition& row) { return row.id == id; })
                        : std::any_of(event.actions.begin(), event.actions.end(),
                                      [id](const Action& row) { return row.id == id; });
                    if (inEvent)
                        ids.push_back(id);
                }
                if (ids.empty())
                    continue;
                EventClipboardEditResult edit =
                    m_selectionScope == SelectionScope::Conditions
                    ? DuplicateConditions(candidate, event.id, ids)
                    : DuplicateActions(candidate, event.id, ids);
                if (!edit.ok) {
                    ok = false;
                    error = std::move(edit.error);
                    break;
                }
                created.insert(created.end(), edit.createdIds.begin(),
                               edit.createdIds.end());
            }
        }
        if (!ok) {
            m_statusMessage = error;
            return;
        }
        sheet = std::move(candidate);
        if (!created.empty()) {
            m_selectedIds = created;
            if (m_selectionScope == SelectionScope::Events)
                m_selectedEventId = created.back();
        }
        const std::size_t count = created.empty() ? pending.ids.size() : created.size();
        const char* noun = m_selectionScope == SelectionScope::Events ? "event"
            : m_selectionScope == SelectionScope::Conditions ? "condition" : "action";
        m_statusMessage = "Duplicated " + std::to_string(count) + " " + noun +
            (count == 1 ? "" : "s");
        break;
    }
    case EditKind::PasteRows: {
        const EventClipboardEditResult edit =
            pending.payload.kind == EventClipboardKind::Condition
            ? InsertConditions(sheet, pending.eventId, pending.rowId, pending.payload,
                               pending.objectContext)
            : InsertActions(sheet, pending.eventId, pending.rowId, pending.payload,
                            pending.objectContext);
        if (!edit.ok) {
            m_statusMessage = edit.error;
            return;
        }
        SetSelection(pending.payload.kind == EventClipboardKind::Condition
                ? SelectionScope::Conditions : SelectionScope::Actions,
            edit.createdIds);
        m_statusMessage = PasteStatus(pending.payload, edit);
        break;
    }
    case EditKind::PasteEvents: {
        const EventClipboardEditResult edit =
            InsertEvents(sheet, pending.eventId, pending.payload, pending.objectContext);
        if (!edit.ok) {
            m_statusMessage = edit.error;
            return;
        }
        SetSelection(SelectionScope::Events, edit.createdIds);
        if (!edit.createdIds.empty())
            m_selectedEventId = edit.createdIds.back();
        m_statusMessage = PasteStatus(pending.payload, edit);
        break;
    }
    case EditKind::DropEvent: {
        const std::size_t insertIndex =
            pending.ids.empty() ? sheet.events.size() : pending.ids.front();
        const auto depth = static_cast<std::uint8_t>(pending.rowId);
        std::uint64_t created = 0;
        if (pending.copy) {
            std::vector<Event> subtree = pending.payload.events;
            Event* root = sheet.InsertSubtree(insertIndex, depth, std::move(subtree));
            if (root == nullptr) {
                m_statusMessage = "The event cannot be copied there.";
                return;
            }
            created = root->id;
        } else {
            const std::size_t result = sheet.MoveSubtree(pending.eventId, insertIndex, depth);
            if (result == EventSheet::npos) {
                m_statusMessage = "The event cannot be moved there.";
                return;
            }
            created = sheet.events[result].id;
        }
        SelectOnly(SelectionScope::Events, created, created);
        const std::size_t children = sheet.SubtreeSize(created) - 1;
        m_statusMessage = std::string(pending.copy ? "Copied event" : "Moved event") +
            (children == 0 ? std::string()
                           : " with " + std::to_string(children) +
                                 (children == 1 ? " sub-event" : " sub-events"));
        break;
    }
    case EditKind::DropRows: {
        // Whole operation on a candidate: a failed insert never leaves the
        // rows removed from the real sheet.
        EventSheet candidate = sheet;
        Event* target = candidate.FindEvent(pending.eventId);
        if (target == nullptr) {
            m_statusMessage = "The target event no longer exists.";
            return;
        }
        const bool conditions = m_rowDragScope == SelectionScope::Conditions;
        const auto isMoving = [&pending](const std::uint64_t id) {
            return std::find(pending.ids.begin(), pending.ids.end(), id) !=
                pending.ids.end();
        };
        std::uint64_t after = pending.rowId;
        if (!pending.copy && after != 0 && isMoving(after)) {
            // The anchor row itself moves: paste after the nearest row above
            // it that stays.
            std::uint64_t replacement = 0;
            if (conditions) {
                for (const Condition& row : target->conditions) {
                    if (row.id == after)
                        break;
                    if (!isMoving(row.id))
                        replacement = row.id;
                }
            } else {
                for (const Action& row : target->actions) {
                    if (row.id == after)
                        break;
                    if (!isMoving(row.id))
                        replacement = row.id;
                }
            }
            after = replacement;
        }
        const std::size_t targetCount =
            conditions ? target->conditions.size() : target->actions.size();
        std::size_t movingFromTarget = 0;
        if (!pending.copy) {
            if (conditions) {
                for (const Condition& row : target->conditions)
                    if (isMoving(row.id))
                        ++movingFromTarget;
            } else {
                for (const Action& row : target->actions)
                    if (isMoving(row.id))
                        ++movingFromTarget;
            }
        }
        const std::size_t incoming =
            conditions ? pending.payload.conditions.size() : pending.payload.actions.size();
        const std::size_t maximum =
            conditions ? EventSheet::MaxConditionsPerEvent : EventSheet::MaxActionsPerEvent;
        if (targetCount - movingFromTarget + incoming > maximum) {
            m_statusMessage = "The event cannot hold that many rows.";
            return;
        }
        if (!pending.copy) {
            for (std::size_t index = 0; index < candidate.events.size(); ++index) {
                if (conditions)
                    RemoveConditions(candidate, candidate.events[index].id, pending.ids);
                else
                    RemoveActions(candidate, candidate.events[index].id, pending.ids);
            }
        }
        const EventClipboardEditResult edit = conditions
            ? InsertConditions(candidate, pending.eventId, after, pending.payload,
                               pending.objectContext)
            : InsertActions(candidate, pending.eventId, after, pending.payload,
                            pending.objectContext);
        if (!edit.ok) {
            m_statusMessage = edit.error;
            return;
        }
        sheet = std::move(candidate);
        SetSelection(conditions ? SelectionScope::Conditions : SelectionScope::Actions,
                     edit.createdIds);
        m_selectedEventId = pending.eventId;
        m_statusMessage = (pending.copy ? "Copied " : "Moved ") +
            std::to_string(incoming) + (conditions ? " condition" : " action") +
            (incoming == 1 ? "" : "s");
        break;
    }
    }
    commit();
}

EventSheetPanelOutput EventSheetPanel::Draw(Scene& scene, const EventSheetPanelContext& context)
{
    EventSheetPanelOutput output;
    m_sceneOrigin = context.sceneOrigin;
    EventSheet& sheet = scene.Events();
    if (sheet.events.empty()) {
        m_layoutDirty = true;
        ClearSelection();
        output.statusMessage = std::exchange(m_statusMessage, std::string());
        return output;
    }
    RefreshSentences(scene);

    // The cached clipboard is only kept while a popup is open; every menu
    // open or paste re-reads it once (never per frame).
    if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        InvalidateClipboardCache();

    const ImGuiIO& io = ImGui::GetIO();
    const bool command = io.KeyCtrl || io.KeySuper;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float rowHeight = RowHeight();
    ImGui::BeginChild("##EventTable", ImVec2(0.0F, 0.0F));
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x - style.ScrollbarSize;
    if (width != m_lastUsableWidth) {
        m_lastUsableWidth = width;
        m_layoutDirty = true; // wrapped row heights depend on the width
    }
    if (m_layoutDirty) {
        RebuildLayout(sheet, scene, width - kNumberGutter);
        m_layoutDirty = false;
    }
    // The row drop target is recorded while drawing rows; start each frame
    // empty so a stale target can never be applied.
    if (m_dragMode == DragMode::Active && m_dragKind == DragKind::Row) {
        m_rowDropEventId = 0;
        m_rowDropAfterId = 0;
        m_rowDropValid = false;
    }
    const float totalHeight =
        (m_offsets.empty() ? 0.0F : m_offsets.back()) + rowHeight + 8.0F;
    ImGui::Dummy(ImVec2(width, totalHeight));

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const float scrollY = ImGui::GetScrollY();
    const float viewHeight = ImGui::GetWindowHeight();

    std::size_t firstVisible = 0;
    if (!m_offsets.empty()) {
        const auto found = std::upper_bound(m_offsets.begin(), m_offsets.end(), scrollY);
        firstVisible = found == m_offsets.begin()
            ? 0
            : static_cast<std::size_t>(found - m_offsets.begin() - 1);
        firstVisible = (std::min)(firstVisible, sheet.events.size() - 1);
    }

    const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 dimTextColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 accentColor = ImGui::GetColorU32(ImGuiCol_ButtonActive);
    const ImU32 badgeColor = ImGui::GetColorU32(ImGuiCol_CheckMark);
    const ImU32 warningColor = IM_COL32(255, 190, 60, 255);
    const ImU32 background = ImGui::GetColorU32(ImGuiCol_FrameBg, 0.35F);
    const ImU32 disabledBackground = ImGui::GetColorU32(ImGuiCol_FrameBg, 0.15F);
    const ImU32 rowHover = ImGui::GetColorU32(ImGuiCol_HeaderHovered, 0.4F);
    const ImU32 selectedFill = ImGui::GetColorU32(ImGuiCol_HeaderActive, 0.3F);
    const ImU32 firedBackground = ImGui::GetColorU32(ImGuiCol_ButtonActive, 0.22F);

    for (std::size_t index = firstVisible; index < sheet.events.size(); ++index) {
        if (m_offsets[index] > scrollY + viewHeight)
            break;
        if (m_hidden[index])
            continue;
        Event& event = sheet.events[index];
        const float indent = static_cast<float>(event.depth) * kIndentWidth;
        const float eventLeft = origin.x + indent;
        const float eventWidth = width - indent;
        const float top = origin.y + m_offsets[index];
        const bool fired = context.firedEvents != nullptr &&
            std::find(context.firedEvents->begin(), context.firedEvents->end(), event.id) !=
                context.firedEvents->end();
        const float leftX = eventLeft + kNumberGutter;
        const float usable = eventWidth - kNumberGutter;
        const float columnWidth = usable * m_split - kColumnGap;
        const float rightX = leftX + columnWidth + kColumnGap;
        const float rightWidth = usable - columnWidth - kColumnGap;
        // The layout pass already measured this event with the same widths.
        const float eventHeight = m_heights[index];

        drawList->AddRectFilled({eventLeft, top}, {eventLeft + eventWidth, top + eventHeight},
                                fired ? firedBackground
                                      : (event.enabled ? background : disabledBackground),
                                4.0F);
        const ImVec2 mousePosition = io.MousePos;
        const bool pointerOverEvent =
            mousePosition.x >= eventLeft && mousePosition.x <= eventLeft + eventWidth &&
            mousePosition.y >= top && mousePosition.y <= top + eventHeight;
        if (pointerOverEvent)
            drawList->AddRectFilled({eventLeft, top}, {eventLeft + eventWidth, top + eventHeight},
                                    rowHover, 4.0F);
        ImGui::PushID(ImGuiId(event.id));
        const std::size_t rowCount =
            (std::max)(event.conditions.size(), event.actions.size());
        const bool eventSelected =
            m_selectionScope == SelectionScope::Events && IsSelected(event.id);
        if (eventSelected)
            AddDashedRect(drawList, {eventLeft + 1.0F, top + 1.0F},
                          {eventLeft + eventWidth - 1.0F, top + eventHeight - 1.0F}, accentColor);
        // Connector: a vertical guide at the parent column and a tick into
        // this event.
        if (event.depth > 0) {
            const float guideX = eventLeft - kIndentWidth * 0.5F;
            const ImU32 guideColor = ImGui::GetColorU32(ImGuiCol_ButtonActive, 0.45F);
            drawList->AddLine({guideX, top}, {guideX, top + eventHeight}, guideColor);
            drawList->AddLine({guideX, top + rowHeight * 0.5F}, {eventLeft, top + rowHeight * 0.5F},
                              guideColor);
        }
        // Collapse triangle (only events with children) and the number.
        const bool hasChildren = event.depth < EventSheet::MaxEventDepth &&
            index + 1 < sheet.events.size() && sheet.events[index + 1].depth > event.depth;
        float numberX = 6.0F;
        if (hasChildren) {
            const bool collapsed = m_collapsed.contains(event.id);
            const ImVec2 center{eventLeft + 10.0F, top + kEventPadding + rowHeight * 0.5F};
            const float size = 4.0F;
            if (collapsed)
                drawList->AddTriangleFilled({center.x - size * 0.5F, center.y - size},
                                            {center.x - size * 0.5F, center.y + size},
                                            {center.x + size * 0.5F, center.y}, dimTextColor);
            else
                drawList->AddTriangleFilled({center.x - size, center.y - size * 0.5F},
                                            {center.x + size, center.y - size * 0.5F},
                                            {center.x, center.y + size * 0.5F}, dimTextColor);
            numberX = 20.0F;
        }
        const std::string& number = m_numbers[index];
        drawList->AddText({eventLeft + numberX, top + kEventPadding}, dimTextColor,
                          number.c_str());
        if (hasChildren) {
            ImGui::PushID(-4);
            ImGui::SetCursorScreenPos({eventLeft + 4.0F, top + kEventPadding});
            ImGui::InvisibleButton("##collapse", ImVec2(14.0F, rowHeight));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                if (m_collapsed.erase(event.id) == 0)
                    m_collapsed.insert(event.id);
                m_layoutDirty = true;
            }
            ImGui::PopID();
        }

        bool rowHovered = false;
        float rowY = top + kEventPadding;
        for (std::size_t row = 0; row < rowCount; ++row) {
            const CachedRow* conditionRow = row < event.conditions.size()
                ? &Row(scene, event.conditions[row].id, event.conditions[row])
                : nullptr;
            const CachedRow* actionRow = row < event.actions.size()
                ? &Row(scene, event.actions[row].id, event.actions[row])
                : nullptr;
            const int conditionLines =
                conditionRow != nullptr ? WrappedLines(conditionRow->sentence, columnWidth) : 1;
            const int actionLines =
                actionRow != nullptr ? WrappedLines(actionRow->sentence, rightWidth) : 1;
            const float rowBlockHeight =
                static_cast<float>((std::max)(conditionLines, actionLines)) * rowHeight;
            if (row < event.conditions.size()) {
                Condition& condition = event.conditions[row];
                const CachedRow& cached = *conditionRow;
                const bool selectedRow = IsSelected(condition.id);
                const float indent = static_cast<float>(condition.depth) * 16.0F;
                // Warnings that need the neighbours: an empty container, and
                // a trigger once that is not the last of its group.
                std::string contextualWarning;
                if (IsConditionContainer(condition.kind) &&
                    EventSheet::ConditionSubtreeEnd(event.conditions, row) == row + 1)
                    contextualWarning =
                        "This container has no conditions inside it, so it never passes.";
                else if (condition.kind == ConditionKind::TriggerOnceWhileTrue &&
                         row + 1 < event.conditions.size() &&
                         event.conditions[row + 1].depth > condition.depth)
                    contextualWarning =
                        "Trigger once works best as the last condition of its group.";
                drawList->PushClipRect({leftX, rowY - 1.0F},
                                       {leftX + columnWidth, rowY + rowBlockHeight}, true);
                drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {leftX + indent, rowY},
                                  event.enabled ? textColor : dimTextColor,
                                  cached.sentence.c_str(), nullptr, columnWidth - indent);
                drawList->PopClipRect();
                if (cached.Incomplete())
                    drawList->AddCircleFilled({leftX + columnWidth - 6.0F, rowY + 7.0F}, 3.5F,
                                             badgeColor);
                else if (!cached.warning.empty() || !contextualWarning.empty())
                    drawList->AddCircleFilled({leftX + columnWidth - 6.0F, rowY + 7.0F}, 3.5F,
                                             warningColor);
                ImGui::PushID(ImGuiId(condition.id));
                ImGui::SetCursorScreenPos({leftX + indent, rowY});
                // The whole column is grabbable (not just the sentence), so a
                // drag can start anywhere in the row; the event menu still
                // owns the empty space below the add bar.
                const float conditionWidth = columnWidth - indent;
                ImGui::InvisibleButton("##condition", ImVec2(conditionWidth, rowBlockHeight));
                const bool hovered = ImGui::IsItemHovered();
                rowHovered = rowHovered || hovered;
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    if (io.KeyShift)
                        SelectRange(sheet, SelectionScope::Conditions, event.id, condition.id);
                    else if (io.KeyCtrl || io.KeySuper)
                        ToggleSelection(SelectionScope::Conditions, event.id, condition.id);
                    else
                        SelectOnly(SelectionScope::Conditions, event.id, condition.id);
                }
                if (hovered && !context.readOnly &&
                    ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                    m_picker.OpenForCondition(event.id, condition);
                if (!context.readOnly && m_dragMode == DragMode::None &&
                    ImGui::IsItemActive()) {
                    m_dragMode = DragMode::Pending;
                    m_dragKind = DragKind::Row;
                    m_dragSourceId = condition.id;
                    m_rowDragScope = SelectionScope::Conditions;
                    m_dragStartX = io.MousePos.x;
                    m_dragStartY = io.MousePos.y;
                    m_dragGrabOffsetY = io.MousePos.y - rowY;
                    m_dragLabel = IsSelected(condition.id) && m_selectedIds.size() > 1
                        ? std::to_string(m_selectedIds.size()) + " conditions"
                        : "1 condition";
                    m_dragLabelWidth = ImGui::CalcTextSize(m_dragLabel.c_str()).x;
                }
                if (m_dragMode == DragMode::Active && m_dragKind == DragKind::Row && hovered) {
                    m_rowDropEventId = event.id;
                    // Drop after this row when the pointer is in its lower
                    // half, before it in the upper half (reference-style).
                    const bool after = io.MousePos.y >= rowY + rowBlockHeight * 0.5F;
                    if (after) {
                        m_rowDropAfterId = condition.id;
                    } else if (row > 0) {
                        m_rowDropAfterId = event.conditions[row - 1].id;
                    } else {
                        m_rowDropAfterId = 0;
                    }
                    m_rowDropY = after ? rowY + rowBlockHeight : rowY;
                    m_rowDropValid = m_rowDragScope == SelectionScope::Conditions;
                }
                if (selectedRow) {
                    drawList->AddRectFilled({leftX, rowY - 1.0F},
                                            {leftX + columnWidth, rowY + rowBlockHeight},
                                            selectedFill, 3.0F);
                    AddDashedRect(drawList, {leftX - 2.0F, rowY - 1.0F},
                                  {leftX + columnWidth, rowY + rowBlockHeight}, accentColor);
                }
                if (hovered && cached.Incomplete())
                    ImGui::SetTooltip("Incomplete: %s", cached.reason.c_str());
                else if (hovered && (!cached.warning.empty() || !contextualWarning.empty()))
                    ImGui::SetTooltip("Warning: %s",
                                      !contextualWarning.empty() ? contextualWarning.c_str()
                                                                 : cached.warning.c_str());
                else if (hovered && ImGui::CalcTextSize(cached.sentence.c_str()).x > conditionWidth)
                    ImGui::SetTooltip("%s", cached.sentence.c_str());
                if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !selectedRow)
                    SelectOnly(SelectionScope::Conditions, event.id, condition.id);
                if (!context.readOnly && ImGui::BeginPopupContextItem("##conditionMenu")) {
                    if (ImGui::MenuItem("Edit", "Enter"))
                        m_picker.OpenForCondition(event.id, condition);
                    if (IsConditionContainer(condition.kind) &&
                        ImGui::MenuItem("Add condition inside", nullptr, false,
                                        !context.readOnly))
                        m_picker.OpenForNewConditionInContainer(event.id, condition.id);
                    if (ImGui::MenuItem("Copy", "Ctrl+C"))
                        CopySelection(scene);
                    if (ImGui::MenuItem("Cut", "Ctrl+X", false, !context.readOnly))
                        CutSelection(scene);
                    const EventClipboardPayload* clipboard = CachedClipboard();
                    const bool canPaste = clipboard != nullptr &&
                        clipboard->kind == EventClipboardKind::Condition;
                    if (ImGui::MenuItem("Paste", "Ctrl+V", false,
                                        canPaste && !context.readOnly))
                        PasteSelection(scene, event.id, condition.id);
                    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, !context.readOnly))
                        DuplicateSelection();
                    if (ImGui::MenuItem("Invert condition"))
                        RequestEdit(EditKind::InvertCondition, event.id, condition.id);
                    if (ImGui::MenuItem("Move up", nullptr, false, row > 0))
                        RequestEdit(EditKind::MoveConditionUp, event.id, condition.id);
                    if (ImGui::MenuItem("Move down", nullptr, false,
                                        row + 1 < event.conditions.size()))
                        RequestEdit(EditKind::MoveConditionDown, event.id, condition.id);
                    if (ImGui::MenuItem("Delete", "Del", false, !context.readOnly))
                        RemoveSelection();
                    ImGui::EndPopup();
                }
                ImGui::PopID();
                // A container can be filled after it is created: its own
                // add button sits right after the row text.
                if (!context.readOnly && IsConditionContainer(condition.kind)) {
                    const float buttonX =
                        leftX + indent + ImGui::CalcTextSize(cached.sentence.c_str()).x + 16.0F;
                    const float buttonWidth = ImGui::CalcTextSize("+ Add condition").x + 8.0F;
                    if (buttonX + buttonWidth < leftX + columnWidth) {
                        drawList->AddText({buttonX, rowY}, accentColor, "+ Add condition");
                        ImGui::PushID(ImGuiId(condition.id) ^ 0x5f3759df);
                        ImGui::SetCursorScreenPos({buttonX, rowY});
                        ImGui::InvisibleButton("##addInside",
                                               ImVec2(buttonWidth, rowBlockHeight));
                        if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
                            m_picker.OpenForNewConditionInContainer(event.id, condition.id);
                        ImGui::PopID();
                    }
                }
            }
            if (row < event.actions.size()) {
                Action& action = event.actions[row];
                const CachedRow& cached = *actionRow;
                const bool selectedRow = IsSelected(action.id);
                const bool createsEveryTick = event.conditions.empty() &&
                    action.kind == ActionKind::CreateObject;
                drawList->PushClipRect({rightX, rowY - 1.0F},
                                       {rightX + rightWidth, rowY + rowBlockHeight}, true);
                drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {rightX, rowY},
                                  event.enabled ? textColor : dimTextColor,
                                  cached.sentence.c_str(), nullptr, rightWidth);
                drawList->PopClipRect();
                if (cached.Incomplete())
                    drawList->AddCircleFilled({rightX + rightWidth - 6.0F, rowY + 7.0F}, 3.5F,
                                             badgeColor);
                else if (!cached.warning.empty())
                    drawList->AddCircleFilled({rightX + rightWidth - 6.0F, rowY + 7.0F}, 3.5F,
                                             warningColor);
                if (createsEveryTick)
                    drawList->AddCircleFilled({rightX + rightWidth - 16.0F, rowY + 7.0F}, 3.5F,
                                              warningColor);
                ImGui::PushID(ImGuiId(action.id));
                ImGui::SetCursorScreenPos({rightX, rowY});
                const float actionWidth = rightWidth;
                ImGui::InvisibleButton("##action", ImVec2(actionWidth, rowBlockHeight));
                const bool hovered = ImGui::IsItemHovered();
                rowHovered = rowHovered || hovered;
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    if (io.KeyShift)
                        SelectRange(sheet, SelectionScope::Actions, event.id, action.id);
                    else if (io.KeyCtrl || io.KeySuper)
                        ToggleSelection(SelectionScope::Actions, event.id, action.id);
                    else
                        SelectOnly(SelectionScope::Actions, event.id, action.id);
                }
                if (hovered && !context.readOnly &&
                    ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                    m_picker.OpenForAction(event.id, action);
                if (!context.readOnly && m_dragMode == DragMode::None &&
                    ImGui::IsItemActive()) {
                    m_dragMode = DragMode::Pending;
                    m_dragKind = DragKind::Row;
                    m_dragSourceId = action.id;
                    m_rowDragScope = SelectionScope::Actions;
                    m_dragStartX = io.MousePos.x;
                    m_dragStartY = io.MousePos.y;
                    m_dragGrabOffsetY = io.MousePos.y - rowY;
                    m_dragLabel = IsSelected(action.id) && m_selectedIds.size() > 1
                        ? std::to_string(m_selectedIds.size()) + " actions"
                        : "1 action";
                    m_dragLabelWidth = ImGui::CalcTextSize(m_dragLabel.c_str()).x;
                }
                if (m_dragMode == DragMode::Active && m_dragKind == DragKind::Row && hovered) {
                    m_rowDropEventId = event.id;
                    const bool after = io.MousePos.y >= rowY + rowBlockHeight * 0.5F;
                    if (after) {
                        m_rowDropAfterId = action.id;
                    } else if (row > 0) {
                        m_rowDropAfterId = event.actions[row - 1].id;
                    } else {
                        m_rowDropAfterId = 0;
                    }
                    m_rowDropY = after ? rowY + rowBlockHeight : rowY;
                    m_rowDropValid = m_rowDragScope == SelectionScope::Actions;
                }
                if (selectedRow) {
                    drawList->AddRectFilled({rightX, rowY - 1.0F},
                                            {rightX + rightWidth, rowY + rowBlockHeight},
                                            selectedFill, 3.0F);
                    AddDashedRect(drawList, {rightX - 2.0F, rowY - 1.0F},
                                  {rightX + rightWidth, rowY + rowBlockHeight}, accentColor);
                }
                if (hovered && cached.Incomplete())
                    ImGui::SetTooltip("Incomplete: %s", cached.reason.c_str());
                else if (hovered && !cached.warning.empty())
                    ImGui::SetTooltip("Warning: %s", cached.warning.c_str());
                else if (hovered && ImGui::CalcTextSize(cached.sentence.c_str()).x > actionWidth)
                    ImGui::SetTooltip("%s", cached.sentence.c_str());
                if (hovered && createsEveryTick)
                    ImGui::SetTooltip(
                        "This event has no conditions: it creates an instance every tick.");
                if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !selectedRow)
                    SelectOnly(SelectionScope::Actions, event.id, action.id);
                if (!context.readOnly && ImGui::BeginPopupContextItem("##actionMenu")) {
                    if (ImGui::MenuItem("Edit", "Enter"))
                        m_picker.OpenForAction(event.id, action);
                    if (ImGui::MenuItem("Copy", "Ctrl+C"))
                        CopySelection(scene);
                    if (ImGui::MenuItem("Cut", "Ctrl+X", false, !context.readOnly))
                        CutSelection(scene);
                    const EventClipboardPayload* clipboard = CachedClipboard();
                    const bool canPaste = clipboard != nullptr &&
                        clipboard->kind == EventClipboardKind::Action;
                    if (ImGui::MenuItem("Paste", "Ctrl+V", false,
                                        canPaste && !context.readOnly))
                        PasteSelection(scene, event.id, action.id);
                    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, !context.readOnly))
                        DuplicateSelection();
                    if (ImGui::MenuItem("Move up", nullptr, false, row > 0))
                        RequestEdit(EditKind::MoveActionUp, event.id, action.id);
                    if (ImGui::MenuItem("Move down", nullptr, false,
                                        row + 1 < event.actions.size()))
                        RequestEdit(EditKind::MoveActionDown, event.id, action.id);
                    if (ImGui::MenuItem("Delete", "Del", false, !context.readOnly))
                        RemoveSelection();
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            rowY += rowBlockHeight;
        }

        const float addY = rowY;
        drawList->AddText({leftX, addY}, accentColor, "+ Add condition");
        drawList->AddText({rightX, addY}, accentColor, "+ Add action");
        if (event.conditions.empty()) {
            // The event has no conditions, so it runs every tick. Show the
            // hint centered between the two add labels when it fits.
            constexpr const char* hint = "Runs every tick";
            const float hintWidth = ImGui::CalcTextSize(hint).x;
            const float leftEnd = leftX + ImGui::CalcTextSize("+ Add condition").x;
            const float rightStart = rightX;
            const float hintX = origin.x + width * 0.5F - hintWidth * 0.5F;
            if (hintX > leftEnd + 8.0F && hintX + hintWidth < rightStart - 8.0F)
                drawList->AddText({hintX, addY}, dimTextColor, hint);
        }
        ImGui::PushID(-1);
        ImGui::SetCursorScreenPos({leftX, addY});
        ImGui::InvisibleButton("##addCondition",
                               ImVec2(ImGui::CalcTextSize("+ Add condition").x + 8.0F, rowHeight));
        if (!context.readOnly && ImGui::IsItemHovered() &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            m_picker.OpenForNewCondition(event.id);
        if (!context.readOnly && ImGui::BeginPopupContextItem("##addConditionMenu")) {
            const EventClipboardPayload* clipboard = CachedClipboard();
            if (ImGui::MenuItem("Paste condition", "Ctrl+V", false,
                                clipboard != nullptr &&
                                    clipboard->kind == EventClipboardKind::Condition))
                PasteSelection(scene, event.id, 0);
            ImGui::EndPopup();
        }
        ImGui::PopID();
        ImGui::PushID(-2);
        ImGui::SetCursorScreenPos({rightX, addY});
        ImGui::InvisibleButton("##addAction",
                               ImVec2(ImGui::CalcTextSize("+ Add action").x + 8.0F, rowHeight));
        if (!context.readOnly && ImGui::IsItemHovered() &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            m_picker.OpenForNewAction(event.id);
        if (!context.readOnly && ImGui::BeginPopupContextItem("##addActionMenu")) {
            const EventClipboardPayload* clipboard = CachedClipboard();
            if (ImGui::MenuItem("Paste action", "Ctrl+V", false,
                                clipboard != nullptr &&
                                    clipboard->kind == EventClipboardKind::Action))
                PasteSelection(scene, event.id, 0);
            ImGui::EndPopup();
        }
        ImGui::PopID();
        // "+ Add sub-event" on the actions side, muted; only while the event
        // is hovered or selected so the table stays quiet.
        if (event.depth < EventSheet::MaxEventDepth &&
            (pointerOverEvent || eventSelected)) {
            const char* link = "+ Add sub-event";
            const float linkX = rightX + ImGui::CalcTextSize("+ Add action").x + 16.0F;
            drawList->AddText({linkX, addY}, dimTextColor, link);
            ImGui::PushID(-3);
            ImGui::SetCursorScreenPos({linkX, addY});
            ImGui::InvisibleButton("##addSubEvent",
                                   ImVec2(ImGui::CalcTextSize(link).x + 8.0F, rowHeight));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
                RequestEdit(EditKind::AddChildEvent, event.id);
            ImGui::PopID();
        }
        // The event-wide hit area comes last so the row and add-bar text win
        // the mouse inside it; everything else is event space.
        ImGui::SetCursorScreenPos({origin.x, top});
        ImGui::InvisibleButton("##event", ImVec2(eventWidth, eventHeight));
        const bool eventHovered = ImGui::IsItemHovered();
        // Empty column space during a row drag: append to that column.
        if (m_dragMode == DragMode::Active && m_dragKind == DragKind::Row && eventHovered) {
            if (io.MousePos.x >= leftX && io.MousePos.x <= leftX + columnWidth) {
                m_rowDropEventId = event.id;
                m_rowDropAfterId = 0;
                m_rowDropY = rowY;
                m_rowDropValid = m_rowDragScope == SelectionScope::Conditions;
            } else if (io.MousePos.x >= rightX && io.MousePos.x <= rightX + rightWidth) {
                m_rowDropEventId = event.id;
                m_rowDropAfterId = 0;
                m_rowDropY = rowY;
                m_rowDropValid = m_rowDragScope == SelectionScope::Actions;
            }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            if (io.KeyShift)
                SelectRange(sheet, SelectionScope::Events, event.id, event.id);
            else if (io.KeyCtrl || io.KeySuper)
                ToggleSelection(SelectionScope::Events, event.id, event.id);
            else
                SelectOnly(SelectionScope::Events, event.id, event.id);
        }
        // A drag of the event (with its subtree) starts after a 4 px move so
        // the plain click and double-click keep working.
        if (!context.readOnly && m_dragMode == DragMode::None && ImGui::IsItemActive()) {
            m_dragMode = DragMode::Pending;
            m_dragSourceId = event.id;
            m_dragStartX = io.MousePos.x;
            m_dragStartY = io.MousePos.y;
            m_dragGrabOffsetY = io.MousePos.y - top;
            m_dragLabel = m_numbers[index];
            const std::size_t subtree = sheet.SubtreeEnd(index) - index;
            if (subtree > 1)
                m_dragLabel += "  +" + std::to_string(subtree - 1);
            m_dragLabelWidth = ImGui::CalcTextSize(m_dragLabel.c_str()).x;
        }
        if (!context.readOnly && !rowHovered && eventHovered &&
            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            DuplicateSelection();
        // A right click over a row belongs to that row. Overlapping items all
        // report themselves as hovered, so the event menu is gated explicitly
        // instead of relying on hover priority.
        if (!context.readOnly && !rowHovered && eventHovered &&
            ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
            if (!(m_selectionScope == SelectionScope::Events && IsSelected(event.id)))
                SelectOnly(SelectionScope::Events, event.id, event.id);
            ImGui::OpenPopup("##eventMenu");
        }
        if (!context.readOnly && ImGui::BeginPopup("##eventMenu")) {
            const EventClipboardPayload* clipboard = CachedClipboard();
            const std::size_t subtreeEnd = sheet.SubtreeEnd(index);
            const bool lastChild = event.depth > 0 &&
                (subtreeEnd >= sheet.events.size() ||
                 sheet.events[subtreeEnd].depth < event.depth);
            bool hasPreviousSibling = false;
            for (std::size_t previous = index; previous > 0;) {
                --previous;
                if (sheet.events[previous].depth == event.depth) {
                    hasPreviousSibling = true;
                    break;
                }
                if (sheet.events[previous].depth < event.depth)
                    break;
            }
            if (ImGui::MenuItem("Copy event", "Ctrl+C"))
                CopySelection(scene);
            if (ImGui::MenuItem("Cut event", "Ctrl+X", false, !context.readOnly))
                CutSelection(scene);
            if (ImGui::MenuItem("Paste event below", "Ctrl+V", false,
                                clipboard != nullptr &&
                                    clipboard->kind == EventClipboardKind::Event))
                PasteEventSelection(scene, event.id);
            ImGui::Separator();
            if (ImGui::MenuItem("Paste condition", nullptr, false,
                                clipboard != nullptr &&
                                    clipboard->kind == EventClipboardKind::Condition))
                PasteSelection(scene, event.id, 0);
            if (ImGui::MenuItem("Paste action", nullptr, false,
                                clipboard != nullptr &&
                                    clipboard->kind == EventClipboardKind::Action))
                PasteSelection(scene, event.id, 0);
            ImGui::Separator();
            if (ImGui::MenuItem("Add event below"))
                RequestEdit(EditKind::InsertEventAfter, event.id);
            if (ImGui::MenuItem("Add sub-event", nullptr, false,
                                event.depth < EventSheet::MaxEventDepth))
                RequestEdit(EditKind::AddChildEvent, event.id);
            if (ImGui::MenuItem("Indent", "Tab", false,
                                hasPreviousSibling &&
                                    event.depth < EventSheet::MaxEventDepth))
                RequestEdit(EditKind::IndentEvent, event.id);
            if (ImGui::MenuItem("Outdent", "Shift+Tab", false, lastChild))
                RequestEdit(EditKind::OutdentEvent, event.id);
            if (hasChildren) {
                if (ImGui::MenuItem(m_collapsed.contains(event.id) ? "Expand" : "Collapse",
                                    "Left/Right")) {
                    if (m_collapsed.erase(event.id) == 0)
                        m_collapsed.insert(event.id);
                    m_layoutDirty = true;
                }
            }
            if (ImGui::MenuItem("Collapse all")) {
                for (std::size_t row = 0; row + 1 < sheet.events.size(); ++row) {
                    if (sheet.events[row + 1].depth > sheet.events[row].depth)
                        m_collapsed.insert(sheet.events[row].id);
                }
                m_layoutDirty = true;
            }
            if (ImGui::MenuItem("Expand all")) {
                m_collapsed.clear();
                m_layoutDirty = true;
            }
            if (ImGui::MenuItem("Duplicate event", "Ctrl+D", false, !context.readOnly))
                DuplicateSelection();
            if (ImGui::MenuItem(event.enabled ? "Disable event" : "Enable event"))
                RequestEdit(EditKind::ToggleEvent, event.id);
            if (ImGui::MenuItem("Move up", nullptr, false, index > 0))
                RequestEdit(EditKind::MoveEventUp, event.id);
            if (ImGui::MenuItem("Move down", nullptr, false, index + 1 < sheet.events.size()))
                RequestEdit(EditKind::MoveEventDown, event.id);
            if (ImGui::MenuItem("Delete event", "Del", false, !context.readOnly))
                RemoveSelection();
            ImGui::EndPopup();
        }
        // Dimmed while it is being dragged.
        if (m_dragMode == DragMode::Active && event.id == m_dragSourceId)
            drawList->AddRectFilled({eventLeft, top}, {eventLeft + eventWidth, top + eventHeight},
                                    IM_COL32(0, 0, 0, 96), 4.0F);
        ImGui::PopID();
    }

    // Full-width add bar after the last event.
    {
        const float top = origin.y + m_offsets.back() + 4.0F;
        ImGui::SetCursorScreenPos({origin.x, top});
        ImGui::InvisibleButton("##addEvent", ImVec2(width, rowHeight));
        const bool hovered = ImGui::IsItemHovered();
        drawList->AddRectFilled({origin.x, top}, {origin.x + width, top + rowHeight},
                                hovered ? rowHover
                                        : ImGui::GetColorU32(ImGuiCol_FrameBg, 0.2F),
                                4.0F);
        drawList->AddText({origin.x + kNumberGutter, top}, accentColor, "+ Add event");
        if (!context.readOnly && ImGui::IsItemClicked(ImGuiMouseButton_Left))
            RequestEdit(EditKind::AddEvent, 0);
        if (!context.readOnly && ImGui::BeginPopupContextItem("##addEventMenu")) {
            const EventClipboardPayload* clipboard = CachedClipboard();
            if (ImGui::MenuItem("Paste event", "Ctrl+V", false,
                                clipboard != nullptr &&
                                    clipboard->kind == EventClipboardKind::Event))
                PasteEventSelection(scene, 0);
            ImGui::EndPopup();
        }
    }

    // Draggable column split, drawn last so it wins the mouse in its strip.
    ImGui::SetCursorScreenPos(
        {origin.x + kNumberGutter + (width - kNumberGutter) * m_split - 2.0F, origin.y});
    ImGui::InvisibleButton("##columnSplit", ImVec2(4.0F, ImGui::GetWindowHeight()));
    if (ImGui::IsItemActive() && width > kNumberGutter) {
        m_splitManual = true;
        const float previous = m_split;
        m_split = std::clamp(m_split + ImGui::GetIO().MouseDelta.x / (width - kNumberGutter),
                             kMinimumSplit, 1.0F - kMinimumSplit);
        if (m_split != previous)
            m_layoutDirty = true; // rows may wrap differently
    }
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

    UpdateEventDrag(scene, context, origin.x, origin.y, width, rowHeight);

    // Selection count in the panel footer.
    if (!m_selectedIds.empty()) {
        const char* noun = m_selectionScope == SelectionScope::Events ? "event"
            : m_selectionScope == SelectionScope::Conditions ? "condition" : "action";
        const std::string label = std::to_string(m_selectedIds.size()) + " " + noun +
            (m_selectedIds.size() == 1 ? "" : "s") + " selected";
        const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
        const ImVec2 windowPosition = ImGui::GetWindowPos();
        const ImVec2 position{windowPosition.x + 8.0F,
            windowPosition.y + ImGui::GetWindowHeight() - textSize.y - 6.0F};
        drawList->AddRectFilled({position.x - 4.0F, position.y - 2.0F},
                                {position.x + textSize.x + 4.0F,
                                 position.y + textSize.y + 2.0F},
                                ImGui::GetColorU32(ImGuiCol_PopupBg, 0.85F), 3.0F);
        drawList->AddText(position, dimTextColor, label.c_str());
    }

    ImGui::EndChild();

    // Keyboard shortcuts and event navigation.
    const bool panelFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const bool popupOpen =
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (AllowEventSheetShortcuts(panelFocused, io.WantTextInput, popupOpen, context.readOnly)) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            ClearSelection();
        if (command && ImGui::IsKeyPressed(ImGuiKey_A, false))
            SelectAll(sheet);
        if (command && ImGui::IsKeyPressed(ImGuiKey_C, false))
            CopySelection(scene);
        if (!context.readOnly && command && ImGui::IsKeyPressed(ImGuiKey_X, false))
            CutSelection(scene);
        if (!context.readOnly && command && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
            if (m_selectionScope == SelectionScope::Events && !m_selectedIds.empty()) {
                PasteEventSelection(scene, m_selectedIds.back());
            } else {
                std::uint64_t after = 0;
                if (const EventClipboardPayload* payload = CachedClipboard()) {
                    if ((payload->kind == EventClipboardKind::Condition &&
                         m_selectionScope == SelectionScope::Conditions) ||
                        (payload->kind == EventClipboardKind::Action &&
                         m_selectionScope == SelectionScope::Actions))
                        after = m_selectedIds.empty() ? 0 : m_selectedIds.back();
                }
                PasteSelection(scene, m_selectedEventId, after);
            }
        }
        if (!context.readOnly && command && ImGui::IsKeyPressed(ImGuiKey_D, false))
            DuplicateSelection();
        if (!context.readOnly && ImGui::IsKeyPressed(ImGuiKey_Delete, false))
            RemoveSelection();
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
            OpenPrimaryRow(scene);

        std::ptrdiff_t selected = -1;
        for (std::size_t index = 0; index < sheet.events.size(); ++index) {
            if (sheet.events[index].id == m_selectedEventId)
                selected = static_cast<std::ptrdiff_t>(index);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && !sheet.events.empty()) {
            std::size_t next = selected < 0 ? 0 : static_cast<std::size_t>(selected) + 1;
            while (next < sheet.events.size() && m_hidden[next])
                ++next;
            if (next < sheet.events.size())
                SelectOnly(SelectionScope::Events, sheet.events[next].id, sheet.events[next].id);
        } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
            std::size_t previous =
                selected < 0 ? sheet.events.size() : static_cast<std::size_t>(selected);
            while (previous > 0) {
                --previous;
                if (!m_hidden[previous]) {
                    SelectOnly(SelectionScope::Events, sheet.events[previous].id,
                               sheet.events[previous].id);
                    break;
                }
            }
        } else if (m_selectionScope == SelectionScope::Events &&
                   selected != static_cast<std::ptrdiff_t>(-1)) {
            const std::size_t selectedIndex = static_cast<std::size_t>(selected);
            const std::uint64_t selectedId = sheet.events[selectedIndex].id;
            const bool expanded = !m_collapsed.contains(selectedId);
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
                if (expanded && sheet.ChildCount(selectedIndex) > 0) {
                    m_collapsed.insert(selectedId);
                    m_layoutDirty = true;
                } else {
                    m_collapsed.erase(selectedId);
                    m_layoutDirty = true;
                    const std::size_t parent = sheet.ParentIndex(selectedIndex);
                    if (parent != EventSheet::npos)
                        SelectOnly(SelectionScope::Events, sheet.events[parent].id,
                                   sheet.events[parent].id);
                }
            } else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
                if (!expanded) {
                    m_collapsed.erase(selectedId);
                    m_layoutDirty = true;
                } else if (selectedIndex + 1 < sheet.events.size() &&
                           sheet.events[selectedIndex + 1].depth >
                               sheet.events[selectedIndex].depth) {
                    SelectOnly(SelectionScope::Events, sheet.events[selectedIndex + 1].id,
                               sheet.events[selectedIndex + 1].id);
                }
            }
        }
        if (m_selectionScope == SelectionScope::Events && m_selectedEventId != 0 &&
            ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
            if (io.KeyShift)
                RequestEdit(EditKind::OutdentEvent, m_selectedEventId);
            else
                RequestEdit(EditKind::IndentEvent, m_selectedEventId);
        }
    }

    if (m_pending.kind != EditKind::None) {
        output.before = sheet;
        ApplyPendingEdit(sheet, output);
        PruneSelection(sheet);
    }

    if (context.browsedTexturePath != nullptr)
        m_picker.SetBrowsedTexture(*context.browsedTexturePath);
    if (const auto picked = m_picker.Draw(scene, context.sceneNames)) {
        output.before = sheet;
        if (picked->rowId == 0) {
            if (picked->condition) {
                Condition* condition = picked->parentConditionId != 0
                    ? sheet.AddChildCondition(picked->eventId, picked->parentConditionId)
                    : sheet.AddCondition(picked->eventId);
                if (condition == nullptr && picked->parentConditionId != 0)
                    condition = sheet.AddCondition(picked->eventId);
                if (condition != nullptr) {
                    const std::uint64_t id = condition->id;
                    const std::uint8_t depth = condition->depth;
                    *condition = picked->conditionValue;
                    condition->id = id;
                    condition->depth = depth; // the slot decides the depth
                    SelectOnly(SelectionScope::Conditions, picked->eventId, id);
                }
            } else if (Action* action = sheet.AddAction(picked->eventId)) {
                const std::uint64_t id = action->id;
                *action = picked->actionValue;
                action->id = id;
                SelectOnly(SelectionScope::Actions, picked->eventId, id);
            }
        } else if (Event* event = sheet.FindEvent(picked->eventId)) {
            const std::uint64_t rowId = picked->rowId;
            if (picked->condition) {
                for (Condition& condition : event->conditions) {
                    if (condition.id == rowId) {
                        const std::uint8_t depth = condition.depth;
                        condition = picked->conditionValue;
                        condition.id = rowId;
                        condition.depth = depth; // editing never re-parents a row
                    }
                }
            } else {
                for (Action& action : event->actions) {
                    if (action.id == rowId) {
                        action = picked->actionValue;
                        action.id = rowId;
                    }
                }
            }
        }
        output.changed = true;
        output.after = sheet;
        m_layoutDirty = true;
        m_rows.clear();
    }
    output.textureBrowseRequested = m_picker.TakeTextureBrowseRequest();
    output.statusMessage = std::exchange(m_statusMessage, std::string());
    return output;
}

} // namespace eg::editor
