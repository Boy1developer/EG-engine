#pragma once

#include <eg/engine/EventSheet.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace eg {
class Scene;
}

namespace eg::editor {

// Creates or edits one condition/action row. The dialog only prepares the
// value; EventSheetPanel applies it to the sheet, so undo stays in one place.
struct EventPickerResult {
    std::uint64_t eventId = 0;
    bool condition = true;
    std::uint64_t rowId = 0; // 0 = new row, otherwise the edited row
    // New condition only: insert it as a child of this container (0 = append
    // at the end of the event's conditions).
    std::uint64_t parentConditionId = 0;
    Condition conditionValue{};
    Action actionValue{};
};

// Large modal that builds a condition or action: source choice first
// (Objects | More conditions/actions), then a breadcrumb page stack, then
// the parameter editor.
class EventPickerDialog {
public:
    void OpenForNewCondition(std::uint64_t eventId);
    // New condition inserted as a child of the given container condition.
    void OpenForNewConditionInContainer(std::uint64_t eventId, std::uint64_t parentConditionId);
    void OpenForNewAction(std::uint64_t eventId);
    void OpenForCondition(std::uint64_t eventId, const Condition& condition);
    void OpenForAction(std::uint64_t eventId, const Action& action);
    void Close();
    bool IsOpen() const { return m_open; }

    // Draws the modal; returns a result when the user confirmed. sceneNames
    // (every project scene) feeds the scene-name dropdowns and is kept only
    // for this call; null/empty shows only the expression field.
    std::optional<EventPickerResult> Draw(Scene& scene,
                                          const std::vector<std::string>* sceneNames = nullptr);

    // The texture Add button asked for a file dialog since the last call.
    bool TakeTextureBrowseRequest();
    // The editor picked an image: fills the open texture field (ignored when
    // the picker closed meanwhile).
    void SetBrowsedTexture(const std::string& path);

private:
    enum class Page { SourceChoice, ObjectList, ObjectItems, GlobalItems, Parameters };

    void Open(std::uint64_t eventId, bool condition, std::uint64_t rowId,
              const Condition* conditionValue, const Action* actionValue);
    void OpenParameters(Page parent);
    void GoBack();
    void RequestClose();
    void StartObjectItemCondition(ObjectProperty property, bool distance);
    void StartObjectItemAction(ObjectProperty property, ActionKind kind);
    void StartKeyCondition(ConditionKind kind);
    std::string PageLabel(Page page) const;
    bool DraftValid(const Scene& scene) const;
    bool NormalizeDraft(Scene& scene, std::string& error);
    std::optional<EventPickerResult> Confirm(const Scene& scene);

    void DrawBreadcrumb();
    void DrawSourceChoice(Scene& scene);
    void DrawObjectList(Scene& scene);
    void DrawObjectItems(Scene& scene);
    std::optional<EventPickerResult> DrawGlobalItems(Scene& scene);
    std::optional<EventPickerResult> DrawParameters(Scene& scene);
    void DrawKeyPicker();
    void DrawMouseButtonPicker();
    // Scene-name rows: a dropdown of the project scenes, or the free text
    // expression field in expression mode (see m_sceneExpressionMode).
    void SceneNameField(const Scene& scene, const char* label, std::string& value);

    bool m_open = false;
    bool m_justOpened = false;
    bool m_condition = true;
    std::uint64_t m_eventId = 0;
    std::uint64_t m_editingRowId = 0;
    std::uint64_t m_parentConditionId = 0; // container to insert a new condition into
    Page m_page = Page::SourceChoice;
    Page m_parametersParent = Page::ObjectItems;
    std::uint64_t m_objectId = 0;
    std::string m_objectName;
    char m_search[128]{};
    char m_keySearch[64]{};
    Condition m_conditionDraft{};
    Action m_actionDraft{};
    ObjectProperty m_property = ObjectProperty::PositionX;
    bool m_distance = false;
    ActionKind m_actionKind = ActionKind::ObjectNumber;
    bool m_keyListening = false;
    bool m_mouseListening = false;
    // The Add button next to a texture field asked for a file dialog.
    bool m_textureBrowseRequested = false;
    // Project scene names for the open Draw call (never owned).
    const std::vector<std::string>* m_sceneNames = nullptr;
    // Manual dropdown/expression choice for the scene-name field; reset by
    // Open so a reopened row starts from what its value looks like.
    std::optional<bool> m_sceneExpressionMode;
    bool m_needsDisplayConversion = true;
    std::string m_parameterError;
};

} // namespace eg::editor
