#include <eg/editor/EventPickerDialog.hpp>

#include <eg/editor/EventIcons.hpp>
#include <eg/editor/EventInputMap.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/Scene.hpp>

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

namespace eg::editor {

namespace {

bool MatchesSearch(const std::string_view text, const char* search)
{
    if (search == nullptr || search[0] == '\0')
        return true;
    std::string lowered(text);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                   [](const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    std::string needle(search);
    std::transform(needle.begin(), needle.end(), needle.begin(),
                   [](const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return lowered.find(needle) != std::string::npos;
}

EventIcon ObjectIcon(const ObjectType type)
{
    return type == ObjectType::DirectionalLight ? EventIcon::Position : EventIcon::Object;
}

std::string CompareLabel(const CompareOp op)
{
    return std::string(ToString(op)) + " (" + std::string(CompareOpWords(op)) + ")";
}

std::string ModifyLabel(const ModifyOp op)
{
    constexpr auto words = std::to_array<std::string_view>({
        "set to", "add", "subtract", "multiply by", "divide by"});
    const auto index = static_cast<std::size_t>(op);
    return std::string(ToString(op)) + " (" +
        std::string(index < words.size() ? words[index] : "") + ")";
}

void DrawIconText(const EventIcon icon, const char* text, const bool selected = false)
{
    DrawEventIcon(ImGui::GetWindowDrawList(), icon, ImGui::GetCursorScreenPos(),
                  ImGui::GetTextLineHeight(), ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::SameLine();
    ImGui::Selectable(text, selected);
}

} // namespace

void EventPickerDialog::OpenForNewCondition(const std::uint64_t eventId)
{
    Open(eventId, true, 0, nullptr, nullptr);
}

void EventPickerDialog::OpenForNewAction(const std::uint64_t eventId)
{
    Open(eventId, false, 0, nullptr, nullptr);
}

void EventPickerDialog::OpenForCondition(const std::uint64_t eventId, const Condition& condition)
{
    Open(eventId, true, condition.id, &condition, nullptr);
}

void EventPickerDialog::OpenForAction(const std::uint64_t eventId, const Action& action)
{
    Open(eventId, false, action.id, nullptr, &action);
}

void EventPickerDialog::Open(const std::uint64_t eventId, const bool condition,
                             const std::uint64_t rowId, const Condition* conditionValue,
                             const Action* actionValue)
{
    m_open = true;
    m_justOpened = true;
    m_condition = condition;
    m_eventId = eventId;
    m_editingRowId = rowId;
    m_page = Page::SourceChoice;
    m_history.clear();
    m_objectId = 0;
    m_objectName.clear();
    m_search[0] = '\0';
    m_keySearch[0] = '\0';
    m_keyListening = false;
    m_conditionDraft = conditionValue != nullptr ? *conditionValue : Condition{};
    m_actionDraft = actionValue != nullptr ? *actionValue : Action{};
    if (rowId == 0)
        return;
    // Editing: jump straight to the parameters page with a full breadcrumb.
    if (condition && conditionValue != nullptr) {
        m_objectId = conditionValue->objectId;
        m_property = conditionValue->property;
        m_distance = conditionValue->kind == ConditionKind::ObjectDistance;
    } else if (!condition && actionValue != nullptr) {
        m_objectId = actionValue->objectId;
        m_property = actionValue->property;
        m_actionKind = actionValue->kind;
    }
    if (m_objectId != 0) {
        m_objectName = "Object";
        m_history = {Page::SourceChoice, Page::ObjectList, Page::ObjectItems};
    } else {
        m_history = {Page::SourceChoice, Page::GlobalItems};
    }
    m_page = Page::Parameters;
}

void EventPickerDialog::Close()
{
    m_open = false;
    m_history.clear();
}

void EventPickerDialog::PushPage(const Page page)
{
    m_history.push_back(m_page);
    m_page = page;
}

void EventPickerDialog::GoBack()
{
    if (m_history.empty())
        return;
    m_page = m_history.back();
    m_history.pop_back();
}

std::string EventPickerDialog::PageLabel(const Page page) const
{
    switch (page) {
    case Page::SourceChoice: return m_condition ? "Add condition" : "Add action";
    case Page::ObjectList: return "Objects";
    case Page::ObjectItems: return m_objectName.empty() ? "Object" : m_objectName;
    case Page::GlobalItems: return m_condition ? "More conditions" : "More actions";
    case Page::Parameters: return "Parameters";
    }
    return {};
}

void EventPickerDialog::DrawBreadcrumb()
{
    if (ImGui::SmallButton("Back"))
        GoBack();
    ImGui::SameLine();
    for (std::size_t index = 0; index < m_history.size(); ++index) {
        ImGui::SameLine();
        ImGui::TextDisabled(">");
        ImGui::SameLine();
        const std::string label = PageLabel(m_history[index]);
        char id[96];
        std::snprintf(id, sizeof(id), "%s##crumb%zu", label.c_str(), index);
        if (ImGui::SmallButton(id)) {
            while (m_history.size() > index)
                GoBack();
        }
    }
    ImGui::SameLine();
    ImGui::TextDisabled(">");
    ImGui::SameLine();
    ImGui::TextUnformatted(PageLabel(m_page).c_str());
}

void EventPickerDialog::DrawSourceChoice(Scene&)
{
    const ImVec2 cardSize(ImGui::GetContentRegionAvail().x * 0.5F - 8.0F, 96.0F);
    if (ImGui::Button(m_condition ? "Objects\nPick an object from the scene"
                                 : "Objects\nPick an object from the scene",
                      cardSize)) {
        PushPage(Page::ObjectList);
    }
    ImGui::SameLine();
    if (ImGui::Button(m_condition ? "More conditions\nKeyboard and global conditions"
                                 : "More actions\nGlobal actions",
                      cardSize)) {
        PushPage(Page::GlobalItems);
    }
}

void EventPickerDialog::DrawObjectList(Scene& scene)
{
    ImGui::InputTextWithHint("##objectSearch", "Search objects", m_search, sizeof(m_search));
    ImGui::BeginChild("##objectList", ImVec2(0.0F, 0.0F));
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(scene.Objects().size()),
                  ImGui::GetTextLineHeightWithSpacing());
    while (clipper.Step()) {
        for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
            const SceneObject& object = scene.Objects()[static_cast<std::size_t>(index)];
            if (!MatchesSearch(object.name, m_search))
                continue;
            ImGui::PushID(static_cast<int>(object.id));
            DrawEventIcon(ImGui::GetWindowDrawList(), ObjectIcon(object.type),
                          ImGui::GetCursorScreenPos(), ImGui::GetTextLineHeight(),
                          ImGui::GetColorU32(ImGuiCol_Text));
            ImGui::SameLine();
            if (ImGui::Selectable(object.name.c_str(), object.id == m_objectId)) {
                m_objectId = object.id;
                m_objectName = object.name;
                PushPage(Page::ObjectItems);
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

void EventPickerDialog::StartObjectItemCondition(const ObjectProperty property,
                                                 const bool distance)
{
    m_conditionDraft = Condition{};
    m_conditionDraft.kind = distance ? ConditionKind::ObjectDistance : ConditionKind::ObjectNumber;
    m_conditionDraft.objectId = m_objectId;
    m_conditionDraft.property = property;
    m_property = property;
    m_distance = distance;
    PushPage(Page::Parameters);
}

void EventPickerDialog::StartObjectItemAction(const ObjectProperty property,
                                              const ActionKind kind)
{
    m_actionDraft = Action{};
    m_actionDraft.kind = kind;
    m_actionDraft.objectId = m_objectId;
    m_actionDraft.property = property;
    m_actionKind = kind;
    std::size_t argumentCount = 1;
    switch (kind) {
    case ActionKind::SetPosition:
    case ActionKind::SetCenterPosition:
    case ActionKind::SetSize:
    case ActionKind::SetScale:
    case ActionKind::PutAroundObject:
        argumentCount = 3;
        break;
    case ActionKind::PutAroundPosition: argumentCount = 6; break;
    case ActionKind::SeparateObjects: argumentCount = 0; break;
    default: argumentCount = 1; break;
    }
    m_actionDraft.args.assign(argumentCount, std::string{});
    PushPage(Page::Parameters);
}

void EventPickerDialog::DrawObjectItems(Scene&)
{
    const auto conditionItem = [this](const char* label, const EventIcon icon,
                                      const ObjectProperty property, const bool distance = false) {
        ImGui::PushID(static_cast<int>(property) * 2 + (distance ? 1 : 0));
        DrawIconText(icon, label);
        const bool clicked = ImGui::IsItemClicked();
        ImGui::PopID();
        if (clicked)
            StartObjectItemCondition(property, distance);
    };
    const auto actionItem = [this](const char* label, const EventIcon icon,
                                   const ObjectProperty property, const ActionKind kind) {
        ImGui::PushID(1000 + static_cast<int>(kind));
        DrawIconText(icon, label);
        const bool clicked = ImGui::IsItemClicked();
        ImGui::PopID();
        if (clicked)
            StartObjectItemAction(property, kind);
    };

    if (m_condition) {
        if (ImGui::CollapsingHeader("POSITION", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::TreeNodeEx("Center", ImGuiTreeNodeFlags_DefaultOpen)) {
                conditionItem("Center X position", EventIcon::Position, ObjectProperty::CenterX);
                conditionItem("Center Y position", EventIcon::Position, ObjectProperty::CenterY);
                conditionItem("Center Z position", EventIcon::Cube3D, ObjectProperty::CenterZ);
                ImGui::TreePop();
            }
            if (ImGui::TreeNodeEx("Bounding Box", ImGuiTreeNodeFlags_DefaultOpen)) {
                conditionItem("Bounding box bottom position", EventIcon::BoundingBox,
                              ObjectProperty::BoundsBottom);
                conditionItem("Bounding box top position", EventIcon::BoundingBox,
                              ObjectProperty::BoundsTop);
                conditionItem("Bounding box left position", EventIcon::BoundingBox,
                              ObjectProperty::BoundsLeft);
                conditionItem("Bounding box right position", EventIcon::BoundingBox,
                              ObjectProperty::BoundsRight);
                conditionItem("Bounding box back position", EventIcon::BoundingBox,
                              ObjectProperty::BoundsBack);
                conditionItem("Bounding box front position", EventIcon::BoundingBox,
                              ObjectProperty::BoundsFront);
                conditionItem("Bounding box center X position", EventIcon::BoundingBox,
                              ObjectProperty::BoundsCenterX);
                conditionItem("Bounding box center Y position", EventIcon::BoundingBox,
                              ObjectProperty::BoundsCenterY);
                conditionItem("Bounding box center Z position", EventIcon::BoundingBox,
                              ObjectProperty::BoundsCenterZ);
                ImGui::TreePop();
            }
            conditionItem("X position", EventIcon::Position, ObjectProperty::PositionX);
            conditionItem("Y position (vertical up axis)", EventIcon::Position,
                          ObjectProperty::PositionY);
            conditionItem("Z position", EventIcon::Cube3D, ObjectProperty::PositionZ);
            conditionItem("Distance between two objects (3D)", EventIcon::Distance,
                          ObjectProperty::PositionX, true);
        }
        if (ImGui::CollapsingHeader("SIZE", ImGuiTreeNodeFlags_DefaultOpen)) {
            conditionItem("Depth (size on Z axis)", EventIcon::Cube3D, ObjectProperty::Depth);
            conditionItem("Scale on Z axis", EventIcon::Cube3D, ObjectProperty::ScaleZ);
            conditionItem("Height", EventIcon::Height, ObjectProperty::Height);
            conditionItem("Width", EventIcon::Width, ObjectProperty::Width);
            conditionItem("Scale", EventIcon::Scale, ObjectProperty::Scale);
            conditionItem("Scale on X axis", EventIcon::Scale, ObjectProperty::ScaleX);
            conditionItem("Scale on Y axis", EventIcon::Scale, ObjectProperty::ScaleY);
        }
        return;
    }

    if (ImGui::CollapsingHeader("POSITION", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::TreeNodeEx("Center", ImGuiTreeNodeFlags_DefaultOpen)) {
            actionItem("Center X position", EventIcon::Position, ObjectProperty::CenterX,
                       ActionKind::ObjectNumber);
            actionItem("Center Y position", EventIcon::Position, ObjectProperty::CenterY,
                       ActionKind::ObjectNumber);
            actionItem("Center Z position", EventIcon::Cube3D, ObjectProperty::CenterZ,
                       ActionKind::ObjectNumber);
            actionItem("Center position", EventIcon::Position, ObjectProperty::CenterX,
                       ActionKind::SetCenterPosition);
            ImGui::TreePop();
        }
        actionItem("X position", EventIcon::Position, ObjectProperty::PositionX,
                   ActionKind::ObjectNumber);
        actionItem("Y position", EventIcon::Position, ObjectProperty::PositionY,
                   ActionKind::ObjectNumber);
        actionItem("Z position", EventIcon::Cube3D, ObjectProperty::PositionZ,
                   ActionKind::ObjectNumber);
        actionItem("Position", EventIcon::Position, ObjectProperty::PositionX,
                   ActionKind::SetPosition);
        actionItem("Put the object around another", EventIcon::Distance,
                   ObjectProperty::PositionX, ActionKind::PutAroundObject);
        actionItem("Put around a position", EventIcon::Distance, ObjectProperty::PositionX,
                   ActionKind::PutAroundPosition);
        actionItem("Separate objects", EventIcon::BoundingBox, ObjectProperty::PositionX,
                   ActionKind::SeparateObjects);
        actionItem("Move along local axis", EventIcon::Position, ObjectProperty::PositionX,
                   ActionKind::MoveLocal);
    }
    if (ImGui::CollapsingHeader("SIZE", ImGuiTreeNodeFlags_DefaultOpen)) {
        actionItem("Depth (size on Z axis)", EventIcon::Cube3D, ObjectProperty::Depth,
                   ActionKind::ObjectNumber);
        actionItem("Scale on Z axis", EventIcon::Cube3D, ObjectProperty::ScaleZ,
                   ActionKind::ObjectNumber);
        actionItem("Height", EventIcon::Height, ObjectProperty::Height,
                   ActionKind::ObjectNumber);
        actionItem("Size", EventIcon::BoundingBox, ObjectProperty::Width, ActionKind::SetSize);
        actionItem("Width", EventIcon::Width, ObjectProperty::Width,
                   ActionKind::ObjectNumber);
        actionItem("Scale", EventIcon::Scale, ObjectProperty::Scale,
                   ActionKind::ObjectNumber);
        actionItem("Scale on X axis", EventIcon::Scale, ObjectProperty::ScaleX,
                   ActionKind::ObjectNumber);
        actionItem("Scale on Y axis", EventIcon::Scale, ObjectProperty::ScaleY,
                   ActionKind::ObjectNumber);
        actionItem("Scale (X, Y, Z)", EventIcon::Scale, ObjectProperty::Scale,
                   ActionKind::SetScale);
    }
}

void EventPickerDialog::StartKeyCondition(const ConditionKind kind)
{
    m_conditionDraft = Condition{};
    m_conditionDraft.kind = kind;
    m_conditionDraft.key = KeyCode::None;
}

std::optional<EventPickerResult> EventPickerDialog::DrawGlobalItems(Scene&)
{
    ImGui::InputTextWithHint("##globalSearch", "Search", m_search, sizeof(m_search));
    DrawEventIcon(ImGui::GetWindowDrawList(), EventIcon::Keyboard,
                  ImGui::GetCursorScreenPos(), ImGui::GetTextLineHeight(),
                  ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::SameLine();
    if (ImGui::TreeNodeEx("Keyboard", ImGuiTreeNodeFlags_DefaultOpen)) {
        constexpr struct {
            const char* label;
            ConditionKind kind;
        } items[] = {
            {"Any key pressed", ConditionKind::AnyKeyPressed},
            {"Any key released", ConditionKind::AnyKeyReleased},
            {"Key just pressed", ConditionKind::KeyJustPressed},
            {"Key pressed", ConditionKind::KeyPressed},
            {"Key released", ConditionKind::KeyReleased},
        };
        for (const auto& item : items) {
            if (!MatchesSearch(item.label, m_search))
                continue;
            ImGui::PushID(static_cast<int>(item.kind));
            DrawEventIcon(ImGui::GetWindowDrawList(), EventIcon::Keyboard,
                          ImGui::GetCursorScreenPos(), ImGui::GetTextLineHeight(),
                          ImGui::GetColorU32(ImGuiCol_Text));
            ImGui::SameLine();
            const bool clicked = ImGui::Selectable(item.label);
            ImGui::PopID();
            if (!clicked)
                continue;
            StartKeyCondition(item.kind);
            if (item.kind == ConditionKind::AnyKeyPressed ||
                item.kind == ConditionKind::AnyKeyReleased)
                return Confirm();
            PushPage(Page::Parameters);
        }
        ImGui::TreePop();
    }
    return std::nullopt;
}

void EventPickerDialog::DrawKeyPicker()
{
    ImGui::SetNextItemWidth(220.0F);
    if (ImGui::BeginCombo("##keyCombo", ToString(m_conditionDraft.key).data())) {
        ImGui::InputTextWithHint("##keySearch", "Search keys", m_keySearch, sizeof(m_keySearch));
        for (std::size_t index = 1; index < static_cast<std::size_t>(KeyCode::Count); ++index) {
            const auto key = static_cast<KeyCode>(index);
            if (!MatchesSearch(ToString(key), m_keySearch))
                continue;
            if (ImGui::Selectable(ToString(key).data(), m_conditionDraft.key == key))
                m_conditionDraft.key = key;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (m_keyListening) {
        ImGui::Button("Press any key (Esc cancels)");
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            m_keyListening = false;
        } else {
            for (std::size_t index = 1; index < static_cast<std::size_t>(KeyCode::Count); ++index) {
                const auto key = static_cast<KeyCode>(index);
                const ImGuiKey imguiKey = ToImGuiKey(key);
                if (imguiKey != ImGuiKey_None && ImGui::IsKeyPressed(imguiKey, false)) {
                    m_conditionDraft.key = key;
                    m_keyListening = false;
                    break;
                }
            }
        }
    } else if (ImGui::Button("Listen")) {
        m_keyListening = true;
    }
}

bool EventPickerDialog::DraftValid() const
{
    if (m_condition) {
        switch (m_conditionDraft.kind) {
        case ConditionKind::AnyKeyPressed:
        case ConditionKind::AnyKeyReleased: return true;
        case ConditionKind::KeyJustPressed:
        case ConditionKind::KeyPressed:
        case ConditionKind::KeyReleased: return m_conditionDraft.key != KeyCode::None;
        case ConditionKind::ObjectNumber:
        case ConditionKind::ObjectDistance:
            return m_conditionDraft.objectId != 0 && !m_conditionDraft.value.empty();
        default: return false;
        }
    }
    if (m_actionDraft.objectId == 0)
        return false;
    return std::all_of(m_actionDraft.args.begin(), m_actionDraft.args.end(),
                       [](const std::string& argument) { return !argument.empty(); });
}

std::optional<EventPickerResult> EventPickerDialog::Confirm()
{
    if (!DraftValid())
        return std::nullopt;
    EventPickerResult result;
    result.eventId = m_eventId;
    result.condition = m_condition;
    result.rowId = m_editingRowId;
    if (m_condition)
        result.conditionValue = m_conditionDraft;
    else
        result.actionValue = m_actionDraft;
    return result;
}

std::optional<EventPickerResult> EventPickerDialog::DrawParameters(Scene& scene)
{
    std::optional<EventPickerResult> result;
    if (m_condition) {
        Condition& draft = m_conditionDraft;
        if (draft.kind == ConditionKind::KeyJustPressed ||
            draft.kind == ConditionKind::KeyPressed ||
            draft.kind == ConditionKind::KeyReleased) {
            ImGui::TextUnformatted("Key");
            DrawKeyPicker();
        } else {
            ImGui::TextUnformatted("Sign of the test");
            ImGui::SetNextItemWidth(220.0F);
            if (ImGui::BeginCombo("##compare", CompareLabel(draft.compare).c_str())) {
                for (std::size_t index = 0; index < static_cast<std::size_t>(CompareOp::Count);
                     ++index) {
                    const auto op = static_cast<CompareOp>(index);
                    if (ImGui::Selectable(CompareLabel(op).c_str(), draft.compare == op))
                        draft.compare = op;
                }
                ImGui::EndCombo();
            }
            ImGui::TextUnformatted("Value to compare");
            ImGui::SetNextItemWidth(-1.0F);
            char buffer[EventSheet::MaxExpressionLength + 1];
            std::snprintf(buffer, sizeof(buffer), "%s", draft.value.c_str());
            if (ImGui::InputText("##compareValue", buffer, sizeof(buffer)))
                draft.value = buffer;
            if (draft.value.empty())
                ImGui::TextColored(ImVec4(1.0F, 0.35F, 0.35F, 1.0F),
                                   "Enter a number or an expression");
        }
    } else {
        Action& draft = m_actionDraft;
        if (draft.kind == ActionKind::ObjectNumber) {
            ImGui::TextUnformatted("Modification's sign");
            ImGui::SetNextItemWidth(220.0F);
            if (ImGui::BeginCombo("##modify", ModifyLabel(draft.modify).c_str())) {
                for (std::size_t index = 0; index < static_cast<std::size_t>(ModifyOp::Count);
                     ++index) {
                    const auto op = static_cast<ModifyOp>(index);
                    if (ImGui::Selectable(ModifyLabel(op).c_str(), draft.modify == op))
                        draft.modify = op;
                }
                ImGui::EndCombo();
            }
        }
        for (std::size_t index = 0; index < draft.args.size(); ++index) {
            ImGui::Text("Value %zu", index + 1);
            ImGui::SetNextItemWidth(-1.0F);
            char buffer[EventSheet::MaxExpressionLength + 1];
            std::snprintf(buffer, sizeof(buffer), "%s", draft.args[index].c_str());
            ImGui::PushID(static_cast<int>(index));
            if (ImGui::InputText("##arg", buffer, sizeof(buffer)))
                draft.args[index] = buffer;
            ImGui::PopID();
        }
    }

    const std::string preview = m_condition ? DescribeCondition(scene, m_conditionDraft)
                                           : DescribeAction(scene, m_actionDraft);
    ImGui::Separator();
    ImGui::TextWrapped("%s", preview.c_str());
    ImGui::BeginDisabled(!DraftValid());
    if (ImGui::Button(m_editingRowId == 0 ? "Add" : "Apply"))
        result = Confirm();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
        Close();
    }
    return result;
}

std::optional<EventPickerResult> EventPickerDialog::Draw(Scene& scene)
{
    if (!m_open)
        return std::nullopt;
    if (m_justOpened) {
        ImGui::OpenPopup("Add event row");
        m_justOpened = false;
    }
    const ImVec2 workSize = ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSize(ImVec2((std::max)(640.0F, workSize.x * 0.7F),
                                   (std::max)(420.0F, workSize.y * 0.7F)),
                            ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));

    std::optional<EventPickerResult> result;
    if (ImGui::BeginPopupModal("Add event row", nullptr,
                              ImGuiWindowFlags_NoSavedSettings)) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
            Close();
        }
        DrawBreadcrumb();
        ImGui::Separator();
        switch (m_page) {
        case Page::SourceChoice: DrawSourceChoice(scene); break;
        case Page::ObjectList: DrawObjectList(scene); break;
        case Page::ObjectItems: DrawObjectItems(scene); break;
        case Page::GlobalItems: result = DrawGlobalItems(scene); break;
        case Page::Parameters: result = DrawParameters(scene); break;
        }
        if (result) {
            ImGui::CloseCurrentPopup();
            Close();
        }
        ImGui::EndPopup();
    }
    return result;
}

} // namespace eg::editor
