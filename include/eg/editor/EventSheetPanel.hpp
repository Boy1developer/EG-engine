#pragma once

#include <eg/editor/EventPickerDialog.hpp>
#include <eg/engine/EventClipboard.hpp>
#include <eg/engine/EventDropMath.hpp>
#include <eg/engine/EventSheet.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace eg {
class Scene;
}

namespace eg::editor {

struct EventSheetPanelContext {
    bool readOnly = false;
    // Source event ids that ran in the last tick (debug highlight). Null when
    // tracing is off.
    const std::vector<std::uint64_t>* firedEvents = nullptr;
    // An image the editor picked for the open texture field of the row picker.
    const std::string* browsedTexturePath = nullptr;
    // Stable key of the open scene (project root and scene name, or an
    // unsaved-scene token): pasted rows copied from the same scene trust
    // their object ids. Empty disables the trust shortcut.
    std::string sceneOrigin;
    // Every project scene name for the scene-name dropdowns in the row
    // picker. Null (or empty) without a project: the picker then offers
    // only the free text expression field.
    const std::vector<std::string>* sceneNames = nullptr;
};

struct EventSheetPanelOutput {
    bool changed = false;
    EventSheet before;
    EventSheet after;
    // The picker's texture Add button wants a file dialog this frame.
    bool textureBrowseRequested = false;
    // One-line feedback for the editor status line (copy/paste summaries,
    // rejected pastes). Empty when there is nothing to say.
    std::string statusMessage;
};

// Table view of the scene's event sheet: numbered events with condition and
// action columns, add bars, multi-selection, context menus, keyboard
// shortcuts (copy/cut/paste/duplicate/delete) and clipboard support. The
// layout and the row sentences are cached and only rebuilt when the sheet or
// the object names change, so a 10 000-event sheet stays smooth; the
// clipboard is only read on a menu open or a paste, never per frame.
class EventSheetPanel {
public:
    EventSheetPanelOutput Draw(Scene& scene, const EventSheetPanelContext& context);
    // Drops layout/sentence caches and the selection after an external scene
    // change (scene switch, load).
    void Reset();
    // Drops layout/sentence caches after undo/redo but keeps the selected ids
    // that still exist, so the user does not lose their place.
    void RefreshAfterHistory(const EventSheet& sheet);

private:
    enum class SelectionScope { None, Events, Conditions, Actions };

    struct CachedRow {
        std::string sentence;
        std::string reason;  // empty when the row is complete
        std::string warning; // first non-blocking diagnostic
        bool Incomplete() const { return !reason.empty(); }
    };

    enum class EditKind {
        None,
        AddEvent,
        InsertEventAfter,
        AddChildEvent,
        MoveEventUp,
        MoveEventDown,
        IndentEvent,
        OutdentEvent,
        ToggleEvent,
        MoveConditionUp,
        MoveConditionDown,
        InvertCondition,
        MoveActionUp,
        MoveActionDown,
        RemoveSelection, // events or rows, depending on the selection scope
        DuplicateSelection,
        PasteRows,   // payload into eventId after rowId (0 = end of the column)
        PasteEvents, // payload after eventId (0 = end of the sheet)
        DropEvent,   // ids = {insertIndex}, rowId = depth, copy = Ctrl+drag
        DropRows,    // payload into eventId after rowId (0 = end), ids = moved rows
    };

    struct PendingEdit {
        EditKind kind = EditKind::None;
        std::uint64_t eventId = 0;
        std::uint64_t rowId = 0;
        bool copy = false;
        std::vector<std::uint64_t> ids;
        EventClipboardPayload payload;
        EventClipboardObjectContext objectContext;
    };

    float RowHeight() const;
    float EventHeight(const Event& event, float rowHeight, float conditionWidth,
                      float actionWidth, Scene& scene);
    void RebuildLayout(EventSheet& sheet, Scene& scene, float usableWidth);
    void RefreshSentences(Scene& scene);
    const CachedRow& Row(Scene& scene, std::uint64_t id, const Condition& condition);
    const CachedRow& Row(Scene& scene, std::uint64_t id, const Action& action);

