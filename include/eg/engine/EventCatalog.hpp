#pragma once

#include <eg/engine/EventSheet.hpp>

#include <optional>
#include <span>
#include <string_view>

namespace eg {

// One condition or action as the UI, serializer and compiler see it. The
// stable id is what the file format stores; the label is the English
// sentence shown in the editor.
struct EventCatalogItem {
    std::string_view id;
    std::string_view label;
    std::string_view category;
    std::string_view icon;
};

// Stable string forms shared by the scene file format and the editor.
std::string_view ToString(CompareOp op);
std::string_view ToString(ModifyOp op);
std::string_view ToString(ObjectProperty property);
std::string_view ToString(ConditionKind kind);
std::string_view ToString(ActionKind kind);
std::string_view ToString(KeyCode key);
std::string_view ToString(MouseButton button);
std::string_view ToString(CursorMode mode);

std::optional<CompareOp> CompareOpFromString(std::string_view name);
std::optional<ModifyOp> ModifyOpFromString(std::string_view name);
std::optional<ObjectProperty> ObjectPropertyFromString(std::string_view name);
std::optional<ConditionKind> ConditionKindFromString(std::string_view name);
std::optional<ActionKind> ActionKindFromString(std::string_view name);
std::optional<KeyCode> KeyCodeFromString(std::string_view name);
std::optional<MouseButton> MouseButtonFromString(std::string_view name);
std::optional<CursorMode> CursorModeFromString(std::string_view name);

// Number of expression arguments an action kind takes. Single source of
// truth for the runtime compiler and the editor picker.
std::size_t ActionArgumentCount(ActionKind kind);

// True when the action refers to a second object (the "other" picker).
bool ActionNeedsOtherObject(ActionKind kind);

// True for rows that read or write a material property. A light object has
// no material: the picker hides these rows for it and the sheet marks an
// existing one as incomplete.
bool IsMaterialConditionKind(ConditionKind kind);
bool IsMaterialActionKind(ActionKind kind);

// Human-readable text for the sheet table and pickers.
std::string_view ObjectPropertyLabel(ObjectProperty property);
std::string_view CompareOpWords(CompareOp op);

class Scene;
// One-line sentence for a row, for example
// `Center X position of "Cube 1" is greater than 5`.
std::string DescribeCondition(const Scene& scene, const Condition& condition);
std::string DescribeAction(const Scene& scene, const Action& action);

// Catalog tables, filled in by the UI and semantics steps. Empty spans mean
// the catalog for that page has no items yet.
std::span<const EventCatalogItem> ObjectConditionItems();
std::span<const EventCatalogItem> ObjectActionItems();
std::span<const EventCatalogItem> GlobalConditionItems();
std::span<const EventCatalogItem> GlobalActionItems();

} // namespace eg
