#include <eg/editor/EventSheetPanel.hpp>

#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/Expression.hpp>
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

template <typename Row>
bool RowIncomplete(const Row& row, const Scene& scene)
{
    if (row.objectId != 0 && scene.FindObject(row.objectId) == nullptr)
        return true;
    if (row.otherObjectId != 0 && scene.FindObject(row.otherObjectId) == nullptr)
        return true;
    return false;
}

bool ConditionIncomplete(const Condition& condition, const Scene& scene)
{
    if (RowIncomplete(condition, scene))
        return true;
    if (condition.kind == ConditionKind::ObjectNumber ||
        condition.kind == ConditionKind::ObjectDistance)
        return condition.objectId == 0 || !Compiles(condition.value);
    return false;
}

bool ActionIncomplete(const Action& action, const Scene& scene)
{
    if (RowIncomplete(action, scene) || action.objectId == 0)
        return true;
    return std::any_of(action.args.begin(), action.args.end(),
                       [](const std::string& argument) { return !Compiles(argument); });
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

float EventSheetPanel::EventHeight(const Event& event, const float rowHeight) const
{
    const std::size_t rows = (std::max)(event.conditions.size(), event.actions.size());
    return kEventPadding + static_cast<float>(rows + 1) * rowHeight + 2.0F;
}

void EventSheetPanel::RebuildLayout(const EventSheet& sheet)
{
    const float rowHeight = RowHeight();
    m_offsets.assign(sheet.events.size() + 1, 0.0F);
    float total = 0.0F;
    for (std::size_t index = 0; index < sheet.events.size(); ++index) {
        m_offsets[index] = total;
        total += EventHeight(sheet.events[index], rowHeight) + 4.0F;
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
    return m_rows.emplace(id, CachedRow{DescribeCondition(scene, condition),
                                       ConditionIncomplete(condition, scene)})
        .first->second;
}

const EventSheetPanel::CachedRow& EventSheetPanel::Row(Scene& scene, const std::uint64_t id,
                                                       const Action& action)
{
    const auto found = m_rows.find(id);
    if (found != m_rows.end())
        return found->second;
    return m_rows
        .emplace(id, CachedRow{DescribeAction(scene, action), ActionIncomplete(action, scene)})
        .first->second;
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

void EventSheetPanel::DrawPlaceholderEditor()
{
    if (m_editorRequested) {
        ImGui::OpenPopup("Edit event row");
        m_editorRequested = false;
    }
    const ImVec2 workSize = ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSize(ImVec2(workSize.x * 0.5F, workSize.y * 0.4F), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Edit event row", nullptr,
                              ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextUnformatted(m_editorSummary.c_str());
        ImGui::Separator();
        ImGui::TextDisabled("The full condition/action editor arrives with the next step.");
        if (ImGui::Button("Close"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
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
    if (m_layoutDirty) {
        RebuildLayout(sheet);
        m_layoutDirty = false;
    }

    const ImGuiStyle& style = ImGui::GetStyle();
    const float rowHeight = RowHeight();
    ImGui::BeginChild("##EventTable", ImVec2(0.0F, 0.0F));
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x - style.ScrollbarSize;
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
    const ImU32 background = ImGui::GetColorU32(ImGuiCol_FrameBg, 0.35F);
    const ImU32 disabledBackground = ImGui::GetColorU32(ImGuiCol_FrameBg, 0.15F);
    const ImU32 rowHover = ImGui::GetColorU32(ImGuiCol_HeaderHovered, 0.4F);

    for (std::size_t index = firstVisible; index < sheet.events.size(); ++index) {
        if (m_offsets[index] > scrollY + viewHeight)
            break;
        Event& event = sheet.events[index];
        const float top = origin.y + m_offsets[index];
        const float eventHeight = EventHeight(event, rowHeight);
        const bool selected = event.id == m_selectedEventId;
        const float leftX = origin.x + kNumberGutter;
        const float usable = width - kNumberGutter;
        const float columnWidth = usable * m_split - kColumnGap;
        const float rightX = leftX + columnWidth + kColumnGap;
        const float rightWidth = usable - columnWidth - kColumnGap;

        drawList->AddRectFilled({origin.x, top}, {origin.x + width, top + eventHeight},
                                event.enabled ? background : disabledBackground, 4.0F);
        ImGui::PushID(ImGuiId(event.id));
        const std::size_t rowCount =
            (std::max)(event.conditions.size(), event.actions.size());
        ImGui::SetCursorScreenPos({origin.x, top});
        ImGui::InvisibleButton("##event",
                               ImVec2(width, kEventPadding + static_cast<float>(rowCount) * rowHeight));
        const bool eventHovered = ImGui::IsItemHovered();
        if (eventHovered)
            drawList->AddRectFilled({origin.x, top}, {origin.x + width, top + eventHeight},
                                    rowHover, 4.0F);
        if (selected)
            AddDashedRect(drawList, {origin.x + 1.0F, top + 1.0F},
                          {origin.x + width - 1.0F, top + eventHeight - 1.0F}, accentColor);
        const std::string number = std::to_string(index + 1);
        drawList->AddText({origin.x + 6.0F, top + kEventPadding}, dimTextColor, number.c_str());
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
            m_selectedEventId = event.id;
        if (eventHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            m_editorRequested = true;
            m_editorIsCondition = true;
            m_editorEventId = event.id;
            m_editorRowId = 0;
            m_editorSummary = "Event " + std::to_string(event.id) + ": add a condition or action";
        }
        if (!context.readOnly && ImGui::BeginPopupContextItem("##eventMenu")) {
            if (ImGui::MenuItem("Add event below"))
                RequestEdit(EditKind::InsertEventAfter, event.id);
            if (ImGui::MenuItem("Duplicate event"))
                RequestEdit(EditKind::DuplicateEvent, event.id);
            if (ImGui::MenuItem(event.enabled ? "Disable event" : "Enable event"))
                RequestEdit(EditKind::ToggleEvent, event.id);
            if (ImGui::MenuItem("Move up"))
                RequestEdit(EditKind::MoveEventUp, event.id);
            if (ImGui::MenuItem("Move down"))
                RequestEdit(EditKind::MoveEventDown, event.id);
            if (ImGui::MenuItem("Delete event"))
                RequestEdit(EditKind::RemoveEvent, event.id);
            ImGui::EndPopup();
        }

        for (std::size_t row = 0; row < rowCount; ++row) {
            const float rowY = top + kEventPadding + static_cast<float>(row) * rowHeight;
            if (row < event.conditions.size()) {
                Condition& condition = event.conditions[row];
                const CachedRow& cached = Row(scene, condition.id, condition);
                drawList->PushClipRect({leftX, rowY - 1.0F},
                                       {leftX + columnWidth, rowY + rowHeight}, true);
                drawList->AddText({leftX, rowY},
                                  event.enabled ? textColor : dimTextColor,
                                  cached.sentence.c_str());
                drawList->PopClipRect();
                if (cached.incomplete)
                    drawList->AddCircleFilled({leftX + columnWidth - 6.0F, rowY + 7.0F}, 3.5F,
                                             badgeColor);
                ImGui::PushID(ImGuiId(condition.id));
                ImGui::SetCursorScreenPos({leftX, rowY});
                ImGui::InvisibleButton("##condition", ImVec2(columnWidth, rowHeight));
                const bool hovered = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
                    m_selectedEventId = event.id;
                if (hovered && cached.incomplete)
                    ImGui::SetTooltip("Incomplete: a value is empty or invalid, or an object "
                                      "does not exist");
                if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    m_editorRequested = true;
                    m_editorIsCondition = true;
                    m_editorEventId = event.id;
                    m_editorRowId = condition.id;
                    m_editorSummary = "Condition " + std::to_string(condition.id) + ": " +
                        cached.sentence;
                }
                if (!context.readOnly && ImGui::BeginPopupContextItem("##conditionMenu")) {
                    if (ImGui::MenuItem("Edit")) {
                        m_editorRequested = true;
                        m_editorIsCondition = true;
                        m_editorEventId = event.id;
                        m_editorRowId = condition.id;
                        m_editorSummary = "Condition " + std::to_string(condition.id) + ": " +
                            cached.sentence;
                    }
                    if (ImGui::MenuItem("Invert condition"))
                        RequestEdit(EditKind::InvertCondition, event.id, condition.id);
                    if (ImGui::MenuItem("Duplicate"))
                        RequestEdit(EditKind::DuplicateCondition, event.id, condition.id);
                    if (ImGui::MenuItem("Move up"))
                        RequestEdit(EditKind::MoveConditionUp, event.id, condition.id);
                    if (ImGui::MenuItem("Move down"))
                        RequestEdit(EditKind::MoveConditionDown, event.id, condition.id);
                    if (ImGui::MenuItem("Delete"))
                        RequestEdit(EditKind::RemoveCondition, event.id, condition.id);
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            if (row < event.actions.size()) {
                Action& action = event.actions[row];
                const CachedRow& cached = Row(scene, action.id, action);
                drawList->PushClipRect({rightX, rowY - 1.0F},
                                       {rightX + rightWidth, rowY + rowHeight}, true);
                drawList->AddText({rightX, rowY},
                                  event.enabled ? textColor : dimTextColor,
                                  cached.sentence.c_str());
                drawList->PopClipRect();
                if (cached.incomplete)
                    drawList->AddCircleFilled({rightX + rightWidth - 6.0F, rowY + 7.0F}, 3.5F,
                                             badgeColor);
                ImGui::PushID(ImGuiId(action.id));
                ImGui::SetCursorScreenPos({rightX, rowY});
                ImGui::InvisibleButton("##action", ImVec2(rightWidth, rowHeight));
                const bool hovered = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
                    m_selectedEventId = event.id;
                if (hovered && cached.incomplete)
                    ImGui::SetTooltip("Incomplete: a value is empty or invalid, or an object "
                                      "does not exist");
                if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    m_editorRequested = true;
                    m_editorIsCondition = false;
                    m_editorEventId = event.id;
                    m_editorRowId = action.id;
                    m_editorSummary = "Action " + std::to_string(action.id) + ": " +
                        cached.sentence;
                }
                if (!context.readOnly && ImGui::BeginPopupContextItem("##actionMenu")) {
                    if (ImGui::MenuItem("Edit")) {
                        m_editorRequested = true;
                        m_editorIsCondition = false;
                        m_editorEventId = event.id;
                        m_editorRowId = action.id;
                        m_editorSummary = "Action " + std::to_string(action.id) + ": " +
                            cached.sentence;
                    }
                    if (ImGui::MenuItem("Duplicate"))
                        RequestEdit(EditKind::DuplicateAction, event.id, action.id);
                    if (ImGui::MenuItem("Move up"))
                        RequestEdit(EditKind::MoveActionUp, event.id, action.id);
                    if (ImGui::MenuItem("Move down"))
                        RequestEdit(EditKind::MoveActionDown, event.id, action.id);
                    if (ImGui::MenuItem("Delete"))
                        RequestEdit(EditKind::RemoveAction, event.id, action.id);
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
        }

        const float addY = top + kEventPadding + static_cast<float>(rowCount) * rowHeight;
        drawList->AddText({leftX, addY}, accentColor, "+ Add condition");
        drawList->AddText({rightX, addY}, accentColor, "+ Add action");
        ImGui::PushID(-1);
        ImGui::SetCursorScreenPos({leftX, addY});
        ImGui::InvisibleButton("##addCondition", ImVec2(columnWidth, rowHeight));
        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            m_editorRequested = true;
            m_editorIsCondition = true;
            m_editorEventId = event.id;
            m_editorRowId = 0;
            m_editorSummary = "Add a condition to event " + std::to_string(event.id);
        }
        ImGui::PopID();
        ImGui::PushID(-2);
        ImGui::SetCursorScreenPos({rightX, addY});
        ImGui::InvisibleButton("##addAction", ImVec2(rightWidth, rowHeight));
        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            m_editorRequested = true;
            m_editorIsCondition = false;
            m_editorEventId = event.id;
            m_editorRowId = 0;
            m_editorSummary = "Add an action to event " + std::to_string(event.id);
        }
        ImGui::PopID();
        ImGui::PopID();
    }

    // Draggable column split, drawn last so it wins the mouse in its strip.
    ImGui::SetCursorScreenPos(
        {origin.x + kNumberGutter + (width - kNumberGutter) * m_split - 2.0F, origin.y});
    ImGui::InvisibleButton("##columnSplit", ImVec2(4.0F, ImGui::GetWindowHeight()));
    if (ImGui::IsItemActive() && width > kNumberGutter) {
        m_split = std::clamp(m_split + ImGui::GetIO().MouseDelta.x / (width - kNumberGutter),
                             kMinimumSplit, 1.0F - kMinimumSplit);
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

    DrawPlaceholderEditor();
    return output;
}

} // namespace eg::editor
