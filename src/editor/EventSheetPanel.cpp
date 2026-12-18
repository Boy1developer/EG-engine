#include <eg/editor/EventSheetPanel.hpp>

#include <eg/engine/EventAnalysis.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/Expression.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/Scene.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace eg::editor {

namespace {

constexpr float kEventPadding = 6.0F;
constexpr float kNumberGutter = 28.0F;
constexpr float kColumnGap = 8.0F;
constexpr float kMinimumSplit = 0.2F;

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
    m_selectedEventId = 0;
    m_pending = PendingEdit{};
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
    // The columns are split exactly in the middle (the splitter can still be
    // dragged); rows wrap instead of being clipped.
    const float rowHeight = RowHeight();
    const float conditionWidth = usableWidth * m_split - kColumnGap;
    const float actionWidth = usableWidth - conditionWidth - kColumnGap;
    m_offsets.assign(sheet.events.size() + 1, 0.0F);
    m_numbers.resize(sheet.events.size());
    float total = 0.0F;
    for (std::size_t index = 0; index < sheet.events.size(); ++index) {
        m_offsets[index] = total;
        m_numbers[index] = std::to_string(index + 1);
        total += EventHeight(sheet.events[index], rowHeight, conditionWidth, actionWidth,
                             scene) +
            4.0F;
    }
    m_offsets.back() = total;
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
    const std::string expressionError = FirstExpressionError(condition.value, row.warning);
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

void EventSheetPanel::ApplyPendingEdit(EventSheet& sheet, EventSheetPanelOutput& output)
{
    const PendingEdit pending = m_pending;
    m_pending = PendingEdit{};
    switch (pending.kind) {
    case EditKind::None: return;
    case EditKind::AddEvent: sheet.AddEvent(); break;
    case EditKind::InsertEventAfter: sheet.InsertEventAfter(pending.eventId); break;
    case EditKind::RemoveEvent:
        if (m_selectedEventId == pending.eventId)
            m_selectedEventId = 0;
        sheet.RemoveEvent(pending.eventId);
        break;
    case EditKind::MoveEventUp: sheet.MoveEvent(pending.eventId, -1); break;
    case EditKind::MoveEventDown: sheet.MoveEvent(pending.eventId, 1); break;
    case EditKind::DuplicateEvent: sheet.DuplicateEvent(pending.eventId); break;
    case EditKind::ToggleEvent:
        if (Event* event = sheet.FindEvent(pending.eventId))
            event->enabled = !event->enabled;
        break;
    case EditKind::RemoveCondition:
        sheet.RemoveCondition(pending.eventId, pending.rowId);
        break;
    case EditKind::MoveConditionUp: sheet.MoveCondition(pending.eventId, pending.rowId, -1); break;
    case EditKind::MoveConditionDown: sheet.MoveCondition(pending.eventId, pending.rowId, 1); break;
    case EditKind::DuplicateCondition:
        sheet.DuplicateCondition(pending.eventId, pending.rowId);
        break;
    case EditKind::InvertCondition:
        if (Event* event = sheet.FindEvent(pending.eventId)) {
            for (Condition& condition : event->conditions) {
                if (condition.id == pending.rowId)
                    condition.negate = !condition.negate;
            }
        }
        break;
    case EditKind::RemoveAction: sheet.RemoveAction(pending.eventId, pending.rowId); break;
    case EditKind::MoveActionUp: sheet.MoveAction(pending.eventId, pending.rowId, -1); break;
    case EditKind::MoveActionDown: sheet.MoveAction(pending.eventId, pending.rowId, 1); break;
    case EditKind::DuplicateAction: sheet.DuplicateAction(pending.eventId, pending.rowId); break;
    }
    output.changed = true;
    output.after = sheet;
    m_layoutDirty = true;
    m_rows.clear();
}

EventSheetPanelOutput EventSheetPanel::Draw(Scene& scene, const EventSheetPanelContext& context)
{
    EventSheetPanelOutput output;
    EventSheet& sheet = scene.Events();
    if (sheet.events.empty()) {
        m_layoutDirty = true;
        return output;
    }
    RefreshSentences(scene);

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
    const ImU32 firedBackground = ImGui::GetColorU32(ImGuiCol_ButtonActive, 0.22F);

    for (std::size_t index = firstVisible; index < sheet.events.size(); ++index) {
        if (m_offsets[index] > scrollY + viewHeight)
            break;
        Event& event = sheet.events[index];
        const float top = origin.y + m_offsets[index];
        const bool selected = event.id == m_selectedEventId;
        const bool fired = context.firedEvents != nullptr &&
            std::find(context.firedEvents->begin(), context.firedEvents->end(), event.id) !=
                context.firedEvents->end();
        const float leftX = origin.x + kNumberGutter;
        const float usable = width - kNumberGutter;
        const float columnWidth = usable * m_split - kColumnGap;
        const float rightX = leftX + columnWidth + kColumnGap;
        const float rightWidth = usable - columnWidth - kColumnGap;
        const float eventHeight =
            EventHeight(event, rowHeight, columnWidth, rightWidth, scene);

        drawList->AddRectFilled({origin.x, top}, {origin.x + width, top + eventHeight},
                                fired ? firedBackground
                                      : (event.enabled ? background : disabledBackground),
                                4.0F);
        const ImVec2 mousePosition = ImGui::GetIO().MousePos;
        if (mousePosition.x >= origin.x && mousePosition.x <= origin.x + width &&
            mousePosition.y >= top && mousePosition.y <= top + eventHeight)
            drawList->AddRectFilled({origin.x, top}, {origin.x + width, top + eventHeight},
                                    rowHover, 4.0F);
        ImGui::PushID(ImGuiId(event.id));
        const std::size_t rowCount =
            (std::max)(event.conditions.size(), event.actions.size());
        if (selected)
            AddDashedRect(drawList, {origin.x + 1.0F, top + 1.0F},
                          {origin.x + width - 1.0F, top + eventHeight - 1.0F}, accentColor);
        const std::string& number = m_numbers[index];
        drawList->AddText({origin.x + 6.0F, top + kEventPadding}, dimTextColor, number.c_str());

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
                drawList->PushClipRect({leftX, rowY - 1.0F},
                                       {leftX + columnWidth, rowY + rowBlockHeight}, true);
                drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {leftX, rowY},
                                  event.enabled ? textColor : dimTextColor,
                                  cached.sentence.c_str(), nullptr, columnWidth);
                drawList->PopClipRect();
                if (cached.Incomplete())
                    drawList->AddCircleFilled({leftX + columnWidth - 6.0F, rowY + 7.0F}, 3.5F,
                                             badgeColor);
                else if (!cached.warning.empty())
                    drawList->AddCircleFilled({leftX + columnWidth - 6.0F, rowY + 7.0F}, 3.5F,
                                             warningColor);
                ImGui::PushID(ImGuiId(condition.id));
                ImGui::SetCursorScreenPos({leftX, rowY});
                // The row only claims the width of its text: the rest of the
                // event counts as empty space for the event context menu.
                const float conditionWidth =
                    (std::min)(columnWidth, ImGui::CalcTextSize(cached.sentence.c_str()).x + 8.0F);
                ImGui::InvisibleButton("##condition", ImVec2(conditionWidth, rowBlockHeight));
                const bool hovered = ImGui::IsItemHovered();
                rowHovered = rowHovered || hovered;
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    m_selectedEventId = event.id;
                    m_selectedRowId = condition.id;
                    if (!context.readOnly)
                        m_picker.OpenForCondition(event.id, condition);
                }
                if (m_selectedRowId == condition.id)
                    AddDashedRect(drawList, {leftX - 2.0F, rowY - 1.0F},
                                  {leftX + columnWidth, rowY + rowBlockHeight}, accentColor);
                if (hovered && cached.Incomplete())
                    ImGui::SetTooltip("Incomplete: %s", cached.reason.c_str());
                else if (hovered && !cached.warning.empty())
                    ImGui::SetTooltip("Warning: %s", cached.warning.c_str());
                else if (hovered && ImGui::CalcTextSize(cached.sentence.c_str()).x > conditionWidth)
                    ImGui::SetTooltip("%s", cached.sentence.c_str());
                if (!context.readOnly && ImGui::BeginPopupContextItem("##conditionMenu")) {
                    if (ImGui::MenuItem("Edit"))
                        m_picker.OpenForCondition(event.id, condition);
                    if (ImGui::MenuItem("Invert condition"))
                        RequestEdit(EditKind::InvertCondition, event.id, condition.id);
                    if (ImGui::MenuItem("Duplicate"))
                        RequestEdit(EditKind::DuplicateCondition, event.id, condition.id);
                    if (ImGui::MenuItem("Move up", nullptr, false, row > 0))
                        RequestEdit(EditKind::MoveConditionUp, event.id, condition.id);
                    if (ImGui::MenuItem("Move down", nullptr, false,
                                        row + 1 < event.conditions.size()))
                        RequestEdit(EditKind::MoveConditionDown, event.id, condition.id);
                    if (ImGui::MenuItem("Delete"))
                        RequestEdit(EditKind::RemoveCondition, event.id, condition.id);
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            if (row < event.actions.size()) {
                Action& action = event.actions[row];
                const CachedRow& cached = *actionRow;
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
                ImGui::PushID(ImGuiId(action.id));
                ImGui::SetCursorScreenPos({rightX, rowY});
                const float actionWidth =
                    (std::min)(rightWidth, ImGui::CalcTextSize(cached.sentence.c_str()).x + 8.0F);
                ImGui::InvisibleButton("##action", ImVec2(actionWidth, rowBlockHeight));
                const bool hovered = ImGui::IsItemHovered();
                rowHovered = rowHovered || hovered;
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    m_selectedEventId = event.id;
                    m_selectedRowId = action.id;
                    if (!context.readOnly)
                        m_picker.OpenForAction(event.id, action);
                }
                if (m_selectedRowId == action.id)
                    AddDashedRect(drawList, {rightX - 2.0F, rowY - 1.0F},
                                  {rightX + rightWidth, rowY + rowBlockHeight}, accentColor);
                if (hovered && cached.Incomplete())
                    ImGui::SetTooltip("Incomplete: %s", cached.reason.c_str());
                else if (hovered && !cached.warning.empty())
                    ImGui::SetTooltip("Warning: %s", cached.warning.c_str());
                else if (hovered && ImGui::CalcTextSize(cached.sentence.c_str()).x > actionWidth)
                    ImGui::SetTooltip("%s", cached.sentence.c_str());
                if (!context.readOnly && ImGui::BeginPopupContextItem("##actionMenu")) {
                    if (ImGui::MenuItem("Edit"))
                        m_picker.OpenForAction(event.id, action);
                    if (ImGui::MenuItem("Duplicate"))
                        RequestEdit(EditKind::DuplicateAction, event.id, action.id);
                    if (ImGui::MenuItem("Move up", nullptr, false, row > 0))
                        RequestEdit(EditKind::MoveActionUp, event.id, action.id);
                    if (ImGui::MenuItem("Move down", nullptr, false,
                                        row + 1 < event.actions.size()))
                        RequestEdit(EditKind::MoveActionDown, event.id, action.id);
                    if (ImGui::MenuItem("Delete"))
                        RequestEdit(EditKind::RemoveAction, event.id, action.id);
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
        ImGui::PopID();
        ImGui::PushID(-2);
        ImGui::SetCursorScreenPos({rightX, addY});
        ImGui::InvisibleButton("##addAction",
                               ImVec2(ImGui::CalcTextSize("+ Add action").x + 8.0F, rowHeight));
        if (!context.readOnly && ImGui::IsItemHovered() &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            m_picker.OpenForNewAction(event.id);
        ImGui::PopID();
        // The event-wide hit area comes last so the row and add-bar text win
        // the mouse inside it; everything else is event space.
        ImGui::SetCursorScreenPos({origin.x, top});
        ImGui::InvisibleButton("##event", ImVec2(width, eventHeight));
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
            m_selectedEventId = event.id;
        if (!context.readOnly && !rowHovered && ImGui::IsItemHovered() &&
            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            RequestEdit(EditKind::DuplicateEvent, event.id);
        // A right click over a row belongs to that row. Overlapping items all
        // report themselves as hovered, so the event menu is gated explicitly
        // instead of relying on hover priority.
        if (!context.readOnly && !rowHovered && ImGui::IsItemHovered() &&
            ImGui::IsMouseReleased(ImGuiMouseButton_Right))
            ImGui::OpenPopup("##eventMenu");
        if (!context.readOnly && ImGui::BeginPopup("##eventMenu")) {
            if (ImGui::MenuItem("Add event below"))
                RequestEdit(EditKind::InsertEventAfter, event.id);
            if (ImGui::MenuItem("Duplicate event"))
                RequestEdit(EditKind::DuplicateEvent, event.id);
            if (ImGui::MenuItem(event.enabled ? "Disable event" : "Enable event"))
                RequestEdit(EditKind::ToggleEvent, event.id);
            if (ImGui::MenuItem("Move up", nullptr, false, index > 0))
                RequestEdit(EditKind::MoveEventUp, event.id);
            if (ImGui::MenuItem("Move down", nullptr, false, index + 1 < sheet.events.size()))
                RequestEdit(EditKind::MoveEventDown, event.id);
            if (ImGui::MenuItem("Delete event"))
                RequestEdit(EditKind::RemoveEvent, event.id);
            ImGui::EndPopup();
        }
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

    ImGui::EndChild();

    // Keyboard navigation and Delete on the selected event.
    if (!context.readOnly && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::GetIO().WantTextInput && m_pending.kind == EditKind::None) {
        std::ptrdiff_t selected = -1;
        for (std::size_t index = 0; index < sheet.events.size(); ++index) {
            if (sheet.events[index].id == m_selectedEventId)
                selected = static_cast<std::ptrdiff_t>(index);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && !sheet.events.empty()) {
            const auto next = selected < 0
                ? 0
                : (std::min)(static_cast<std::size_t>(selected + 1), sheet.events.size() - 1);
            m_selectedEventId = sheet.events[next].id;
        } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && selected > 0) {
            m_selectedEventId = sheet.events[static_cast<std::size_t>(selected - 1)].id;
        } else if (ImGui::IsKeyPressed(ImGuiKey_Delete) && selected >= 0) {
            RequestEdit(EditKind::RemoveEvent, m_selectedEventId);
        }
    }

    if (m_pending.kind != EditKind::None) {
        output.before = sheet;
        ApplyPendingEdit(sheet, output);
    }

    if (context.browsedTexturePath != nullptr)
        m_picker.SetBrowsedTexture(*context.browsedTexturePath);
    if (const auto picked = m_picker.Draw(scene)) {
        output.before = sheet;
        if (picked->rowId == 0) {
            if (picked->condition) {
                if (Condition* condition = sheet.AddCondition(picked->eventId)) {
                    const std::uint64_t id = condition->id;
                    *condition = picked->conditionValue;
                    condition->id = id;
                }
            } else if (Action* action = sheet.AddAction(picked->eventId)) {
                const std::uint64_t id = action->id;
                *action = picked->actionValue;
                action->id = id;
            }
        } else if (Event* event = sheet.FindEvent(picked->eventId)) {
            const std::uint64_t rowId = picked->rowId;
            if (picked->condition) {
                for (Condition& condition : event->conditions) {
                    if (condition.id == rowId) {
                        condition = picked->conditionValue;
                        condition.id = rowId;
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
    return output;
}

} // namespace eg::editor
