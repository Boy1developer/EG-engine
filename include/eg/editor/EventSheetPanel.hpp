#pragma once

#include <eg/editor/EventPickerDialog.hpp>
#include <eg/engine/EventSheet.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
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
};

struct EventSheetPanelOutput {
    bool changed = false;
    EventSheet before;
    EventSheet after;
    // The picker's texture Add button wants a file dialog this frame.
    bool textureBrowseRequested = false;
};

// Table view of the scene's event sheet: numbered events with condition and
// action columns, add bars, selection, context menus and keyboard navigation.
// The layout and the row sentences are cached and only rebuilt when the sheet
// or the object names change, so a 10 000-event sheet stays smooth.
class EventSheetPanel {
public:
    EventSheetPanelOutput Draw(Scene& scene, const EventSheetPanelContext& context);
    // Drops layout/sentence caches after an external sheet change (undo,
    // scene switch, load).
    void Reset();

private:
    struct CachedRow {
        std::string sentence;
        std::string reason;  // empty when the row is complete
        std::string warning; // first non-blocking diagnostic
        bool Incomplete() const { return !reason.empty(); }
    };    enum class EditKind {
        None,
        AddEvent,
        InsertEventAfter,
        RemoveEvent,
        MoveEventUp,
        MoveEventDown,
        DuplicateEvent,
        ToggleEvent,
        RemoveCondition,
        MoveConditionUp,
        MoveConditionDown,
        DuplicateCondition,
        InvertCondition,
        RemoveAction,
        MoveActionUp,
        MoveActionDown,
        DuplicateAction,
    };

    struct PendingEdit {
        EditKind kind = EditKind::None;
        std::uint64_t eventId = 0;
        std::uint64_t rowId = 0;
    };

    float RowHeight() const;
    float EventHeight(const Event& event, float rowHeight, float conditionWidth,
                      float actionWidth, Scene& scene);
    void RebuildLayout(EventSheet& sheet, Scene& scene, float usableWidth);
    void RefreshSentences(Scene& scene);
    const CachedRow& Row(Scene& scene, std::uint64_t id, const Condition& condition);
    const CachedRow& Row(Scene& scene, std::uint64_t id, const Action& action);
    void RequestEdit(const EditKind kind, std::uint64_t eventId, std::uint64_t rowId = 0);
    void ApplyPendingEdit(EventSheet& sheet, EventSheetPanelOutput& output);

    std::uint64_t m_selectedEventId = 0;
    std::uint64_t m_selectedRowId = 0;
    float m_split = 0.5F;
    bool m_splitManual = false;
    float m_lastUsableWidth = -1.0F;
    bool m_layoutDirty = true;
    std::vector<float> m_offsets; // one entry per event plus the total height
    std::vector<std::string> m_numbers; // precomputed gutter labels
    std::unordered_map<std::uint64_t, CachedRow> m_rows;
    std::size_t m_nameSignature = 0;
    PendingEdit m_pending;
    EventPickerDialog m_picker;
};

} // namespace eg::editor
