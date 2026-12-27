#include <eg/editor/EventPickerDialog.hpp>

#include <eg/editor/EventIcons.hpp>
#include <eg/editor/EventInputMap.hpp>
#include <eg/engine/EventAnalysis.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/Expression.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/ObjectMetrics.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/StringExpression.hpp>
#include <eg/engine/ValueRange.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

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

void IconItem(const EventIcon icon)
{
    // A Dummy reserves layout space for the icon; drawing alone would make
    // SameLine() refer to the previous widget and glue rows together.
    const float size = ImGui::GetTextLineHeight();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, size));
    DrawEventIcon(ImGui::GetWindowDrawList(), icon, position, size,
                  ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::SameLine();
}

bool IconSelectable(const EventIcon icon, const char* label, const bool selected = false)
{
    IconItem(icon);
    // Without this flag ImGui closes the enclosing popup as soon as a
    // Selectable is pressed, which would dismiss the picker on every click.
    return ImGui::Selectable(label, selected, ImGuiSelectableFlags_NoAutoClosePopups);
}

bool IsWordChar(const char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '_';
}

bool StartsWithIgnoreCase(const std::string_view text, const std::string_view prefix)
{
    if (prefix.size() > text.size())
        return false;
    for (std::size_t index = 0; index < prefix.size(); ++index) {
        char a = text[index];
        char b = prefix[index];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + 32);
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b + 32);
        if (a != b)
            return false;
    }
    return true;
}

bool IsValidIdentifierName(const std::string_view name)
{
    if (name.empty() || IsWordChar(name.front()) == false || (name.front() >= '0' && name.front() <= '9'))
        return false;
    return std::all_of(name.begin() + 1, name.end(), [](const char c) { return IsWordChar(c); });
}

std::string DisplayReference(const std::string& name)
{
    if (IsValidIdentifierName(name))
        return name;
    std::string quoted = "\"";
    for (const char c : name) {
        if (c == '"' || c == '\\')
            quoted.push_back('\\');
        quoted.push_back(c);
    }
    quoted += '"';
    return quoted;
}

std::uint64_t ResolveSceneObjectName(void* context, const std::string_view name)
{
    const auto& scene = *static_cast<const Scene*>(context);
    std::uint64_t foundId = 0;
    std::size_t matches = 0;
    for (const SceneObject& object : scene.Objects()) {
        if (object.name == name) {
            foundId = object.id;
            ++matches;
        }
    }
    return matches == 1 ? foundId : 0;
}

struct AutoCompleteSuggestion {
    std::string text;
    EventIcon icon = EventIcon::Function;
};

// Suggestions for the word before the cursor: object properties after a dot,
// otherwise object names, functions, constants and context values.
std::vector<AutoCompleteSuggestion> SuggestionsFor(const Scene& scene,
                                                   const std::string& text,
                                                   const std::size_t cursor)
{
    std::vector<AutoCompleteSuggestion> suggestions;
    const std::size_t position = (std::min)(cursor, text.size());
    std::size_t start = position;
    while (start > 0 && IsWordChar(text[start - 1]))
        --start;
    const std::string prefix = text.substr(start, position - start);
    const bool afterDot = start > 0 && text[start - 1] == '.';
    if (afterDot) {
        for (std::size_t index = 0; index < static_cast<std::size_t>(ObjectProperty::Count);
             ++index) {
            const auto property = static_cast<ObjectProperty>(index);
            const std::string_view name = ToString(property);
            if (StartsWithIgnoreCase(name, prefix))
                suggestions.push_back({std::string(name), EventIcon::Cube3D});
        }
    } else if (!prefix.empty()) {
        for (const SceneObject& object : scene.Objects()) {
            if (StartsWithIgnoreCase(object.name, prefix))
                suggestions.push_back({DisplayReference(object.name), EventIcon::Object});
        }
        for (const ExpressionFunctionInfo& function : ExpressionFunctions()) {
            if (StartsWithIgnoreCase(function.name, prefix))
                suggestions.push_back({std::string(function.name) + "(", EventIcon::Function});
        }
        for (const char* constant : {"pi", "tau", "e"}) {
            if (StartsWithIgnoreCase(constant, prefix))
                suggestions.push_back({constant, EventIcon::Constant});
        }
        for (const char* value : {"TimeDelta", "TimeElapsed", "TickCount"}) {
            if (StartsWithIgnoreCase(value, prefix))
                suggestions.push_back({value, EventIcon::Clock});
        }
        for (const char* value : {"MouseX", "MouseY", "MouseNX", "MouseNY", "MouseDX",
                                  "MouseDY", "MouseWheel", "MouseGroundX", "MouseGroundZ"}) {
            if (StartsWithIgnoreCase(value, prefix))
                suggestions.push_back({value, EventIcon::Mouse});
        }
        for (const char* value : {"SceneLoadingProgress", "ScenePreloaded", "SceneExists",
                                  "IsScenePaused", "SceneIndex", "SceneCount",
                                  "SceneStackDepth"}) {
            if (StartsWithIgnoreCase(value, prefix))
                suggestions.push_back({std::string(value) + "(", EventIcon::Function});
        }
    }
    if (suggestions.size() > 8)
        suggestions.resize(8);
    return suggestions;
}

struct AutoCompleteContext {
    std::vector<AutoCompleteSuggestion> suggestions;
    std::string suppressedText; // text right after an accepted suggestion
    std::string prefix;
    std::string* target = nullptr; // the field being edited this frame
    const Scene* scene = nullptr;
    ImVec2 anchorMin{};
    ImVec2 anchorMax{};
    std::size_t prefixStart = 0;
    std::size_t cursorPos = 0;
    int selected = 0;
    bool open = false;
};

// One state per input field, kept across frames so arrow-key selection
// survives until the next frame.
AutoCompleteContext& AutoCompleteStateFor(const ImGuiID id)
{
    static std::unordered_map<ImGuiID, AutoCompleteContext> states;
    return states[id];
}

int AutoCompleteCallback(ImGuiInputTextCallbackData* data)
{
    auto* context = static_cast<AutoCompleteContext*>(data->UserData);
    if (context == nullptr)
        return 0;
    const std::string text(data->Buf, data->Buf + data->BufTextLen);
    switch (data->EventFlag) {
    case ImGuiInputTextFlags_CallbackAlways: {
        if (text == context->suppressedText) {
            context->open = false;
            break;
        }
        context->suppressedText.clear();
        const auto cursor = static_cast<std::size_t>(data->CursorPos);
        context->cursorPos = cursor;
        context->prefixStart = cursor;
        while (context->prefixStart > 0 && IsWordChar(text[context->prefixStart - 1]))
            --context->prefixStart;
        const std::string prefix =
            text.substr(context->prefixStart, cursor - context->prefixStart);
        if (prefix != context->prefix) {
            context->prefix = prefix;
            context->selected = 0;
        }
        context->suggestions = context->scene != nullptr
            ? SuggestionsFor(*context->scene, text, cursor)
            : std::vector<AutoCompleteSuggestion>{};
        if (context->selected >= static_cast<int>(context->suggestions.size()))
            context->selected = 0;
        context->open = !context->suggestions.empty();
        break;
    }
    case ImGuiInputTextFlags_CallbackHistory: {
        const int count = static_cast<int>(context->suggestions.size());
        if (count == 0)
            break;
        if (data->EventKey == ImGuiKey_UpArrow)
            context->selected = (context->selected + count - 1) % count;
        else
            context->selected = (context->selected + 1) % count;
        break;
    }
    case ImGuiInputTextFlags_CallbackCompletion: {
        if (context->suggestions.empty())
            break;
        const std::string& suggestion =
            context->suggestions[static_cast<std::size_t>(context->selected)].text;
        std::string updated = text;
        updated.replace(context->prefixStart,
                        static_cast<std::size_t>(data->CursorPos) - context->prefixStart,
                        suggestion);
        const auto cursor = static_cast<int>(context->prefixStart + suggestion.size());
        std::snprintf(data->Buf, static_cast<std::size_t>(data->BufSize), "%s", updated.c_str());
        data->BufTextLen = static_cast<int>(updated.size());
        data->CursorPos = cursor;
        data->SelectionStart = cursor;
        data->SelectionEnd = cursor;
        data->BufDirty = true;
        context->suppressedText = updated;
        context->open = false;
        break;
    }
    default: break;
    }
    return 0;
}

void InsertAtCursor(std::string& value, const std::string& text, const int cursor)
{
    const std::size_t at = cursor < 0
        ? value.size()
        : (std::min)(static_cast<std::size_t>(cursor), value.size());
    value.insert(at, text);
}

bool DrawFxPalette(const Scene& scene, std::string& insertion)
{
    bool inserted = false;
    const float available = ImGui::GetContentRegionAvail().x;
    float lineWidth = 0.0F;
    const auto wrappedButton = [&lineWidth, available](const char* label) {
        const float width = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0F;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        if (lineWidth > 0.0F && lineWidth + spacing + width <= available) {
            ImGui::SameLine();
            lineWidth += spacing + width;
        } else {
            lineWidth = width;
        }
        return ImGui::Button(label);
    };
    for (const char* item : {" + ", " - ", " * ", " / ", " % ", " ^ ", "(", ")"}) {
        if (wrappedButton(item)) {
            insertion = item;
            inserted = true;
        }
    }
    lineWidth = 0.0F;
    ImGui::TextDisabled("Context values");
    for (const char* item : {"TimeDelta", "TimeElapsed", "TickCount"}) {
        if (wrappedButton(item)) {
            insertion = item;
            inserted = true;
        }
    }
    for (const char* item : {"MouseX", "MouseY", "MouseNX", "MouseNY", "MouseDX", "MouseDY",
                             "MouseWheel", "MouseGroundX", "MouseGroundZ"}) {
        if (wrappedButton(item)) {
            insertion = item;
            inserted = true;
        }
    }
    lineWidth = 0.0F;
    ImGui::TextDisabled("Scene");
    for (const char* item : {"SceneLoadingProgress(", "ScenePreloaded(", "SceneExists(",
                             "IsScenePaused(", "SceneIndex(", "SceneCount(", "SceneStackDepth("}) {
        if (wrappedButton(item)) {
            insertion = item;
            inserted = true;
        }
    }

    static char search[64]{};
    ImGui::TextDisabled("Functions");
    ImGui::SetNextItemWidth(-1.0F);
    ImGui::InputTextWithHint("##fxSearch", "Search functions", search, sizeof(search));
    ImGui::BeginChild("##fxFunctions", ImVec2(0.0F, 160.0F));
    for (const ExpressionFunctionInfo& function : ExpressionFunctions()) {
        if (!MatchesSearch(function.name, search))
            continue;
        std::string label(function.name);
        label += "(";
        for (std::uint8_t argument = 0; argument < function.argumentCount; ++argument) {
            if (argument != 0)
                label += ", ";
            label += "x" + std::to_string(argument + 1);
        }
        label += ")";
        if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_NoAutoClosePopups)) {
            insertion = std::string(function.name) + "(";
            inserted = true;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", label.c_str());
    }
    ImGui::EndChild();

    ImGui::Separator();
    ImGui::TextDisabled("Object values");
    static std::uint64_t objectId = 0;
    const SceneObject* object = scene.FindObject(objectId);
    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::BeginCombo("##fxObject", object != nullptr ? object->name.c_str() : "Pick object")) {
        for (const SceneObject& item : scene.Objects()) {
            if (ImGui::Selectable(item.name.c_str(), item.id == objectId))
                objectId = item.id;
        }
        ImGui::EndCombo();
    }
    if (object != nullptr) {
        ImGui::SetNextItemWidth(-1.0F);
        if (ImGui::BeginCombo("##fxProperty", "Pick property")) {
            for (std::size_t index = 0; index < static_cast<std::size_t>(ObjectProperty::Count);
                 ++index) {
                const auto property = static_cast<ObjectProperty>(index);
                if (ImGui::Selectable(std::string(ObjectPropertyLabel(property)).c_str())) {
                    insertion = DisplayReference(object->name) + "." +
                        std::string(ToString(property));
                    inserted = true;
                }
            }
            ImGui::EndCombo();
        }
    }
    return inserted;
}

// Plain-language feedback for a value field: an error blocks the row, a
// warning only informs.
struct ExpressionFeedback {
    std::string error;
    std::string warning;
};

// Same idea for a string-expression field: the error text shows under the
// field and blocks OK until the expression parses.
ExpressionFeedback StringExpressionCheck(const std::string& text, const Scene& scene)
{
    if (text.empty())
        return {"Enter a text expression", {}};
    ExpressionContext context;
    context.resolveObject = ResolveSceneObjectName;
    context.objectContext = const_cast<Scene*>(&scene);
    eg::CompiledStringExpression compiled;
    eg::StringExpressionError error;
    if (!eg::CompileStringExpression(text, context, "", "", compiled, &error)) {
        std::string hint = error.message.empty() ? "Invalid text expression" : error.message;
        if (error.column > 0)
            hint += " (column " + std::to_string(error.column) + ")";
        return {hint, {}};
    }
    return {};
}

