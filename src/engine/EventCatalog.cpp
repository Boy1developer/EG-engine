#include <eg/engine/EventCatalog.hpp>

#include <array>

namespace eg {

namespace {

template <typename Enum, std::size_t N>
std::string_view NameOf(const Enum value, const std::array<std::string_view, N>& names)
{
    const auto index = static_cast<std::size_t>(value);
    return index < names.size() ? names[index] : std::string_view{};
}

template <typename Enum, std::size_t N>
std::optional<Enum> EnumFromName(const std::string_view name,
                                const std::array<std::string_view, N>& names)
{
    for (std::size_t index = 0; index < names.size(); ++index) {
        if (names[index] == name)
            return static_cast<Enum>(index);
    }
    return std::nullopt;
}

constexpr std::array<std::string_view, static_cast<std::size_t>(CompareOp::Count)>
    kCompareOpNames{"=", "<", ">", "<=", ">=", "!="};
constexpr std::array<std::string_view, static_cast<std::size_t>(ModifyOp::Count)>
    kModifyOpNames{"=", "+", "-", "*", "/"};
constexpr std::array<std::string_view, static_cast<std::size_t>(ObjectProperty::Count)>
    kObjectPropertyNames{
        "position_x", "position_y", "position_z", "center_x", "center_y", "center_z",
        "bounds_left", "bounds_right", "bounds_bottom", "bounds_top", "bounds_back",
        "bounds_front", "bounds_center_x", "bounds_center_y", "bounds_center_z",
        "width", "height", "depth", "scale", "scale_x", "scale_y", "scale_z"};
constexpr std::array<std::string_view, static_cast<std::size_t>(ConditionKind::Count)>
    kConditionKindNames{"any_key_pressed", "any_key_released", "key_just_pressed",
                        "key_pressed", "key_released", "object_number", "object_distance"};
constexpr std::array<std::string_view, static_cast<std::size_t>(ActionKind::Count)>
    kActionKindNames{"object_number", "set_position", "set_center_position", "set_size",
                     "set_scale", "put_around_object", "put_around_position",
                     "separate_objects", "move_local"};
// Must stay in the same order as KeyCode.hpp.
constexpr auto kKeyCodeNames = std::to_array<std::string_view>({
    "None",
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
    "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "Left", "Right", "Up", "Down",
    "Space", "Enter", "Escape", "Tab", "Backspace", "Delete", "Insert",
    "Home", "End", "PageUp", "PageDown",
    "LeftShift", "RightShift", "LeftCtrl", "RightCtrl", "LeftAlt", "RightAlt",
    "Numpad0", "Numpad1", "Numpad2", "Numpad3", "Numpad4",
    "Numpad5", "Numpad6", "Numpad7", "Numpad8", "Numpad9",
    "NumpadAdd", "NumpadSubtract", "NumpadMultiply", "NumpadDivide",
    "NumpadDecimal", "NumpadEnter",
    "Semicolon", "Equals", "Comma", "Minus", "Period", "Slash", "Backslash",
    "LeftBracket", "RightBracket", "Apostrophe", "Grave",
});
static_assert(kKeyCodeNames.size() == static_cast<std::size_t>(KeyCode::Count),
              "every KeyCode needs exactly one stable name");

constexpr std::array<EventCatalogItem, 0> kNoItems{};

} // namespace

std::string_view ToString(const CompareOp op) { return NameOf(op, kCompareOpNames); }
std::string_view ToString(const ModifyOp op) { return NameOf(op, kModifyOpNames); }
std::string_view ToString(const ObjectProperty property)
{
    return NameOf(property, kObjectPropertyNames);
}
std::string_view ToString(const ConditionKind kind) { return NameOf(kind, kConditionKindNames); }
std::string_view ToString(const ActionKind kind) { return NameOf(kind, kActionKindNames); }
std::string_view ToString(const KeyCode key) { return NameOf(key, kKeyCodeNames); }

std::optional<CompareOp> CompareOpFromString(const std::string_view name)
{
    return EnumFromName<CompareOp>(name, kCompareOpNames);
}

std::optional<ModifyOp> ModifyOpFromString(const std::string_view name)
{
    return EnumFromName<ModifyOp>(name, kModifyOpNames);
}

std::optional<ObjectProperty> ObjectPropertyFromString(const std::string_view name)
{
    return EnumFromName<ObjectProperty>(name, kObjectPropertyNames);
}

std::optional<ConditionKind> ConditionKindFromString(const std::string_view name)
{
    return EnumFromName<ConditionKind>(name, kConditionKindNames);
}

std::optional<ActionKind> ActionKindFromString(const std::string_view name)
{
    return EnumFromName<ActionKind>(name, kActionKindNames);
}

std::optional<KeyCode> KeyCodeFromString(const std::string_view name)
{
    return EnumFromName<KeyCode>(name, kKeyCodeNames);
}

std::span<const EventCatalogItem> ObjectConditionItems() { return kNoItems; }
std::span<const EventCatalogItem> ObjectActionItems() { return kNoItems; }
std::span<const EventCatalogItem> GlobalConditionItems() { return kNoItems; }
std::span<const EventCatalogItem> GlobalActionItems() { return kNoItems; }

} // namespace eg