    bool IsSelected(std::uint64_t id) const;
    void ClearSelection();
    void SelectOnly(SelectionScope scope, std::uint64_t eventId, std::uint64_t id);
    void ToggleSelection(SelectionScope scope, std::uint64_t eventId, std::uint64_t id);
    void SelectRange(EventSheet& sheet, SelectionScope scope, std::uint64_t eventId,
                     std::uint64_t id);
    void SelectAll(const EventSheet& sheet);
    void SetSelection(SelectionScope scope, std::vector<std::uint64_t> ids);
    void PruneSelection(const EventSheet& sheet);

    std::string ReadClipboardText() const;
    void WriteClipboardText(const std::string& text);
    const EventClipboardPayload* CachedClipboard();
    void InvalidateClipboardCache();
    EventClipboardObjectContext ObjectContext(Scene& scene) const;

    void CopySelection(Scene& scene);
    void CutSelection(Scene& scene);
    void PasteSelection(Scene& scene, std::uint64_t eventId, std::uint64_t afterRowId);
    void PasteEventSelection(Scene& scene, std::uint64_t afterEventId);
    void DuplicateSelection();
    void RemoveSelection();
    void OpenPrimaryRow(Scene& scene);
    // One frame of an event or row drag: starts after a 4 px move, shows the
    // ghost and indicator, applies one pending edit on release.
    void UpdateEventDrag(Scene& scene, const EventSheetPanelContext& context,
                         float originX, float originY, float width, float rowHeight);
    std::size_t HoveredEventIndex(const EventSheet& sheet, float y, float originY) const;
    void RequestEdit(const EditKind kind, std::uint64_t eventId, std::uint64_t rowId = 0);
    void ApplyPendingEdit(EventSheet& sheet, EventSheetPanelOutput& output);

    SelectionScope m_selectionScope = SelectionScope::None;
    std::vector<std::uint64_t> m_selectedIds; // document order
    std::uint64_t m_anchorId = 0;
    std::uint64_t m_selectedEventId = 0; // the event the selection belongs to
    // Clipboard cache: filled only when a menu opens or a paste is pressed.
    std::optional<EventClipboardPayload> m_clipboard;
    bool m_clipboardCached = false;
    std::string m_clipboardError;
    // In-memory copy for hosts without an OS clipboard (headless runs).
    std::string m_localClipboardText;
    std::string m_statusMessage;
    std::string m_sceneOrigin;

    // Event drag state (UI only): pending until the pointer moves 4 px.
    enum class DragMode { None, Pending, Active };
    enum class DragKind { None, Event, Row };
    DragMode m_dragMode = DragMode::None;
    DragKind m_dragKind = DragKind::None;
    std::uint64_t m_dragSourceId = 0;
    float m_dragStartX = 0.0F;
    float m_dragStartY = 0.0F;
    bool m_dragCopy = false;
    std::string m_dragLabel; // preformatted ghost text, built once
    // Cached ghost width so the drag frame never re-measures text.
    float m_dragLabelWidth = 0.0F;
    EventDropTarget m_dropTarget;
    // Row drop target recorded while drawing rows (same kind only).
    SelectionScope m_rowDragScope = SelectionScope::None;
    std::uint64_t m_rowDropEventId = 0;
    std::uint64_t m_rowDropAfterId = 0;
    float m_rowDropY = 0.0F;
    bool m_rowDropValid = false;
    // Pointer offset inside the grabbed row so the ghost stays planted
    // where it was grabbed instead of jumping to the text start.
    float m_dragGrabOffsetY = 0.0F;

    float m_split = 0.5F;
    bool m_splitManual = false;
    float m_lastUsableWidth = -1.0F;
    bool m_layoutDirty = true;
    std::vector<float> m_offsets; // one entry per event plus the total height
    std::vector<float> m_heights; // per event; 0 when hidden under a collapsed parent
    std::vector<bool> m_hidden;   // per event: inside a collapsed subtree
    std::vector<int> m_hiddenCounts; // per collapsed event: its hidden descendants
    std::vector<std::string> m_numbers; // precomputed hierarchical labels
    // Collapsed events are UI-only state: never saved and not part of undo.
    std::unordered_set<std::uint64_t> m_collapsed;
    std::unordered_map<std::uint64_t, CachedRow> m_rows;
    std::size_t m_nameSignature = 0;
    PendingEdit m_pending;
    EventPickerDialog m_picker;
};

} // namespace eg::editor