// True when the whole (trimmed) text is one quoted literal with only \"
// and \\ escapes; name receives the unquoted text.
bool ParseQuotedSceneName(const std::string& text, std::string& name)
{
    std::size_t position = 0;
    const auto skipSpace = [&]() {
        while (position < text.size() && (text[position] == ' ' || text[position] == '\t'))
            ++position;
    };
    skipSpace();
    if (position >= text.size() || text[position] != '"')
        return false;
    ++position;
    name.clear();
    for (;;) {
        if (position >= text.size())
            return false;
        const char c = text[position++];
        if (c == '"')
            break;
        if (c == '\\') {
            if (position >= text.size())
                return false;
            const char escaped = text[position++];
            if (escaped != '"' && escaped != '\\')
                return false;
            name.push_back(escaped);
        } else {
            name.push_back(c);
        }
    }
    skipSpace();
    return position == text.size();
}

std::string QuoteSceneName(const std::string& name)
{
    std::string quoted = "\"";
    for (const char c : name) {
        if (c == '"' || c == '\\')
            quoted.push_back('\\');
        quoted.push_back(c);
    }
    quoted.push_back('"');
    return quoted;
}

// Text input for a string expression: red border + the reason underneath
// while it does not parse (which also keeps OK disabled through DraftValid).
bool StringExpressionField(const Scene& scene, const char* label, std::string& value)
{
    ImGui::PushID(label);
    ImGui::TextUnformatted(label);
    char buffer[EventSheet::MaxExpressionLength + 1];
    std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
    const ExpressionFeedback feedback = StringExpressionCheck(value, scene);
    const bool valid = feedback.error.empty();
    if (!valid)
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0F, 0.35F, 0.35F, 1.0F));
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const bool edited = ImGui::InputText("##text", buffer, sizeof(buffer));
    if (!valid) {
        ImGui::PopStyleColor();
        ImGui::TextColored(ImVec4(1.0F, 0.35F, 0.35F, 1.0F), "%s", feedback.error.c_str());
    }
    ImGui::PopID();
    if (edited)
        value = buffer;
    return edited;
}

void EventPickerDialog::SceneNameField(const Scene& scene, const char* label,
                                       std::string& value)
{
    const bool hasList = m_sceneNames != nullptr && !m_sceneNames->empty();
    std::string literalName;
    const bool quotedScene = hasList && ParseQuotedSceneName(value, literalName) &&
        std::find(m_sceneNames->begin(), m_sceneNames->end(), literalName) !=
            m_sceneNames->end();
    // Dropdown shows for an empty value or a listed quoted scene; anything
    // else is an expression. The manual choice (button) wins while it can.
    bool expressionMode = !hasList || !(value.empty() || quotedScene);
    if (m_sceneExpressionMode.has_value())
        expressionMode = *m_sceneExpressionMode;
    if (!hasList)
        expressionMode = true;
    if (expressionMode) {
        StringExpressionField(scene, label, value);
        if (hasList) {
            // Switching back needs a value the list can show.
            ImGui::BeginDisabled(!value.empty() && !quotedScene);
            if (ImGui::Button("Select from list"))
                m_sceneExpressionMode = false;
            ImGui::EndDisabled();
        }
        return;
    }
    ImGui::PushID(label);
    ImGui::TextUnformatted(label);
    const char* preview = value.empty() ? "Choose a scene" : literalName.c_str();
    ImGui::SetNextItemWidth(260.0F);
    if (ImGui::BeginCombo("##sceneName", preview)) {
        for (const std::string& name : *m_sceneNames) {
            if (ImGui::Selectable(name.c_str(), name == literalName))
                value = QuoteSceneName(name);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Use an expression"))
        m_sceneExpressionMode = true;
    ImGui::PopID();
}

ExpressionFeedback ExpressionCheck(const std::string& text, const Scene& scene)
{
    if (text.empty())
        return {"Enter a number or an expression", {}};
    ExpressionContext context;
    context.resolveObject = ResolveSceneObjectName;
    context.objectContext = const_cast<Scene*>(&scene);
    eg::CompiledExpression expression;
    eg::ExpressionError error;
    eg::ExpressionAnalysis analysis;
    if (!CompileExpression(text, context, expression, &error, &analysis)) {
        std::string hint = error.message.empty() ? "Invalid expression" : error.message;
        if (error.column > 0)
            hint += " (column " + std::to_string(error.column) + ")";
        return {hint, {}};
    }
    ExpressionFeedback feedback;
    for (const eg::ExpressionDiagnostic& diagnostic : analysis.diagnostics) {
        if (diagnostic.severity != eg::DiagnosticSeverity::Warning || !feedback.warning.empty())
            continue;
        feedback.warning = diagnostic.message;
        if (diagnostic.column > 0)
            feedback.warning += " (column " + std::to_string(diagnostic.column) + ")";
    }
    return feedback;
}

// Value input with validation, autocomplete and the fx palette. The text is
// shown with object names; the caller converts it to the stored id form when
// the row is applied. When the suggestion list is open, overlay points at its
// state so the caller can draw it on top of the whole page.
bool ExpressionField(const Scene& scene, const char* label, std::string& value,
                     AutoCompleteContext*& overlay)
{
    ImGui::PushID(label);
    ImGui::TextUnformatted(label);
    char buffer[EventSheet::MaxExpressionLength + 1];
    std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
    const ExpressionFeedback feedback = ExpressionCheck(value, scene);
    const bool valid = feedback.error.empty();
    AutoCompleteContext& autoComplete = AutoCompleteStateFor(ImGui::GetID("##text"));
    autoComplete.target = &value;
    autoComplete.scene = &scene;
    if (!valid)
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0F, 0.35F, 0.35F, 1.0F));
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 44.0F);
    constexpr ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackAlways |
        ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackCompletion;
    const bool edited = ImGui::InputText("##text", buffer, sizeof(buffer), flags,
                                        AutoCompleteCallback, &autoComplete);
    if (!valid)
        ImGui::PopStyleColor();
    const bool inputActive = ImGui::IsItemActive();
    autoComplete.anchorMin = ImGui::GetItemRectMin();
    autoComplete.anchorMax = ImGui::GetItemRectMax();
    bool changed = false;
    if (edited) {
        value = buffer;
        changed = true;
    }
    // Refresh the suggestion list from the current text every frame the field
    // is active (the callback only runs on input events, so a list could go
    // stale or miss the moment the field is focused again).
    if (inputActive) {
        const std::size_t cursor = (std::min)(autoComplete.cursorPos, value.size());
        autoComplete.cursorPos = cursor;
        if (value == autoComplete.suppressedText) {
            autoComplete.open = false;
        } else {
            autoComplete.prefixStart = cursor;
            while (autoComplete.prefixStart > 0 &&
                   IsWordChar(value[autoComplete.prefixStart - 1]))
                --autoComplete.prefixStart;
            autoComplete.suggestions = SuggestionsFor(scene, value, cursor);
            if (autoComplete.selected >=
                static_cast<int>(autoComplete.suggestions.size()))
                autoComplete.selected = 0;
            autoComplete.open = !autoComplete.suggestions.empty();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("fx")) {
        const ImVec2 workSize = ImGui::GetMainViewport()->WorkSize;
        const float paletteWidth = (std::min)(360.0F, (std::max)(workSize.x * 0.5F, 220.0F));
        const float paletteHeight = (std::max)(workSize.y - 40.0F, 160.0F);
        ImGui::SetNextWindowSizeConstraints(ImVec2(paletteWidth, 0.0F),
                                           ImVec2(paletteWidth, paletteHeight));
        ImGui::OpenPopup("##fxPalette");
    }
    if (ImGui::BeginPopup("##fxPalette")) {
        std::string insertion;
        if (DrawFxPalette(scene, insertion)) {
            InsertAtCursor(value, insertion, static_cast<int>(autoComplete.cursorPos));
            changed = true;
        }
        ImGui::EndPopup();
    }
    if (autoComplete.open && inputActive && !autoComplete.suggestions.empty())
        overlay = &autoComplete;
    else if (overlay == &autoComplete)
        overlay = nullptr;
    if (!valid)
        ImGui::TextColored(ImVec4(1.0F, 0.35F, 0.35F, 1.0F), "%s", feedback.error.c_str());
    else if (!feedback.warning.empty())
        ImGui::TextColored(ImVec4(1.0F, 0.75F, 0.25F, 1.0F), "%s", feedback.warning.c_str());
    ImGui::PopID();
    return changed;
}

// Drawn at the very end of the page with the modal's own draw list, so it can
// never end up behind another window.
void DrawAutoCompleteOverlay(AutoCompleteContext* context)
{
    if (context == nullptr || !context->open || context->suggestions.empty() ||
        context->target == nullptr)
        return;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 minimum{context->anchorMin.x, context->anchorMax.y + 2.0F};
    const float width = (std::max)(context->anchorMax.x - context->anchorMin.x, 160.0F);
    const ImVec2 maximum{
        minimum.x + width,
        minimum.y + rowHeight * static_cast<float>(context->suggestions.size()) + 8.0F};
    drawList->AddRectFilled(minimum, maximum, ImGui::GetColorU32(ImGuiCol_PopupBg), 4.0F);
    drawList->AddRect(minimum, maximum, ImGui::GetColorU32(ImGuiCol_Border), 4.0F);
    const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 selectedColor = ImGui::GetColorU32(ImGuiCol_Header);
    for (std::size_t index = 0; index < context->suggestions.size(); ++index) {
        const ImVec2 rowMinimum{minimum.x + 4.0F, minimum.y + 4.0F + rowHeight * index};
        const ImVec2 rowMaximum{maximum.x - 4.0F, rowMinimum.y + rowHeight};
        const bool hovered = ImGui::IsMouseHoveringRect(rowMinimum, rowMaximum);
        if (hovered)
            context->selected = static_cast<int>(index);
        if (static_cast<int>(index) == context->selected)
            drawList->AddRectFilled(rowMinimum, rowMaximum, selectedColor, 3.0F);
        const float iconSize = ImGui::GetTextLineHeight();
        DrawEventIcon(drawList, context->suggestions[index].icon,
                      {rowMinimum.x + 4.0F, rowMinimum.y + 1.0F}, iconSize, textColor);
        drawList->AddText({rowMinimum.x + iconSize + 10.0F, rowMinimum.y}, textColor,
                          context->suggestions[index].text.c_str());
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            std::string updated = *context->target;
            updated.replace(context->prefixStart, context->cursorPos - context->prefixStart,
                            context->suggestions[index].text);
            context->suppressedText = updated;
            *context->target = std::move(updated);
            context->open = false;
            break;
        }
    }
}

bool ObjectCombo(const char* label, const Scene& scene, std::uint64_t& objectId,
                 const bool skipLights = false)
{
    ImGui::SetNextItemWidth(260.0F);
    const SceneObject* selected = scene.FindObject(objectId);
    bool changed = false;
    if (ImGui::BeginCombo(label, selected != nullptr ? selected->name.c_str() : "Pick object")) {
        for (const SceneObject& object : scene.Objects()) {
            // Lights are scene places, not instances: never offered as a
            // runtime instance source.
            if (skipLights && object.type == ObjectType::DirectionalLight)
                continue;
            ImGui::PushID(static_cast<int>(object.id));
            if (ImGui::Selectable(object.name.c_str(), object.id == objectId)) {
                objectId = object.id;
                changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    return changed;
}

void AxisCombo(std::uint8_t& axis)
{
    const char* names[] = {"Right (+X)", "Up (+Y)", "Forward (+Z)"};
    const std::uint8_t safe = axis < 3 ? axis : 0;
    ImGui::SetNextItemWidth(260.0F);
    if (ImGui::BeginCombo("##localAxis", names[safe])) {
        for (std::uint8_t index = 0; index < 3; ++index) {
            if (ImGui::Selectable(names[index], axis == index))
                axis = index;
        }
        ImGui::EndCombo();
    }
}

void RotationAxisCombo(std::uint8_t& axis)
{
    const char* names[] = {"X (pitch)", "Y (yaw)", "Z (roll)"};
    const std::uint8_t safe = axis < 3 ? axis : 0;
    ImGui::SetNextItemWidth(260.0F);
    if (ImGui::BeginCombo("##rotationAxis", names[safe])) {
        for (std::uint8_t index = 0; index < 3; ++index) {
            if (ImGui::Selectable(names[index], axis == index))
                axis = index;
        }
        ImGui::EndCombo();
    }
}

bool NeedsOtherObject(const ActionKind kind)
{
    return ActionNeedsOtherObject(kind);
}

struct ArgumentLabelSet {
    const char* const* labels = nullptr;
    std::size_t count = 0;
};

ArgumentLabelSet LabelsFor(const ActionKind kind)
{
    static constexpr const char* value[] = {"Value"};
    static constexpr const char* position[] = {"X", "Y", "Z"};
    static constexpr const char* size[] = {"Width", "Height", "Depth"};
    static constexpr const char* scale[] = {"Scale X", "Scale Y", "Scale Z"};
    static constexpr const char* aroundObject[] = {"Distance", "Azimuth angle", "Elevation angle"};
    static constexpr const char* aroundPosition[] = {"X", "Y", "Z", "Distance", "Azimuth angle",
                                                     "Elevation angle"};
    static constexpr const char* rotation[] = {"Pitch (X)", "Yaw (Y)", "Roll (Z)"};
    static constexpr const char* degrees[] = {"Degrees"};
    static constexpr const char* towardAngle[] = {"Target angle", "Max degrees per tick"};
    static constexpr const char* color[] = {"Red", "Green", "Blue"};
    static constexpr const char* targetSeconds[] = {"Target", "Seconds"};
    static constexpr const char* colorSeconds[] = {"Red", "Green", "Blue", "Seconds"};
    switch (kind) {
    case ActionKind::ObjectNumber: return {value, 1};
    case ActionKind::SetPosition:
    case ActionKind::SetCenterPosition: return {position, 3};
    case ActionKind::SetSize: return {size, 3};
    case ActionKind::SetScale: return {scale, 3};
    case ActionKind::PutAroundObject: return {aroundObject, 3};
    case ActionKind::PutAroundPosition: return {aroundPosition, 6};
    case ActionKind::MoveLocal: return {value, 1};
    case ActionKind::SetRotation: return {rotation, 3};
    case ActionKind::RotateLocal:
    case ActionKind::RotateWorld: return {degrees, 1};
    case ActionKind::LookAtPosition: return {position, 3};
    case ActionKind::RotateTowardAngle: return {towardAngle, 2};
    case ActionKind::SetMaterialNumber: return {value, 1};
    case ActionKind::SetMaterialColor: return {color, 3};
    case ActionKind::SetLightColor: return {color, 3};
    case ActionKind::CreateObject: return {position, 3};
    case ActionKind::TweenMaterialNumber: return {targetSeconds, 2};
    case ActionKind::TweenMaterialColor: return {colorSeconds, 4};
    case ActionKind::FadeOpacity: return {targetSeconds, 2};
    default: return {};
    }
}

// --- Material picker helpers ----------------------------------------------
// The registry drives the lists; nothing here is per-property hand-written.

enum class MaterialFieldFilter { Number, Color, Choice, Texture, Any };

bool AcceptsField(const MaterialPropertyInfo& info, const MaterialFieldFilter filter)
{
    switch (filter) {
    case MaterialFieldFilter::Number: return info.type == MaterialPropertyType::Number;
    case MaterialFieldFilter::Color: return info.type == MaterialPropertyType::Color;
    case MaterialFieldFilter::Choice: return MaterialChoiceProperty(info);
    case MaterialFieldFilter::Texture: return info.type == MaterialPropertyType::Texture;
    case MaterialFieldFilter::Any: return info.target == MaterialTarget::Material;
    }
    return false;
}

std::string ChoiceLabel(const MaterialPropertyInfo& info, const int value)
{
    const int index = value - static_cast<int>(info.minimum);
    if (index >= 0 && static_cast<std::size_t>(index) < info.choices.size())
        return std::string(info.choices[static_cast<std::size_t>(index)]);
    return std::to_string(value);
}

void MaterialFieldCombo(const char* id, std::uint16_t& field, const MaterialFieldFilter filter)
{
    const MaterialPropertyInfo* current = MaterialPropertyAt(field);
    const std::string preview = current != nullptr ? std::string(current->label)
                                                   : "All properties";
    ImGui::SetNextItemWidth(260.0F);
    const bool open = ImGui::BeginCombo(id, preview.c_str());
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Numbers, colors and toggles are free. Texture swaps are prepared when Play "
            "starts; avoid swapping many different textures on one material. Changing "
            "Cast Shadow re-renders the light's shadow map.");
    }
    if (!open)
        return;
    if (filter == MaterialFieldFilter::Any && ImGui::Selectable("All properties", field == 0))
        field = 0;
    const std::span<const MaterialPropertyInfo> properties = MaterialProperties();
    for (std::size_t index = 0; index < properties.size(); ++index) {
        const MaterialPropertyInfo& info = properties[index];
        if (!AcceptsField(info, filter))
            continue;
        const std::string label(info.label);
        if (ImGui::Selectable(label.c_str(), field == index + 1))
            field = static_cast<std::uint16_t>(index + 1);
    }
    ImGui::EndCombo();
}

void MaterialChoiceCombo(const char* id, const std::uint16_t field, std::uint8_t& mode)
{
    const MaterialPropertyInfo* info = MaterialPropertyAt(field);
    if (info == nullptr || !MaterialChoiceProperty(*info))
        return;
    const int value = MaterialChoiceValue(*info, mode);
    const std::string preview = ChoiceLabel(*info, value);
    ImGui::SetNextItemWidth(220.0F);
    if (!ImGui::BeginCombo(id, preview.c_str()))
        return;
    for (int candidate = static_cast<int>(info->minimum);
         candidate <= static_cast<int>(info->maximum); ++candidate) {
        const std::string label = ChoiceLabel(*info, candidate);
        if (ImGui::Selectable(label.c_str(), value == candidate))
            mode = MaterialChoiceMode(*info, candidate);
    }
    ImGui::EndCombo();
}

void MaterialSlotCombo(const char* id, const Scene& scene, const std::uint64_t objectId,
                       std::uint8_t& slot)
{
    const SceneObject* object = scene.FindObject(objectId);
    if (object == nullptr || object->type != ObjectType::Model ||
        object->materialSlots.empty())
        return; // a single material: slots 0/1 are the same, keep the default
    const std::string preview = slot == 0 ? "All slots" : "Slot " + std::to_string(slot);
    ImGui::SetNextItemWidth(220.0F);
    if (!ImGui::BeginCombo(id, preview.c_str()))
        return;
    if (ImGui::Selectable("All slots", slot == 0))
        slot = 0;
    for (std::size_t index = 0; index < object->materialSlots.size() && index < 255; ++index) {
        const std::string label = "Slot " + std::to_string(index + 1);
        if (ImGui::Selectable(label.c_str(), slot == index + 1))
            slot = static_cast<std::uint8_t>(index + 1);
    }
    ImGui::EndCombo();
}

void EasingCombo(const char* id, std::uint8_t& easing)
{
    static constexpr const char* names[] = {"Linear", "Smooth step", "Ease in", "Ease out"};
    const std::uint8_t safe = easing < 4 ? easing : 0;
    ImGui::SetNextItemWidth(220.0F);
    if (!ImGui::BeginCombo(id, names[safe]))
        return;
    for (std::uint8_t index = 0; index < 4; ++index)
        if (ImGui::Selectable(names[index], easing == index))
            easing = index;
    ImGui::EndCombo();
}

// Text field for a material text value (a texture path today). Returns true
// when the Add button asked for a file dialog this frame.
void ShadowQualityCombo(const char* id, std::uint8_t& mode)
{
    const std::uint8_t safe = mode < 3 ? mode : 0;
    ImGui::SetNextItemWidth(220.0F);
    if (ImGui::BeginCombo(id, ShadowQualityName(static_cast<ShadowQuality>(safe)))) {
        for (std::uint8_t index = 0; index < 3; ++index) {
            if (ImGui::Selectable(ShadowQualityName(static_cast<ShadowQuality>(index)),
                                  mode == index))
                mode = index;
        }
        ImGui::EndCombo();
    }
}

// One constant channel expression, or ok = false when it is not a constant.
float ConstantValue(const std::string& text, bool& ok)
{
    eg::CompiledExpression expression;
    eg::ExpressionError error;
    ok = eg::CompileExpression(text, {}, expression, &error) && expression.isConstant;
    return ok ? expression.constantValue : 0.0F;
}

std::string FormatConstant(const float value)
{
    char buffer[32] = {};
    std::snprintf(buffer, sizeof(buffer), "%.4g", static_cast<double>(value));
    return buffer;
}

// Color triple editors: a swatch that opens a picker and writes the three
// channel expressions as constants, over the expression fields below.
void ColorSwatch(const char* id, std::vector<std::string>& args)
{
    if (args.size() < 3)
        return;
    bool ok = true;
    float channels[3] = {};
    for (std::size_t index = 0; index < 3 && ok; ++index)
        channels[index] = ConstantValue(args[index], ok);
    const ImVec4 color = ok ? ImVec4{channels[0], channels[1], channels[2], 1.0F}
                           : ImVec4{0.5F, 0.5F, 0.5F, 1.0F};
    constexpr const char* kPicker = "##colorSwatchPicker";
    ImGui::TextUnformatted("Color");
    ImGui::SameLine();
    if (ImGui::ColorButton(id, color, ImGuiColorEditFlags_None, ImVec2(64.0F, 20.0F)))
        ImGui::OpenPopup(kPicker);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Pick a color; it is written to the three channels as numbers");
    ImGui::SameLine();
    ImGui::TextDisabled(ok ? "constant" : "expressions");
    if (ImGui::BeginPopup(kPicker)) {
        float edited[4] = {channels[0], channels[1], channels[2], 1.0F};
        if (ImGui::ColorPicker4("##picker", edited)) {
            args[0] = FormatConstant(edited[0]);
            args[1] = FormatConstant(edited[1]);
            args[2] = FormatConstant(edited[2]);
        }
        ImGui::EndPopup();
    }
}

bool MaterialTextField(std::string& text)
{
    char buffer[EventSheet::MaxMaterialTextLength + 1] = {};
    std::snprintf(buffer, sizeof(buffer), "%s", text.c_str());
    ImGui::SetNextItemWidth(360.0F);
    if (ImGui::InputText("##materialText", buffer, sizeof(buffer)))
        text = buffer;
    ImGui::SameLine();
    // Unique ids: the dialog's own Add/Clear buttons are in the same window.
    const bool browse = ImGui::SmallButton("Add##textureBrowse");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Choose an image file");
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear##texturePath"))
        text.clear();
    return browse;
}

// Red note under a texture path the runtime would reject.
void MaterialTexturePathHint(const std::string& text)
{
    if (text.empty() || IsValidMaterialTexturePath(text))
        return;
    ImGui::TextColored(ImVec4(1.0F, 0.35F, 0.35F, 1.0F),
        "The path must be relative to the project (forward slashes, png/jpg/jpeg/tga).");
}

// Texture paths already used by Set material texture actions in this sheet,
// the ones for the selected property first. The condition can pick from them
// instead of typing the path.
void CollectSheetTexturePaths(const Scene& scene, const std::uint16_t property,
                              std::vector<std::string>& sameProperty,
                              std::vector<std::string>& others)
{
    const auto addUnique = [](std::vector<std::string>& list, const std::string& path) {
        if (std::find(list.begin(), list.end(), path) == list.end())
            list.push_back(path);
    };
    for (const Event& event : scene.Events().events) {
        for (const Action& action : event.actions) {
            if (action.kind != ActionKind::SetMaterialTexture || action.text.empty())
                continue;
            if (action.materialProperty == property)
                addUnique(sameProperty, action.text);
            else
                addUnique(others, action.text);
        }
    }
}

// Compact range text, for example "0..1" or "0 and up".
std::string MaterialRangeText(const float minimum, const float maximum)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << minimum;
    if (maximum >= (std::numeric_limits<float>::max)())
        return stream.str() + " and up";
    stream << ".." << maximum;
    return stream.str();
}

// One line under a material field: the highest and lowest value it accepts.
void MaterialRangeHint(const float minimum, const float maximum)
{
    ImGui::TextDisabled("Allowed range: %s", MaterialRangeText(minimum, maximum).c_str());
}

void MaterialRangeHint(const std::uint16_t field)
{
    if (const MaterialPropertyInfo* info = MaterialPropertyAt(field))
        MaterialRangeHint(info->minimum, info->maximum);
}

} // namespace

void EventPickerDialog::OpenForNewCondition(const std::uint64_t eventId)
{
    Open(eventId, true, 0, nullptr, nullptr);
}

void EventPickerDialog::OpenForNewConditionInContainer(const std::uint64_t eventId,
                                                       const std::uint64_t parentConditionId)
{
    Open(eventId, true, 0, nullptr, nullptr);
    m_parentConditionId = parentConditionId;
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
    m_parentConditionId = 0;
    m_page = Page::SourceChoice;
    m_parametersParent = Page::ObjectItems;
    m_objectId = 0;
    m_objectName.clear();
    m_search[0] = '\0';
    m_keySearch[0] = '\0';
    m_keyListening = false;
    m_mouseListening = false;
    m_textureBrowseRequested = false;
    m_sceneNames = nullptr;
    m_sceneExpressionMode.reset();
    m_needsDisplayConversion = true;
    m_parameterError.clear();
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
        m_parametersParent = Page::ObjectItems;
    } else {
        m_parametersParent = Page::GlobalItems;
    }
    m_page = Page::Parameters;
}

void EventPickerDialog::Close()
{
    m_open = false;
}

void EventPickerDialog::OpenParameters(const Page parent)
{
    m_parametersParent = parent;
    m_page = Page::Parameters;
}

void EventPickerDialog::GoBack()
{
    // Stateless navigation: the parent of each page is fixed, so Back can
    // never get stuck on a stale history stack.
    switch (m_page) {
    case Page::SourceChoice: break;
    case Page::ObjectList: m_page = Page::SourceChoice; break;
    case Page::ObjectItems: m_page = Page::ObjectList; break;
    case Page::GlobalItems: m_page = Page::SourceChoice; break;
    case Page::Parameters: m_page = m_parametersParent; break;
    }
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

void EventPickerDialog::RequestClose()
{
    ImGui::CloseCurrentPopup();
    Close();
}

void EventPickerDialog::DrawBreadcrumb()
{
    if (ImGui::SmallButton("Back")) {
        if (m_page == Page::SourceChoice)
            RequestClose();
        else
            GoBack();
    }
    std::vector<Page> chain;
    switch (m_page) {
    case Page::SourceChoice: break;
    case Page::ObjectList: chain = {Page::SourceChoice}; break;
    case Page::ObjectItems: chain = {Page::SourceChoice, Page::ObjectList}; break;
    case Page::GlobalItems: chain = {Page::SourceChoice}; break;
    case Page::Parameters:
        chain = m_parametersParent == Page::GlobalItems
            ? std::vector<Page>{Page::SourceChoice, Page::GlobalItems}
            : std::vector<Page>{Page::SourceChoice, Page::ObjectList, Page::ObjectItems};
        break;
    }
    for (std::size_t index = 0; index < chain.size(); ++index) {
        ImGui::SameLine();
        ImGui::TextDisabled(">");
        ImGui::SameLine();
        const std::string label = PageLabel(chain[index]);
        char id[96];
        std::snprintf(id, sizeof(id), "%s##crumb%zu", label.c_str(), index);
        if (ImGui::SmallButton(id))
            m_page = chain[index];
    }
    ImGui::SameLine();
    ImGui::TextDisabled(">");
    ImGui::SameLine();
    ImGui::TextUnformatted(PageLabel(m_page).c_str());
}

void EventPickerDialog::DrawSourceChoice(Scene&)
{
    const ImVec2 cardSize(ImGui::GetContentRegionAvail().x * 0.5F - 8.0F, 96.0F);
    if (ImGui::Button("Objects\nPick an object from the scene", cardSize))
        m_page = Page::ObjectList;
    ImGui::SameLine();
    if (ImGui::Button(m_condition ? "More conditions\nKeyboard and global conditions"
                                 : "More actions\nGlobal actions",
                      cardSize))
        m_page = Page::GlobalItems;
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
            if (IconSelectable(ObjectIcon(object.type), object.name.c_str(),
                               object.id == m_objectId)) {
                m_objectId = object.id;
                m_objectName = object.name;
                m_page = Page::ObjectItems;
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
    OpenParameters(Page::ObjectItems);
}

void EventPickerDialog::StartObjectItemAction(const ObjectProperty property,
                                              const ActionKind kind)
{
    m_actionDraft = Action{};
    m_actionDraft.kind = kind;
    m_actionDraft.objectId = m_objectId;
    m_actionDraft.property = property;
    m_actionKind = kind;
    const std::size_t argumentCount = ActionArgumentCount(kind);
    m_actionDraft.args.assign(argumentCount, std::string{});
    OpenParameters(Page::ObjectItems);
}

void EventPickerDialog::DrawObjectItems(Scene& scene)
{
    const SceneObject* picked = scene.FindObject(m_objectId);
    // A directional light has no size or bounds: only offer what it has.
    const bool pickedIsLight = picked != nullptr && picked->type == ObjectType::DirectionalLight;
    const auto conditionItem = [this](const char* label, const EventIcon icon,
                                      const ObjectProperty property, const bool distance = false) {
        ImGui::PushID(static_cast<int>(property) * 2 + (distance ? 1 : 0));
        const bool clicked = IconSelectable(icon, label);
        ImGui::PopID();
        if (clicked)
            StartObjectItemCondition(property, distance);
    };
    const auto actionItem = [this](const char* label, const EventIcon icon,
                                   const ObjectProperty property, const ActionKind kind) {
        ImGui::PushID(1000 + static_cast<int>(kind));
        const bool clicked = IconSelectable(icon, label);
        ImGui::PopID();
        if (clicked)
            StartObjectItemAction(property, kind);
    };
    const auto angleConditionItem = [this](const char* label, const ConditionKind kind) {
        ImGui::PushID(2000 + static_cast<int>(kind));
        const bool clicked = IconSelectable(EventIcon::Rotation, label);
        ImGui::PopID();
        if (!clicked)
            return;
        m_conditionDraft = Condition{};
        m_conditionDraft.kind = kind;
        m_conditionDraft.objectId = m_objectId;
        m_conditionDraft.axis = kind == ConditionKind::ObjectFacingObject ? 2 : 0;
        OpenParameters(Page::ObjectItems);
    };
    const auto collisionConditionItem = [this](const char* label, const ConditionKind kind) {
        ImGui::PushID(4000 + static_cast<int>(kind));
        const bool clicked = IconSelectable(EventIcon::Collision, label);
        ImGui::PopID();
        if (!clicked)
            return;
        m_conditionDraft = Condition{};
        m_conditionDraft.kind = kind;
        m_conditionDraft.objectId = m_objectId;
        OpenParameters(Page::ObjectItems);
    };
    const auto transparencyConditionItem = [this](const char* label, const ConditionKind kind) {
        ImGui::PushID(3000 + static_cast<int>(kind));
        const bool clicked = IconSelectable(EventIcon::Opacity, label);
        ImGui::PopID();
        if (!clicked)
            return;
        m_conditionDraft = Condition{};
        m_conditionDraft.kind = kind;
        m_conditionDraft.objectId = m_objectId;
        OpenParameters(Page::ObjectItems);
    };

    if (m_condition) {
        if (ImGui::CollapsingHeader("POSITION", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::TreeNodeEx("Center", ImGuiTreeNodeFlags_DefaultOpen)) {
                conditionItem("Center X position", EventIcon::Position, ObjectProperty::CenterX);
                conditionItem("Center Y position", EventIcon::Position, ObjectProperty::CenterY);
                conditionItem("Center Z position", EventIcon::Cube3D, ObjectProperty::CenterZ);
                ImGui::TreePop();
            }
            if (!pickedIsLight &&
                ImGui::TreeNodeEx("Bounding Box", ImGuiTreeNodeFlags_DefaultOpen)) {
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
        if (!pickedIsLight &&
            ImGui::CollapsingHeader("SIZE", ImGuiTreeNodeFlags_DefaultOpen)) {
            conditionItem("Depth (size on Z axis)", EventIcon::Cube3D, ObjectProperty::Depth);
            conditionItem("Scale on Z axis", EventIcon::Cube3D, ObjectProperty::ScaleZ);
            conditionItem("Height", EventIcon::Height, ObjectProperty::Height);
            conditionItem("Width", EventIcon::Width, ObjectProperty::Width);
            conditionItem("Scale", EventIcon::Scale, ObjectProperty::Scale);
            conditionItem("Scale on X axis", EventIcon::Scale, ObjectProperty::ScaleX);
            conditionItem("Scale on Y axis", EventIcon::Scale, ObjectProperty::ScaleY);
        }
        if (ImGui::CollapsingHeader("ROTATION", ImGuiTreeNodeFlags_DefaultOpen)) {
            conditionItem("Rotation on X axis (pitch)", EventIcon::Rotation,
                          ObjectProperty::RotationX);
            conditionItem("Rotation on Y axis (yaw)", EventIcon::Rotation,
                          ObjectProperty::RotationY);
            conditionItem("Rotation on Z axis (roll)", EventIcon::Rotation,
                          ObjectProperty::RotationZ);
        }
        if (ImGui::CollapsingHeader("ANGLE", ImGuiTreeNodeFlags_DefaultOpen)) {
            angleConditionItem("Angle on an axis", ConditionKind::ObjectAngle);
            angleConditionItem("Facing another object", ConditionKind::ObjectFacingObject);
            angleConditionItem("Angle between two rotations", ConditionKind::ObjectAngleBetween);
        }
        if (ImGui::CollapsingHeader("TRANSPARENCY", ImGuiTreeNodeFlags_DefaultOpen)) {
            conditionItem("Opacity", EventIcon::Opacity, ObjectProperty::Opacity);
            conditionItem("Alpha cutoff", EventIcon::Opacity, ObjectProperty::AlphaCutoff);
            conditionItem("Transmission", EventIcon::Opacity, ObjectProperty::Transmission);
            transparencyConditionItem("Surface type", ConditionKind::ObjectSurfaceType);
            transparencyConditionItem("Transparency state", ConditionKind::ObjectTransparencyState);
        }
        if (ImGui::CollapsingHeader("COLLISION", ImGuiTreeNodeFlags_DefaultOpen)) {
            collisionConditionItem("Collides with another object",
                                   ConditionKind::ObjectCollision);
            collisionConditionItem("Started colliding", ConditionKind::ObjectCollisionStarted);
            collisionConditionItem("Stopped colliding", ConditionKind::ObjectCollisionEnded);
            collisionConditionItem("Is inside another object", ConditionKind::ObjectInside);
        }
        // A light has no material: no material rows at all.
        if (!pickedIsLight &&
            ImGui::CollapsingHeader("MATERIAL", ImGuiTreeNodeFlags_DefaultOpen)) {
            const auto materialItem = [this](const MaterialPropertyInfo& info,
                                             const std::uint16_t field) {
                ImGui::PushID(5000 + static_cast<int>(field));
                const std::string label(info.label);
                const bool clicked = IconSelectable(EventIcon::Opacity, label.c_str());
                ImGui::PopID();
                if (!clicked)
                    return;
                m_conditionDraft = Condition{};
                m_conditionDraft.objectId = m_objectId;
                m_conditionDraft.materialProperty = field;
                switch (info.type) {
                case MaterialPropertyType::Number:
                    m_conditionDraft.kind = ConditionKind::MaterialNumber;
                    break;
                case MaterialPropertyType::Color:
                    m_conditionDraft.kind = ConditionKind::MaterialColor;
                    break;
                case MaterialPropertyType::Choice:
                case MaterialPropertyType::Bool:
                case MaterialPropertyType::Channel:
                    m_conditionDraft.kind = ConditionKind::MaterialChoice;
                    break;
                case MaterialPropertyType::Texture:
                    m_conditionDraft.kind = ConditionKind::MaterialTexture;
                    break;
                }
                OpenParameters(Page::ObjectItems);
            };
            // One tree per registry category, every property exactly once.
            std::vector<std::string_view> categories;
            for (const MaterialPropertyInfo& info : MaterialProperties())
                if (std::find(categories.begin(), categories.end(), info.category) ==
                    categories.end())
                    categories.push_back(info.category);
            for (const std::string_view category : categories) {
                const std::string header(category);
                if (!ImGui::TreeNodeEx(header.c_str()))
                    continue;
                const std::span<const MaterialPropertyInfo> properties = MaterialProperties();
                for (std::size_t index = 0; index < properties.size(); ++index) {
                    const MaterialPropertyInfo& info = properties[index];
                    if (info.category != category)
                        continue;
                    materialItem(info, static_cast<std::uint16_t>(index + 1));
                }
                ImGui::TreePop();
            }
            ImGui::PushID(5900);
            const bool tweening = IconSelectable(EventIcon::Clock, "Is tweening");
            ImGui::PopID();
            if (tweening) {
                m_conditionDraft = Condition{};
                m_conditionDraft.objectId = m_objectId;
                m_conditionDraft.kind = ConditionKind::MaterialTweening;
                OpenParameters(Page::ObjectItems);
            }
        }
        if (pickedIsLight &&
            ImGui::CollapsingHeader("LIGHT", ImGuiTreeNodeFlags_DefaultOpen)) {
            const auto lightItem = [this](const char* label, const ConditionKind kind,
                                          const int id) {
                ImGui::PushID(id);
                const bool clicked = IconSelectable(EventIcon::Position, label);
                ImGui::PopID();
                if (!clicked)
                    return;
                m_conditionDraft = Condition{};
                m_conditionDraft.objectId = m_objectId;
                m_conditionDraft.kind = kind;
                OpenParameters(Page::ObjectItems);
            };
            lightItem("Is on", ConditionKind::LightEnabled, 7100);
            lightItem("Casts shadows", ConditionKind::LightShadowsEnabled, 7101);
            lightItem("Shadow quality", ConditionKind::LightShadowQuality, 7102);
            const auto lightNumberItem = [this](const char* label, const ObjectProperty property,
                                                const int id) {
                ImGui::PushID(id);
                const bool clicked = IconSelectable(EventIcon::Position, label);
                ImGui::PopID();
                if (!clicked)
                    return;
                m_conditionDraft = Condition{};
                m_conditionDraft.objectId = m_objectId;
                m_conditionDraft.kind = ConditionKind::ObjectNumber;
                m_conditionDraft.property = property;
                OpenParameters(Page::ObjectItems);
            };
            lightNumberItem("Intensity", ObjectProperty::LightIntensity, 7110);
            lightNumberItem("Shadow strength", ObjectProperty::LightShadowStrength, 7111);
            lightNumberItem("Shadow bias", ObjectProperty::LightShadowBias, 7112);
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
    if (!pickedIsLight &&
        ImGui::CollapsingHeader("SIZE", ImGuiTreeNodeFlags_DefaultOpen)) {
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
    if (ImGui::CollapsingHeader("ROTATION", ImGuiTreeNodeFlags_DefaultOpen)) {
        actionItem("Rotation on X axis (pitch)", EventIcon::Rotation,
                   ObjectProperty::RotationX, ActionKind::ObjectNumber);
        actionItem("Rotation on Y axis (yaw)", EventIcon::Rotation,
                   ObjectProperty::RotationY, ActionKind::ObjectNumber);
        actionItem("Rotation on Z axis (roll)", EventIcon::Rotation,
                   ObjectProperty::RotationZ, ActionKind::ObjectNumber);
        actionItem("Set rotation", EventIcon::Rotation, ObjectProperty::RotationX,
                   ActionKind::SetRotation);
        actionItem("Rotate around local axis", EventIcon::Rotation,
                   ObjectProperty::RotationX, ActionKind::RotateLocal);
        actionItem("Rotate around world axis", EventIcon::Rotation,
                   ObjectProperty::RotationX, ActionKind::RotateWorld);
        actionItem("Match rotation of another object", EventIcon::Rotation,
                   ObjectProperty::RotationX, ActionKind::MatchRotation);
        actionItem("Look at another object", EventIcon::Rotation,
                   ObjectProperty::RotationX, ActionKind::LookAtObject);
        actionItem("Look at a position", EventIcon::Rotation, ObjectProperty::RotationX,
                   ActionKind::LookAtPosition);
        actionItem("Rotate toward an angle", EventIcon::Rotation,
                   ObjectProperty::RotationX, ActionKind::RotateTowardAngle);
    }
    // A light has no material: no material actions at all.
    if (!pickedIsLight &&
        ImGui::CollapsingHeader("MATERIAL", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto materialItem = [this](const char* label, const std::uint16_t field,
                                         const ActionKind kind) {
            ImGui::PushID(6000 + static_cast<int>(field) * 16 + static_cast<int>(kind));
            const bool clicked = IconSelectable(EventIcon::Opacity, label);
            ImGui::PopID();
            if (!clicked)
                return;
            m_actionDraft = Action{};
            m_actionDraft.objectId = m_objectId;
            m_actionDraft.materialProperty = field;
            m_actionDraft.kind = kind;
            m_actionKind = kind;
            m_actionDraft.args.assign(ActionArgumentCount(kind), std::string{});
            OpenParameters(Page::ObjectItems);
        };
        ImGui::PushID(6900);
        const bool fade = IconSelectable(EventIcon::Opacity, "Fade opacity");
        ImGui::PopID();
        if (fade) {
            m_actionDraft = Action{};
            m_actionDraft.objectId = m_objectId;
            m_actionDraft.kind = ActionKind::FadeOpacity;
            m_actionKind = ActionKind::FadeOpacity;
            m_actionDraft.args.assign(ActionArgumentCount(ActionKind::FadeOpacity), std::string{});
            OpenParameters(Page::ObjectItems);
        }
        ImGui::PushID(6901);
        const bool reset = IconSelectable(EventIcon::Opacity, "Reset material property");
        ImGui::PopID();
        if (reset) {
            m_actionDraft = Action{};
            m_actionDraft.objectId = m_objectId;
            m_actionDraft.kind = ActionKind::ResetMaterialProperty;
            OpenParameters(Page::ObjectItems);
        }
        std::vector<std::string_view> categories;
        for (const MaterialPropertyInfo& info : MaterialProperties())
            if (std::find(categories.begin(), categories.end(), info.category) ==
                categories.end())
                categories.push_back(info.category);
        for (const std::string_view category : categories) {
            const std::string header(category);
            if (!ImGui::TreeNodeEx(header.c_str()))
                continue;
            const std::span<const MaterialPropertyInfo> properties = MaterialProperties();
            for (std::size_t index = 0; index < properties.size(); ++index) {
                const MaterialPropertyInfo& info = properties[index];
                if (info.category != category)
                    continue;
                const std::uint16_t field = static_cast<std::uint16_t>(index + 1);
                const std::string label(info.label);
                switch (info.type) {
                case MaterialPropertyType::Number:
                    materialItem(("Set " + label).c_str(), field,
                                 ActionKind::SetMaterialNumber);
                    materialItem(("Tween " + label).c_str(), field,
                                 ActionKind::TweenMaterialNumber);
                    break;
                case MaterialPropertyType::Color:
                    materialItem(("Set " + label).c_str(), field,
                                 ActionKind::SetMaterialColor);
                    materialItem(("Tween " + label).c_str(), field,
                                 ActionKind::TweenMaterialColor);
                    break;
                case MaterialPropertyType::Texture:
                    materialItem(("Set " + label).c_str(), field,
                                 ActionKind::SetMaterialTexture);
                    break;
                case MaterialPropertyType::Choice:
                case MaterialPropertyType::Bool:
                case MaterialPropertyType::Channel:
                    materialItem(("Set " + label).c_str(), field,
                                 ActionKind::SetMaterialChoice);
                    break;
                }
            }
            ImGui::TreePop();
        }
    }
    if (pickedIsLight &&
        ImGui::CollapsingHeader("LIGHT", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto lightItem = [this](const char* label, const ActionKind kind,
                                      const int id) {
            ImGui::PushID(id);
            const bool clicked = IconSelectable(EventIcon::Position, label);
            ImGui::PopID();
            if (!clicked)
                return;
            m_actionDraft = Action{};
            m_actionDraft.objectId = m_objectId;
            m_actionDraft.kind = kind;
            m_actionKind = kind;
            m_actionDraft.args.assign(ActionArgumentCount(kind), std::string{});
            OpenParameters(Page::ObjectItems);
        };
        lightItem("Set the light color", ActionKind::SetLightColor, 8100);
        lightItem("Light on / off / toggle", ActionKind::SetLightEnabled, 8101);
        lightItem("Shadows on / off / toggle", ActionKind::SetLightShadowsEnabled, 8102);
        lightItem("Shadow quality", ActionKind::SetLightShadowQuality, 8103);
        const auto lightNumberItem = [this](const char* label, const ObjectProperty property,
                                            const int id) {
            ImGui::PushID(id);
            const bool clicked = IconSelectable(EventIcon::Position, label);
            ImGui::PopID();
            if (!clicked)
                return;
            m_actionDraft = Action{};
            m_actionDraft.objectId = m_objectId;
            m_actionDraft.kind = ActionKind::ObjectNumber;
            m_actionDraft.property = property;
            m_actionKind = ActionKind::ObjectNumber;
            m_actionDraft.args.assign(ActionArgumentCount(ActionKind::ObjectNumber),
                                      std::string{});
            OpenParameters(Page::ObjectItems);
        };
        lightNumberItem("Set intensity", ObjectProperty::LightIntensity, 8110);
        lightNumberItem("Set shadow strength", ObjectProperty::LightShadowStrength, 8111);
        lightNumberItem("Set shadow bias", ObjectProperty::LightShadowBias, 8112);
    }
}

void EventPickerDialog::StartKeyCondition(const ConditionKind kind)
{
    m_conditionDraft = Condition{};
    m_conditionDraft.kind = kind;
    m_conditionDraft.key = KeyCode::None;
}

std::optional<EventPickerResult> EventPickerDialog::DrawGlobalItems(Scene& scene)
{
    ImGui::InputTextWithHint("##globalSearch", "Search", m_search, sizeof(m_search));
    if (!m_condition) {
        // Global actions: cursor mode (the rest are object actions).
        IconItem(EventIcon::Mouse);
        if (ImGui::TreeNodeEx("Mouse", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (MatchesSearch("Set cursor mode", m_search)) {
                ImGui::PushID(9000);
                const bool clicked = IconSelectable(EventIcon::Mouse, "Set cursor mode");
                ImGui::PopID();
                if (clicked) {
                    m_actionDraft = Action{};
                    m_actionDraft.kind = ActionKind::SetCursorMode;
                    OpenParameters(Page::GlobalItems);
                }
            }
            ImGui::TreePop();
        }
        IconItem(EventIcon::Object);
        if (ImGui::TreeNodeEx("Others", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::TreeNodeEx("Object creation", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (MatchesSearch("Create an object", m_search)) {
                    ImGui::PushID(9100);
                    const bool clicked =
                        IconSelectable(EventIcon::Object, "Create an object");
                    ImGui::PopID();
                    if (clicked) {
                        m_actionDraft = Action{};
                        m_actionDraft.kind = ActionKind::CreateObject;
                        m_actionKind = ActionKind::CreateObject;
                        m_actionDraft.args.assign(
                            ActionArgumentCount(ActionKind::CreateObject), std::string{});
                        OpenParameters(Page::GlobalItems);
                    }
                }
                if (MatchesSearch("Delete an object", m_search)) {
                    ImGui::PushID(9101);
                    const bool clicked =
                        IconSelectable(EventIcon::Object, "Delete an object");
                    ImGui::PopID();
                    if (clicked) {
                        m_actionDraft = Action{};
                        m_actionDraft.kind = ActionKind::DeleteObject;
                        m_actionKind = ActionKind::DeleteObject;
                        OpenParameters(Page::GlobalItems);
                    }
                }
                if (MatchesSearch("Preload an object", m_search)) {
                    ImGui::PushID(9106);
                    const bool clicked =
                        IconSelectable(EventIcon::Object, "Preload an object");
                    ImGui::PopID();
                    if (clicked) {
                        m_actionDraft = Action{};
                        m_actionDraft.kind = ActionKind::PreloadObject;
                        m_actionKind = ActionKind::PreloadObject;
                        OpenParameters(Page::GlobalItems);
                    }
                }
                ImGui::TreePop();
            }
            ImGui::Separator();
            ImGui::Spacing();
            if (ImGui::TreeNodeEx("Scene", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (MatchesSearch("Change scene", m_search)) {
                    ImGui::PushID(9102);
                    const bool clicked = IconSelectable(EventIcon::Object, "Change scene");
                    ImGui::PopID();
                    if (clicked) {
                        m_actionDraft = Action{};
                        m_actionDraft.kind = ActionKind::ChangeScene;
                        m_actionKind = ActionKind::ChangeScene;
                        OpenParameters(Page::GlobalItems);
                    }
                }
                if (MatchesSearch("Pause scene and start scene", m_search)) {
                    ImGui::PushID(9103);
                    const bool clicked =
                        IconSelectable(EventIcon::Object, "Pause scene and start scene");
                    ImGui::PopID();
                    if (clicked) {
                        m_actionDraft = Action{};
                        m_actionDraft.kind = ActionKind::PauseSceneAndStart;
                        m_actionKind = ActionKind::PauseSceneAndStart;
                        OpenParameters(Page::GlobalItems);
                    }
                }
                if (MatchesSearch("Return to previous scene", m_search)) {
                    ImGui::PushID(9104);
                    const bool clicked =
                        IconSelectable(EventIcon::Object, "Return to previous scene");
                    ImGui::PopID();
                    if (clicked) {
                        m_actionDraft = Action{};
                        m_actionDraft.kind = ActionKind::ReturnToPreviousScene;
                        m_actionKind = ActionKind::ReturnToPreviousScene;
                        ImGui::TreePop();
                        ImGui::TreePop();
                        return Confirm(scene);
                    }
                }
                if (MatchesSearch("Preload scene", m_search)) {
                    ImGui::PushID(9105);
                    const bool clicked = IconSelectable(EventIcon::Object, "Preload scene");
                    ImGui::PopID();
                    if (clicked) {
                        m_actionDraft = Action{};
                        m_actionDraft.kind = ActionKind::PreloadScene;
                        m_actionKind = ActionKind::PreloadScene;
                        OpenParameters(Page::GlobalItems);
                    }
                }
                ImGui::TreePop();
            }
            ImGui::TreePop();
        }
        return std::nullopt;
    }
    IconItem(EventIcon::Keyboard);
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
            const bool clicked = IconSelectable(EventIcon::Keyboard, item.label);
            ImGui::PopID();
            if (!clicked)
                continue;
            StartKeyCondition(item.kind);
            if (item.kind == ConditionKind::AnyKeyPressed ||
                item.kind == ConditionKind::AnyKeyReleased)
                return Confirm(scene);
            OpenParameters(Page::GlobalItems);
        }
        ImGui::TreePop();
    }
    IconItem(EventIcon::Mouse);
    std::optional<EventPickerResult> confirmed;
    if (ImGui::TreeNodeEx("Mouse", ImGuiTreeNodeFlags_DefaultOpen)) {
        constexpr struct {
            const char* label;
            ConditionKind kind;
        } items[] = {
            {"Any mouse button pressed", ConditionKind::AnyMouseButtonPressed},
            {"Any mouse button released", ConditionKind::AnyMouseButtonReleased},
            {"Mouse button just pressed", ConditionKind::MouseButtonJustPressed},
            {"Mouse button pressed", ConditionKind::MouseButtonPressed},
            {"Mouse button released", ConditionKind::MouseButtonReleased},
            {"Mouse wheel", ConditionKind::MouseWheel},
            {"Mouse moved", ConditionKind::MouseMoved},
            {"Mouse in viewport", ConditionKind::MouseInViewport},
            {"Mouse on ground", ConditionKind::MouseOnGround},
            {"Cursor is locked", ConditionKind::CursorLocked},
        };
        constexpr struct {
            const char* label;
            ConditionKind kind;
        } objectItems[] = {
            {"Over object", ConditionKind::MouseOverObject},
            {"Over started", ConditionKind::MouseOverStarted},
            {"Over ended", ConditionKind::MouseOverEnded},
            {"Clicked", ConditionKind::ObjectClicked},
            {"Dragging", ConditionKind::ObjectDragging},
        };
        const auto mouseItem = [&](const char* label, const ConditionKind kind) {
            if (!MatchesSearch(label, m_search))
                return;
            ImGui::PushID(static_cast<int>(kind));
            const bool clicked = IconSelectable(EventIcon::Mouse, label);
            ImGui::PopID();
            if (!clicked)
                return;
            m_conditionDraft = Condition{};
            m_conditionDraft.kind = kind;
            if (kind == ConditionKind::AnyMouseButtonPressed ||
                kind == ConditionKind::AnyMouseButtonReleased) {
                confirmed = Confirm(scene);
                return;
            }
            OpenParameters(Page::GlobalItems);
        };
        for (const auto& item : items)
            mouseItem(item.label, item.kind);
        if (ImGui::TreeNodeEx("Objects", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (const auto& item : objectItems)
                mouseItem(item.label, item.kind);
            ImGui::TreePop();
        }
        ImGui::TreePop();
    }
    IconItem(EventIcon::Object);
    if (ImGui::TreeNodeEx("Others", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto othersItem = [&](const char* label, const ConditionKind kind,
                                    const bool needsParameters) {
            if (!MatchesSearch(label, m_search))
                return;
            ImGui::PushID(9200 + static_cast<int>(kind));
            const bool clicked = IconSelectable(EventIcon::Object, label);
            ImGui::PopID();
            if (!clicked)
                return;
            m_conditionDraft = Condition{};
            m_conditionDraft.kind = kind;
            if (needsParameters) {
                OpenParameters(Page::GlobalItems);
            } else {
                confirmed = Confirm(scene);
            }
        };
        if (ImGui::TreeNodeEx("Events and control flow", ImGuiTreeNodeFlags_DefaultOpen)) {
            othersItem("And", ConditionKind::And, false);
            othersItem("Or", ConditionKind::Or, false);
            othersItem("Not", ConditionKind::Not, false);
            othersItem("Trigger once while true", ConditionKind::TriggerOnceWhileTrue, false);
            othersItem("Compare two numbers", ConditionKind::CompareNumbers, true);
            othersItem("Compare two strings", ConditionKind::CompareStrings, true);
            ImGui::TreePop();
        }
        ImGui::Separator();
        ImGui::Spacing();
        if (ImGui::TreeNodeEx("Scene", ImGuiTreeNodeFlags_DefaultOpen)) {
            othersItem("At the beginning of the scene", ConditionKind::AtBeginningOfScene, false);
            othersItem("Does scene exist", ConditionKind::SceneExists, true);
            othersItem("Game has just resumed", ConditionKind::GameJustResumed, false);
            othersItem("Scene has just resumed", ConditionKind::SceneJustResumed, false);
            othersItem("Scene is preloaded", ConditionKind::ScenePreloaded, true);
            othersItem("Object is preloaded", ConditionKind::ObjectPreloaded, true);
            othersItem("Scene loading progress", ConditionKind::SceneLoadingProgress, true);
            ImGui::TreePop();
        }
        ImGui::TreePop();
    }
    if (confirmed)
        return confirmed;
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

void EventPickerDialog::DrawMouseButtonPicker()
{
    ImGui::SetNextItemWidth(220.0F);
    if (ImGui::BeginCombo("##mouseButtonCombo", ToString(m_conditionDraft.button).data())) {
        for (std::size_t index = 1; index < static_cast<std::size_t>(MouseButton::Count);
             ++index) {
            const auto button = static_cast<MouseButton>(index);
            if (ImGui::Selectable(ToString(button).data(), m_conditionDraft.button == button))
                m_conditionDraft.button = button;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (m_mouseListening) {
        ImGui::Button("Press any mouse button (Esc cancels)");
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            m_mouseListening = false;
        } else if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
            for (std::size_t index = 1; index < static_cast<std::size_t>(MouseButton::Count);
                 ++index) {
                // ImGui button ids match MouseButton - 1 (Left = 0).
                if (ImGui::IsMouseClicked(static_cast<int>(index) - 1, false)) {
                    m_conditionDraft.button = static_cast<MouseButton>(index);
                    m_mouseListening = false;
                    break;
                }
            }
        }
    } else if (ImGui::Button("Listen")) {
        m_mouseListening = true;
    }
}

bool EventPickerDialog::TakeTextureBrowseRequest()
{
    const bool requested = m_textureBrowseRequested;
    m_textureBrowseRequested = false;
    return requested;
}

void EventPickerDialog::SetBrowsedTexture(const std::string& path)
{
    if (!m_open)
        return;
    if (m_condition && m_conditionDraft.kind == ConditionKind::MaterialTexture)
        m_conditionDraft.text = path;
    else if (!m_condition && m_actionDraft.kind == ActionKind::SetMaterialTexture)
        m_actionDraft.text = path;
}

bool EventPickerDialog::DraftValid(const Scene& scene) const
{
    if (m_condition) {
        switch (m_conditionDraft.kind) {
        case ConditionKind::AnyKeyPressed:
        case ConditionKind::AnyKeyReleased: return true;
        case ConditionKind::KeyJustPressed:
        case ConditionKind::KeyPressed:
        case ConditionKind::KeyReleased: return m_conditionDraft.key != KeyCode::None;
        case ConditionKind::ObjectNumber:
        case ConditionKind::ObjectAngle:
            return m_conditionDraft.objectId != 0 &&
                ExpressionCheck(m_conditionDraft.value, scene).error.empty();
        case ConditionKind::ObjectDistance:
        case ConditionKind::ObjectFacingObject:
        case ConditionKind::ObjectAngleBetween:
            return m_conditionDraft.objectId != 0 && m_conditionDraft.otherObjectId != 0 &&
                ExpressionCheck(m_conditionDraft.value, scene).error.empty();
        case ConditionKind::ObjectSurfaceType:
        case ConditionKind::ObjectTransparencyState:
            return m_conditionDraft.objectId != 0;
        case ConditionKind::ObjectCollision:
        case ConditionKind::ObjectCollisionStarted:
        case ConditionKind::ObjectCollisionEnded:
        case ConditionKind::ObjectInside:
            return m_conditionDraft.objectId != 0 && m_conditionDraft.otherObjectId != 0 &&
                m_conditionDraft.objectId != m_conditionDraft.otherObjectId;
        case ConditionKind::MaterialNumber:
        case ConditionKind::MaterialColor:
            return m_conditionDraft.materialProperty != 0 &&
                ExpressionCheck(m_conditionDraft.value, scene).error.empty();
        case ConditionKind::MaterialChoice:
            return m_conditionDraft.materialProperty != 0;
        case ConditionKind::MaterialTexture:
            return m_conditionDraft.materialProperty != 0 &&
                (m_conditionDraft.text.empty() ||
                 IsValidMaterialTexturePath(m_conditionDraft.text));
        case ConditionKind::MaterialTweening:
            return true;
        case ConditionKind::AnyMouseButtonPressed:
        case ConditionKind::AnyMouseButtonReleased:
        case ConditionKind::MouseWheel:
        case ConditionKind::MouseMoved:
        case ConditionKind::MouseInViewport:
        case ConditionKind::MouseOnGround:
        case ConditionKind::CursorLocked: return true;
        case ConditionKind::MouseButtonJustPressed:
        case ConditionKind::MouseButtonPressed:
        case ConditionKind::MouseButtonReleased:
            return m_conditionDraft.button != MouseButton::None;
        case ConditionKind::MouseOverObject:
        case ConditionKind::MouseOverStarted:
        case ConditionKind::MouseOverEnded: return m_conditionDraft.objectId != 0;
        case ConditionKind::ObjectClicked:
        case ConditionKind::ObjectDragging:
            return m_conditionDraft.objectId != 0 &&
                m_conditionDraft.button != MouseButton::None;
        case ConditionKind::LightEnabled:
        case ConditionKind::LightShadowsEnabled:
        case ConditionKind::LightShadowQuality: return m_conditionDraft.objectId != 0;
        case ConditionKind::And:
        case ConditionKind::Or:
        case ConditionKind::Not:
        case ConditionKind::TriggerOnceWhileTrue:
        case ConditionKind::AtBeginningOfScene:
        case ConditionKind::GameJustResumed:
        case ConditionKind::SceneJustResumed: return true;
        case ConditionKind::CompareNumbers:
            return ExpressionCheck(m_conditionDraft.value, scene).error.empty() &&
                ExpressionCheck(m_conditionDraft.secondValue, scene).error.empty();
        case ConditionKind::CompareStrings:
            return StringExpressionCheck(m_conditionDraft.value, scene).error.empty() &&
                StringExpressionCheck(m_conditionDraft.secondValue, scene).error.empty();
        case ConditionKind::SceneExists:
        case ConditionKind::ScenePreloaded:
            return StringExpressionCheck(m_conditionDraft.value, scene).error.empty();
        case ConditionKind::ObjectPreloaded:
            return m_conditionDraft.objectId != 0;
        case ConditionKind::SceneLoadingProgress:
            return StringExpressionCheck(m_conditionDraft.value, scene).error.empty() &&
                ExpressionCheck(m_conditionDraft.secondValue, scene).error.empty();
        default: return false;
        }
    }
    const bool needsObject = m_actionDraft.kind != ActionKind::SetCursorMode &&
        m_actionDraft.kind != ActionKind::ChangeScene &&
        m_actionDraft.kind != ActionKind::PauseSceneAndStart &&
        m_actionDraft.kind != ActionKind::ReturnToPreviousScene &&
        m_actionDraft.kind != ActionKind::PreloadScene;
    if (needsObject && m_actionDraft.objectId == 0)
        return false;
    if ((m_actionDraft.kind == ActionKind::ChangeScene ||
         m_actionDraft.kind == ActionKind::PauseSceneAndStart ||
         m_actionDraft.kind == ActionKind::PreloadScene) &&
        !StringExpressionCheck(m_actionDraft.text, scene).error.empty())
        return false;
    if (NeedsOtherObject(m_actionDraft.kind) && m_actionDraft.otherObjectId == 0)
        return false;
    if (m_actionDraft.kind == ActionKind::SetMaterialNumber ||
        m_actionDraft.kind == ActionKind::SetMaterialColor ||
        m_actionDraft.kind == ActionKind::SetMaterialChoice ||
        m_actionDraft.kind == ActionKind::SetMaterialTexture ||
        m_actionDraft.kind == ActionKind::TweenMaterialNumber ||
        m_actionDraft.kind == ActionKind::TweenMaterialColor) {
        if (m_actionDraft.materialProperty == 0)
            return false;
    }
    if (m_actionDraft.kind == ActionKind::SetMaterialTexture &&
        !m_actionDraft.text.empty() && !IsValidMaterialTexturePath(m_actionDraft.text))
        return false;
    for (const std::string& argument : m_actionDraft.args) {
        if (!ExpressionCheck(argument, scene).error.empty())
            return false;
    }
    return true;
}

std::optional<EventPickerResult> EventPickerDialog::Confirm(const Scene& scene)
{
    if (!DraftValid(scene))
        return std::nullopt;
    EventPickerResult result;
    result.eventId = m_eventId;
    result.condition = m_condition;
    result.rowId = m_editingRowId;
    if (m_condition) {
        result.conditionValue = m_conditionDraft;
        result.parentConditionId = m_editingRowId == 0 ? m_parentConditionId : 0;
        // Navigating to another item rebuilds the draft; an edited row keeps
        // its original id so the sheet row is updated, never orphaned.
        if (m_editingRowId != 0)
            result.conditionValue.id = m_editingRowId;
    } else {
        result.actionValue = m_actionDraft;
        if (m_editingRowId != 0)
            result.actionValue.id = m_editingRowId;
    }
    return result;
}

bool EventPickerDialog::NormalizeDraft(Scene& scene, std::string& error)
{
    // The fields show object names; the sheet stores ids.
    if (m_condition) {
        // String-expression fields stay in display form: the numeric
        // converter would mangle the quoted literals around them. Their
        // ToString(...) numbers resolve names again at Play compile time.
        const bool stringKind = m_conditionDraft.kind == ConditionKind::CompareStrings ||
            m_conditionDraft.kind == ConditionKind::SceneExists ||
            m_conditionDraft.kind == ConditionKind::ScenePreloaded ||
            m_conditionDraft.kind == ConditionKind::SceneLoadingProgress;
        if (!stringKind) {
            std::string stored;
            if (!ToStorageForm(m_conditionDraft.value, scene, stored, &error))
                return false;
            m_conditionDraft.value = std::move(stored);
        }
        if (m_conditionDraft.kind == ConditionKind::CompareNumbers ||
            m_conditionDraft.kind == ConditionKind::SceneLoadingProgress) {
            std::string storedSecond;
            if (!ToStorageForm(m_conditionDraft.secondValue, scene, storedSecond, &error))
                return false;
            m_conditionDraft.secondValue = std::move(storedSecond);
        }
        for (const RowDiagnostic& diagnostic : AnalyzeCondition(scene, m_conditionDraft)) {
            if (diagnostic.severity == RowDiagnosticSeverity::Error) {
                error = diagnostic.message;
                return false;
            }
        }
    } else {
        for (std::string& argument : m_actionDraft.args) {
            std::string stored;
            if (!ToStorageForm(argument, scene, stored, &error))
                return false;
            argument = std::move(stored);
        }
        for (const RowDiagnostic& diagnostic : AnalyzeAction(scene, m_actionDraft)) {
            if (diagnostic.severity == RowDiagnosticSeverity::Error) {
                error = diagnostic.message;
                return false;
            }
        }
    }
    return true;
}

std::optional<EventPickerResult> EventPickerDialog::DrawParameters(Scene& scene)
{
    std::optional<EventPickerResult> result;
    AutoCompleteContext* overlay = nullptr;
    if (m_condition) {
        Condition& draft = m_conditionDraft;
        const auto compareAndValue = [&]() {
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
            if (draft.kind == ConditionKind::MaterialNumber ||
                draft.kind == ConditionKind::MaterialColor) {
                MaterialRangeHint(draft.materialProperty);
            } else if (draft.kind == ConditionKind::ObjectNumber) {
                const std::string_view id = draft.property == ObjectProperty::Opacity
                    ? std::string_view("opacity")
                    : draft.property == ObjectProperty::AlphaCutoff
                    ? std::string_view("alphaCutoff")
                    : draft.property == ObjectProperty::Transmission
                    ? std::string_view("transmission")
                    : std::string_view();
                if (!id.empty()) {
                    MaterialRangeHint(MaterialPropertyIndex(id));
                } else if (IsLightProperty(draft.property)) {
                    const ValueRange range = PropertyRange(draft.property);
                    ImGui::TextDisabled("Allowed range: %g to %g", range.lo, range.hi);
                }
            }
            ExpressionField(scene, "Value to compare", draft.value, overlay);
        };
        if (draft.kind == ConditionKind::KeyJustPressed ||
            draft.kind == ConditionKind::KeyPressed ||
            draft.kind == ConditionKind::KeyReleased) {
            ImGui::TextUnformatted("Key");
            DrawKeyPicker();
        } else if (draft.kind == ConditionKind::MouseButtonJustPressed ||
                   draft.kind == ConditionKind::MouseButtonPressed ||
                   draft.kind == ConditionKind::MouseButtonReleased ||
                   draft.kind == ConditionKind::ObjectClicked ||
                   draft.kind == ConditionKind::ObjectDragging) {
            if (draft.kind == ConditionKind::ObjectClicked ||
                draft.kind == ConditionKind::ObjectDragging) {
                ImGui::TextUnformatted("Object");
                ObjectCombo("##mouseObject", scene, draft.objectId);
            }
            ImGui::TextUnformatted("Mouse button");
            DrawMouseButtonPicker();
        } else if (draft.kind == ConditionKind::MouseWheel) {
            ImGui::TextUnformatted("Direction");
            static constexpr const char* directions[] = {"Up", "Down"};
            const std::uint8_t safe = draft.mode < 2 ? draft.mode : 0;
            ImGui::SetNextItemWidth(220.0F);
            if (ImGui::BeginCombo("##wheelDirection", directions[safe])) {
                for (std::uint8_t index = 0; index < 2; ++index) {
                    if (ImGui::Selectable(directions[index], draft.mode == index))
                        draft.mode = index;
                }
                ImGui::EndCombo();
            }
        } else if (draft.kind == ConditionKind::MouseOverObject ||
                   draft.kind == ConditionKind::MouseOverStarted ||
                   draft.kind == ConditionKind::MouseOverEnded) {
            ImGui::TextUnformatted("Object");
            ObjectCombo("##mouseObject", scene, draft.objectId);
            ImGui::TextUnformatted("Test");
            static constexpr const char* hoverModes[] = {"Topmost object",
                                                         "Ignore occlusion"};
            const std::uint8_t safe = draft.mode < 2 ? draft.mode : 0;
            ImGui::SetNextItemWidth(220.0F);
            if (ImGui::BeginCombo("##hoverMode", hoverModes[safe])) {
                for (std::uint8_t index = 0; index < 2; ++index) {
                    if (ImGui::Selectable(hoverModes[index], draft.mode == index))
                        draft.mode = index;
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Topmost hits only the nearest object under the cursor.\n"
                                  "Ignore occlusion hits any object under the ray (cheaper).");
        } else if (draft.kind == ConditionKind::LightEnabled ||
                   draft.kind == ConditionKind::LightShadowsEnabled ||
                   draft.kind == ConditionKind::LightShadowQuality) {
            ImGui::TextUnformatted("Light");
            ObjectCombo("##lightObject", scene, draft.objectId);
            if (draft.kind == ConditionKind::LightShadowQuality) {
                ImGui::TextUnformatted("Shadow quality");
                ShadowQualityCombo("##lightQuality", draft.mode);
            }
        } else if (draft.kind == ConditionKind::ObjectNumber ||
                   draft.kind == ConditionKind::ObjectDistance ||
                   draft.kind == ConditionKind::ObjectAngle ||
                   draft.kind == ConditionKind::ObjectFacingObject ||
                   draft.kind == ConditionKind::ObjectAngleBetween) {
            if (draft.kind == ConditionKind::ObjectDistance ||
                draft.kind == ConditionKind::ObjectFacingObject ||
                draft.kind == ConditionKind::ObjectAngleBetween) {
                ImGui::TextUnformatted("Other object");
                ObjectCombo("##otherObject", scene, draft.otherObjectId);
            }
            if (draft.kind == ConditionKind::ObjectAngle) {
                ImGui::TextUnformatted("Rotation axis");
                RotationAxisCombo(draft.axis);
            } else if (draft.kind == ConditionKind::ObjectFacingObject) {
                ImGui::TextUnformatted("Facing axis");
                AxisCombo(draft.axis);
            }
            compareAndValue();
        } else if (draft.kind == ConditionKind::ObjectSurfaceType ||
                   draft.kind == ConditionKind::ObjectTransparencyState) {
            const bool surface = draft.kind == ConditionKind::ObjectSurfaceType;
            ImGui::TextUnformatted(surface ? "Surface type" : "Transparency state");
            static constexpr const char* surfaces[] = {"Opaque", "Cutout", "Fade",
                                                       "Transparent"};
            static constexpr const char* states[] = {"Fully opaque", "Partially transparent",
                                                     "Fully invisible", "Uses blending"};
            const char* const* labels = surface ? surfaces : states;
            const std::uint8_t safe = draft.mode < 4 ? draft.mode : 0;
            ImGui::SetNextItemWidth(260.0F);
            if (ImGui::BeginCombo("##mode", labels[safe])) {
                for (std::uint8_t index = 0; index < 4; ++index) {
                    if (ImGui::Selectable(labels[index], draft.mode == index))
                        draft.mode = index;
                }
                ImGui::EndCombo();
            }
        } else if (draft.kind == ConditionKind::ObjectCollision ||
                   draft.kind == ConditionKind::ObjectCollisionStarted ||
                   draft.kind == ConditionKind::ObjectCollisionEnded ||
                   draft.kind == ConditionKind::ObjectInside) {
            ImGui::TextUnformatted("Other object");
            ObjectCombo("##otherObject", scene, draft.otherObjectId);
            ImGui::TextUnformatted("Shape");
            static constexpr const char* shapes[] = {"Bounds (cheapest)",
                                                     "Oriented box (exact for boxes)",
                                                     "Mesh (exact, most expensive)"};
            const bool inside = draft.kind == ConditionKind::ObjectInside;
            const int shapeCount = inside ? 2 : 3;
            const std::uint8_t safe =
                draft.mode < static_cast<std::uint8_t>(shapeCount) ? draft.mode : 0;
            ImGui::SetNextItemWidth(320.0F);
            if (ImGui::BeginCombo("##shape", shapes[safe])) {
                for (int index = 0; index < shapeCount; ++index) {
                    if (ImGui::Selectable(shapes[index],
                                          draft.mode == static_cast<std::uint8_t>(index)))
                        draft.mode = static_cast<std::uint8_t>(index);
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "Bounds is the cheapest, Oriented box is exact for boxes, Mesh is exact "
                    "for any shape and costs the most; prefer Bounds or Oriented box unless "
                    "you need triangle accuracy, and put cheap conditions (keys, distance) "
                    "before mesh collisions in the same event.");
            }
        } else if (draft.kind == ConditionKind::MaterialNumber ||
                   draft.kind == ConditionKind::MaterialColor ||
                   draft.kind == ConditionKind::MaterialChoice ||
                   draft.kind == ConditionKind::MaterialTexture ||
                   draft.kind == ConditionKind::MaterialTweening) {
            ImGui::TextUnformatted("Material property");
            MaterialFieldCombo("##materialProperty", draft.materialProperty,
                               draft.kind == ConditionKind::MaterialNumber
                                   ? MaterialFieldFilter::Number
                               : draft.kind == ConditionKind::MaterialColor
                                   ? MaterialFieldFilter::Color
                               : draft.kind == ConditionKind::MaterialChoice
                                   ? MaterialFieldFilter::Choice
                               : draft.kind == ConditionKind::MaterialTexture
                                   ? MaterialFieldFilter::Texture
                                   : MaterialFieldFilter::Any);
            MaterialSlotCombo("##materialSlot", scene, m_objectId, draft.slot);
            if (draft.kind == ConditionKind::MaterialNumber ||
                draft.kind == ConditionKind::MaterialColor) {
                if (draft.kind == ConditionKind::MaterialColor) {
                    ImGui::TextUnformatted("Color channel");
                    AxisCombo(draft.axis);
                }
                compareAndValue();
            } else if (draft.kind == ConditionKind::MaterialChoice) {
                ImGui::TextUnformatted("Value");
                MaterialChoiceCombo("##materialChoice", draft.materialProperty, draft.mode);
            } else if (draft.kind == ConditionKind::MaterialTexture) {
                ImGui::TextUnformatted("Texture test");
                static constexpr const char* tests[] = {"Has a texture", "Is exactly"};
                const std::uint8_t safe = draft.mode == 1 ? 1 : 0;
                ImGui::SetNextItemWidth(220.0F);
                if (ImGui::BeginCombo("##textureMode", tests[safe])) {
                    for (std::uint8_t index = 0; index < 2; ++index) {
                        if (ImGui::Selectable(tests[index], draft.mode == index))
                            draft.mode = index;
                    }
                    ImGui::EndCombo();
                }
                if (draft.mode == 1) {
                    ImGui::TextUnformatted("Texture path");
                    if (MaterialTextField(draft.text))
                        m_textureBrowseRequested = true;
                    MaterialTexturePathHint(draft.text);
                    // The sheet's texture actions already name the images:
                    // offer the ones for this property first, then the rest.
                    std::vector<std::string> sameProperty;
                    std::vector<std::string> others;
                    CollectSheetTexturePaths(scene, draft.materialProperty, sameProperty,
                                             others);
                    if (!sameProperty.empty() || !others.empty()) {
                        ImGui::SetNextItemWidth(360.0F);
                        if (ImGui::BeginCombo("##textureOptions",
                                             "Use a texture from this sheet")) {
                            for (const std::string& path : sameProperty)
                                if (ImGui::Selectable(path.c_str()))
                                    draft.text = path;
                            if (!others.empty()) {
                                ImGui::SeparatorText("Other textures");
                                for (const std::string& path : others)
                                    if (ImGui::Selectable(path.c_str()))
                                        draft.text = path;
                            }
                            ImGui::EndCombo();
                        }
                    }
                }
            }
        }
        else if (draft.kind == ConditionKind::CompareNumbers) {
            compareAndValue();
            ExpressionField(scene, "Second value to compare", draft.secondValue, overlay);
        } else if (draft.kind == ConditionKind::CompareStrings) {
            ImGui::TextUnformatted("Sign of the test");
            ImGui::SetNextItemWidth(220.0F);
            if (ImGui::BeginCombo("##stringCompare", CompareLabel(draft.compare).c_str())) {
                for (const CompareOp op : {CompareOp::Equal, CompareOp::NotEqual}) {
                    if (ImGui::Selectable(CompareLabel(op).c_str(), draft.compare == op))
                        draft.compare = op;
                }
                ImGui::EndCombo();
            }
            StringExpressionField(scene, "First text", draft.value);
            StringExpressionField(scene, "Second text", draft.secondValue);
            ImGui::TextDisabled(
                "Text expressions: \"literal\", SceneName(), CurrentSceneName(), "
                "PreviousSceneName(), SceneNameAt(index), ToString(number), joined with +.");
        } else if (draft.kind == ConditionKind::SceneExists) {
            SceneNameField(scene, "Scene name or text expression", draft.value);
            ImGui::TextDisabled("For example \"Level 2\" or SceneName() + \" copy\".");
        } else if (draft.kind == ConditionKind::ScenePreloaded) {
            SceneNameField(scene, "Scene name or text expression", draft.value);
            ImGui::TextDisabled(
                "True when every asset file of the scene has been read.\n"
                "Pair it with a Preload scene action.");
        } else if (draft.kind == ConditionKind::ObjectPreloaded) {
            ImGui::TextUnformatted("Object");
            ObjectCombo("##preloadedObject", scene, draft.objectId);
            ImGui::TextDisabled(
                "True when the object's model and texture files have been read.\n"
                "An object without file assets is always ready.");
        } else if (draft.kind == ConditionKind::SceneLoadingProgress) {
            ImGui::TextUnformatted("Sign of the test");
            ImGui::SetNextItemWidth(220.0F);
            if (ImGui::BeginCombo("##progressCompare", CompareLabel(draft.compare).c_str())) {
                for (std::size_t index = 0; index < static_cast<std::size_t>(CompareOp::Count);
                     ++index) {
                    const auto op = static_cast<CompareOp>(index);
                    if (ImGui::Selectable(CompareLabel(op).c_str(), draft.compare == op))
                        draft.compare = op;
                }
                ImGui::EndCombo();
            }
            SceneNameField(scene, "Scene name or text expression", draft.value);
            ExpressionField(scene, "Progress to compare (0 to 1)", draft.secondValue, overlay);
        } else if (draft.kind == ConditionKind::And || draft.kind == ConditionKind::Or ||
                   draft.kind == ConditionKind::Not) {
            ImGui::TextDisabled(
                "Add conditions inside it with its + Add condition button.\n"
                "An empty container never passes.");
        } else if (draft.kind == ConditionKind::TriggerOnceWhileTrue) {
            ImGui::TextDisabled(
                "True once when everything before it becomes true.\n"
                "It works best as the last condition of its group.");
        } else if (draft.kind == ConditionKind::AtBeginningOfScene) {
            ImGui::TextDisabled("True only on the first tick of the scene.");
        } else if (draft.kind == ConditionKind::GameJustResumed) {
            ImGui::TextDisabled("True for one tick after the game resumes from a pause.");
        } else if (draft.kind == ConditionKind::SceneJustResumed) {
            ImGui::TextDisabled(
                "True for one tick when this scene becomes active again through\n"
                "a Return to previous scene action.");
        }
    } else {
        Action& draft = m_actionDraft;
        if (draft.kind == ActionKind::CreateObject) {
            ImGui::TextUnformatted("Object to create");
            ObjectCombo("##createObject", scene, draft.objectId, true);
        }
        if (draft.kind == ActionKind::DeleteObject) {
            ImGui::TextUnformatted("Object to delete");
            ObjectCombo("##deleteObject", scene, draft.objectId, true);
            ImGui::TextUnformatted("What to delete");
            static constexpr const char* deleteModes[] = {
                "This object only", "Every instance of it"};
            const std::uint8_t safe = draft.mode < 2 ? draft.mode : 0;
            ImGui::SetNextItemWidth(260.0F);
            if (ImGui::BeginCombo("##deleteMode", deleteModes[safe])) {
                for (std::uint8_t index = 0; index < 2; ++index) {
                    if (ImGui::Selectable(deleteModes[index], draft.mode == index))
                        draft.mode = index;
                }
                ImGui::EndCombo();
            }
            ImGui::TextDisabled(
                "This object follows a created instance in the same event;\n"
                "every instance removes the runtime copies and keeps the source.");
        }
        if (draft.kind == ActionKind::ChangeScene ||
            draft.kind == ActionKind::PauseSceneAndStart) {
            ImGui::TextUnformatted("Scene name");
            SceneNameField(scene, "Scene name or text expression", draft.text);
            ImGui::TextDisabled(
                "For example \"Level 2\". The switch happens after the tick ends;\n"
                "a scene that does not exist changes nothing.");
            if (draft.kind == ActionKind::ChangeScene) {
                ImGui::TextUnformatted("Stop any other paused scenes?");
                const auto yesNoButton = [&draft](const char* label, const std::uint8_t mode,
                                                  const bool selected) {
                    if (selected)
                        ImGui::PushStyleColor(ImGuiCol_Button,
                                              ImVec4(0.26F, 0.59F, 0.98F, 1.0F));
                    const bool clicked = ImGui::Button(label);
                    if (selected)
                        ImGui::PopStyleColor();
                    if (clicked)
                        draft.mode = mode;
                };
                yesNoButton("Yes", 1, draft.mode == 1);
                ImGui::SameLine();
                yesNoButton("No", 0, draft.mode != 1);
            }
        }
        if (draft.kind == ActionKind::ReturnToPreviousScene) {
            ImGui::TextDisabled(
                "Returns to the scene below this one in the stack.\n"
                "Does nothing when there is none.");
        }
        if (draft.kind == ActionKind::PreloadScene) {
            ImGui::TextUnformatted("Scene name");
            SceneNameField(scene, "Scene name or text expression", draft.text);
            ImGui::TextDisabled(
                "Reads the scene's asset files in the background.\n"
                "Pair it with Scene is preloaded or Scene loading progress.");
        }
        if (draft.kind == ActionKind::PreloadObject) {
            ImGui::TextUnformatted("Object to preload");
            ObjectCombo("##preloadObject", scene, draft.objectId, true);
            ImGui::TextDisabled("Reads the object's model and texture files in the background.");
        }
        if (draft.kind == ActionKind::SetCursorMode) {
            ImGui::TextUnformatted("Cursor mode");
            static constexpr const char* modes[] = {"Normal", "Hidden", "Locked"};
            const std::uint8_t safe =
                draft.mode < static_cast<std::uint8_t>(CursorMode::Count) ? draft.mode : 0;
            ImGui::SetNextItemWidth(220.0F);
            if (ImGui::BeginCombo("##cursorMode", modes[safe])) {
                for (std::uint8_t index = 0;
                     index < static_cast<std::uint8_t>(CursorMode::Count); ++index) {
                    if (ImGui::Selectable(modes[index], draft.mode == index))
                        draft.mode = index;
                }
                ImGui::EndCombo();
            }
            ImGui::TextDisabled(
                "Alt, Pause, Stop and focus loss always release the cursor.");
        }
        if (draft.kind == ActionKind::SetLightEnabled ||
            draft.kind == ActionKind::SetLightShadowsEnabled) {
            ImGui::TextUnformatted("Mode");
            static constexpr const char* modes[] = {"Off", "On", "Toggle"};
            const std::uint8_t safe = draft.mode < 3 ? draft.mode : 0;
            ImGui::SetNextItemWidth(220.0F);
            if (ImGui::BeginCombo("##lightMode", modes[safe])) {
                for (std::uint8_t index = 0; index < 3; ++index) {
                    if (ImGui::Selectable(modes[index], draft.mode == index))
                        draft.mode = index;
                }
                ImGui::EndCombo();
            }
        }
        if (draft.kind == ActionKind::SetLightShadowQuality) {
            ImGui::TextUnformatted("Shadow quality");
            ShadowQualityCombo("##lightQuality", draft.mode);
        }
        if (draft.kind == ActionKind::ObjectNumber && IsLightProperty(draft.property)) {
            const ValueRange range = PropertyRange(draft.property);
            ImGui::TextDisabled("Allowed range: %g to %g", range.lo, range.hi);
        }
        if (draft.kind == ActionKind::ObjectNumber ||
            draft.kind == ActionKind::SetMaterialNumber ||
            draft.kind == ActionKind::SetMaterialColor) {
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
        if (NeedsOtherObject(draft.kind)) {
            ImGui::TextUnformatted("Other object");
            ObjectCombo("##otherObject", scene, draft.otherObjectId);
        }
        if (draft.kind == ActionKind::MoveLocal || draft.kind == ActionKind::RotateLocal ||
            draft.kind == ActionKind::RotateWorld) {
            ImGui::TextUnformatted("Axis");
            AxisCombo(draft.localAxis);
        }
        if (draft.kind == ActionKind::RotateTowardAngle) {
            ImGui::TextUnformatted("Rotation axis");
            RotationAxisCombo(draft.localAxis);
        }
        if (draft.kind == ActionKind::SetMaterialNumber ||
            draft.kind == ActionKind::SetMaterialColor ||
            draft.kind == ActionKind::SetMaterialChoice ||
            draft.kind == ActionKind::SetMaterialTexture ||
            draft.kind == ActionKind::TweenMaterialNumber ||
            draft.kind == ActionKind::TweenMaterialColor ||
            draft.kind == ActionKind::ResetMaterialProperty ||
            draft.kind == ActionKind::FadeOpacity) {
            if (draft.kind != ActionKind::FadeOpacity) {
                ImGui::TextUnformatted("Material property");
                MaterialFieldCombo("##materialProperty", draft.materialProperty,
                                   draft.kind == ActionKind::SetMaterialNumber ||
                                           draft.kind == ActionKind::TweenMaterialNumber
                                       ? MaterialFieldFilter::Number
                                   : draft.kind == ActionKind::SetMaterialColor ||
                                           draft.kind == ActionKind::TweenMaterialColor
                                       ? MaterialFieldFilter::Color
                                   : draft.kind == ActionKind::SetMaterialChoice
                                       ? MaterialFieldFilter::Choice
                                   : draft.kind == ActionKind::SetMaterialTexture
                                       ? MaterialFieldFilter::Texture
                                       : MaterialFieldFilter::Any);
            }
            MaterialSlotCombo("##materialSlot", scene, m_objectId, draft.slot);
            if (draft.kind == ActionKind::SetMaterialChoice) {
                ImGui::TextUnformatted("Value");
                MaterialChoiceCombo("##materialChoice", draft.materialProperty, draft.mode);
            } else if (draft.kind == ActionKind::SetMaterialTexture) {
                ImGui::TextUnformatted("Texture path");
                if (MaterialTextField(draft.text))
                    m_textureBrowseRequested = true;
                MaterialTexturePathHint(draft.text);
            } else if (draft.kind == ActionKind::TweenMaterialNumber ||
                       draft.kind == ActionKind::TweenMaterialColor ||
                       draft.kind == ActionKind::FadeOpacity) {
                ImGui::TextUnformatted("Easing");
                EasingCombo("##easing", draft.mode);
            }
            if (draft.kind == ActionKind::SetMaterialNumber ||
                draft.kind == ActionKind::SetMaterialColor ||
                draft.kind == ActionKind::TweenMaterialNumber ||
                draft.kind == ActionKind::TweenMaterialColor) {
                MaterialRangeHint(draft.materialProperty);
            } else if (draft.kind == ActionKind::FadeOpacity) {
                MaterialRangeHint(MaterialPropertyIndex("opacity"));
            }
        }
        if (draft.kind == ActionKind::SetLightColor ||
            draft.kind == ActionKind::SetMaterialColor ||
            draft.kind == ActionKind::TweenMaterialColor)
            ColorSwatch("##colorSwatch", draft.args);
        const ArgumentLabelSet labels = LabelsFor(draft.kind);
        for (std::size_t index = 0; index < draft.args.size(); ++index) {
            const char* label = index < labels.count ? labels.labels[index] : "Value";
            ExpressionField(scene, label, draft.args[index], overlay);
        }
    }

    const std::string preview = m_condition ? DescribeCondition(scene, m_conditionDraft)
                                           : DescribeAction(scene, m_actionDraft);
    ImGui::Separator();
    ImGui::TextWrapped("%s", preview.c_str());
    if (!m_parameterError.empty())
        ImGui::TextColored(ImVec4(1.0F, 0.35F, 0.35F, 1.0F), "%s", m_parameterError.c_str());
    ImGui::BeginDisabled(!DraftValid(scene));
    if (ImGui::Button(m_editingRowId == 0 ? "Add" : "Apply")) {
        std::string error;
        if (NormalizeDraft(scene, error)) {
            m_parameterError.clear();
            result = Confirm(scene);
        } else {
            m_parameterError = std::move(error);
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
        Close();
    }
    DrawAutoCompleteOverlay(overlay);
    return result;
}

std::optional<EventPickerResult> EventPickerDialog::Draw(
    Scene& scene, const std::vector<std::string>* sceneNames)
{
    m_sceneNames = sceneNames;
    if (!m_open)
        return std::nullopt;
    if (m_needsDisplayConversion) {
        // Stored expressions use object ids; the fields show current names.
        if (m_condition)
            m_conditionDraft.value = ToDisplayForm(m_conditionDraft.value, scene);
        else
            for (std::string& argument : m_actionDraft.args)
                argument = ToDisplayForm(argument, scene);
        m_needsDisplayConversion = false;
    }
    if (m_justOpened) {
        ImGui::OpenPopup("Add event row");
        m_justOpened = false;
    }
    const ImVec2 workSize = ImGui::GetMainViewport()->WorkSize;
    const float margin = 24.0F;
    const float maximumWidth = (std::max)(workSize.x - margin * 2.0F, 200.0F);
    const float maximumHeight = (std::max)(workSize.y - margin * 2.0F, 160.0F);
    const float width = (std::min)((std::max)(workSize.x * 0.7F, 480.0F), maximumWidth);
    const float height = (std::min)((std::max)(workSize.y * 0.7F, 320.0F), maximumHeight);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2((std::min)(320.0F, maximumWidth), (std::min)(200.0F, maximumHeight)),
        ImVec2(maximumWidth, maximumHeight));
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));

    std::optional<EventPickerResult> result;
    if (ImGui::BeginPopupModal("Add event row", nullptr,
                              ImGuiWindowFlags_NoSavedSettings)) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
            Close();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && !ImGui::GetIO().WantTextInput) {
            if (m_page == Page::SourceChoice)
                RequestClose();
            else
                GoBack();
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
