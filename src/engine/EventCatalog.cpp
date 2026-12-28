#include <eg/engine/EventCatalog.hpp>

#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/Scene.hpp>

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
        "width", "height", "depth", "scale", "scale_x", "scale_y", "scale_z",
        "rotation_x", "rotation_y", "rotation_z", "opacity", "alpha_cutoff", "transmission",
        "light_intensity", "light_color_r", "light_color_g", "light_color_b",
        "light_shadow_strength", "light_shadow_bias"};
constexpr std::array<std::string_view, static_cast<std::size_t>(ConditionKind::Count)>
    kConditionKindNames{"any_key_pressed", "any_key_released", "key_just_pressed",
                        "key_pressed", "key_released", "object_number", "object_distance",
                        "object_angle", "object_facing_object", "object_angle_between",
                        "object_collision", "object_collision_started",
                        "object_collision_ended", "object_inside", "object_surface_type",
                        "object_transparency_state", "material_number", "material_color",
                        "material_choice", "material_texture", "material_tweening",
                        "object_opacity_fading", "any_mouse_button_pressed",
                        "any_mouse_button_released", "mouse_button_just_pressed",
                        "mouse_button_pressed", "mouse_button_released", "mouse_wheel",
                        "mouse_moved", "mouse_in_viewport", "mouse_on_ground",
                        "mouse_over_object", "mouse_over_started", "mouse_over_ended",
                        "object_clicked", "object_dragging", "cursor_locked",
                        "light_enabled", "light_shadows_enabled", "light_shadow_quality",
                        "and", "or", "not", "trigger_once_while_true",
                        "compare_two_numbers", "compare_two_strings",
                        "at_beginning_of_scene", "scene_exists", "game_just_resumed",
                        "scene_just_resumed", "scene_preloaded", "object_preloaded",
                        "scene_loading_progress"};
constexpr std::array<std::string_view, static_cast<std::size_t>(ActionKind::Count)>
    kActionKindNames{"object_number", "set_position", "set_center_position", "set_size",
                     "set_scale", "put_around_object", "put_around_position",
                     "separate_objects", "move_local", "set_rotation", "rotate_local",
                     "rotate_world", "match_rotation", "look_at_object", "look_at_position",
                     "rotate_toward_angle", "set_material_number", "set_material_color",
                     "set_material_choice", "set_material_texture", "tween_material_number",
                     "tween_material_color", "reset_material_property", "fade_opacity",
                     "set_cursor_mode", "set_light_color", "set_light_enabled",
                     "set_light_shadows_enabled", "set_light_shadow_quality",
                     "create_object", "delete_object", "change_scene",
                     "pause_scene_and_start", "return_to_previous_scene", "preload_scene",
                     "preload_object"};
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
// Must stay in the same order as MouseCode.hpp.
constexpr auto kMouseButtonNames = std::to_array<std::string_view>({
    "None", "Left", "Right", "Middle", "X1", "X2",
});
static_assert(kMouseButtonNames.size() == static_cast<std::size_t>(MouseButton::Count),
              "every MouseButton needs exactly one stable name");
// Must stay in the same order as MouseCode.hpp.
constexpr auto kCursorModeNames = std::to_array<std::string_view>({
    "Normal", "Hidden", "Locked",
});
static_assert(kCursorModeNames.size() == static_cast<std::size_t>(CursorMode::Count),
              "every CursorMode needs exactly one stable name");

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
std::string_view ToString(const MouseButton button) { return NameOf(button, kMouseButtonNames); }
std::string_view ToString(const CursorMode mode) { return NameOf(mode, kCursorModeNames); }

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

std::optional<MouseButton> MouseButtonFromString(const std::string_view name)
{
    return EnumFromName<MouseButton>(name, kMouseButtonNames);
}

std::optional<CursorMode> CursorModeFromString(const std::string_view name)
{
    return EnumFromName<CursorMode>(name, kCursorModeNames);
}

std::size_t ActionArgumentCount(const ActionKind kind)
{
    switch (kind) {
    case ActionKind::ObjectNumber: return 1;
    case ActionKind::SetPosition:
    case ActionKind::SetCenterPosition:
    case ActionKind::SetSize:
    case ActionKind::SetScale:
    case ActionKind::PutAroundObject: return 3;
    case ActionKind::PutAroundPosition: return 6;
    case ActionKind::SeparateObjects: return 0;
    case ActionKind::MoveLocal: return 1;
    case ActionKind::SetRotation: return 3;
    case ActionKind::RotateLocal:
    case ActionKind::RotateWorld: return 1;
    case ActionKind::MatchRotation:
    case ActionKind::LookAtObject: return 0;
    case ActionKind::LookAtPosition: return 3;
    case ActionKind::RotateTowardAngle: return 2;
    case ActionKind::SetMaterialNumber: return 1;
    case ActionKind::SetMaterialColor: return 3;
    case ActionKind::SetMaterialChoice: return 0;
    case ActionKind::SetMaterialTexture: return 0;
    case ActionKind::TweenMaterialNumber: return 2;
    case ActionKind::TweenMaterialColor: return 4;
    case ActionKind::ResetMaterialProperty: return 0;
    case ActionKind::FadeOpacity: return 2;
    case ActionKind::SetLightColor: return 3;
    case ActionKind::CreateObject: return 3;
    default: return 0;
    }
}

bool ActionNeedsOtherObject(const ActionKind kind)
{
    return kind == ActionKind::PutAroundObject || kind == ActionKind::SeparateObjects ||
        kind == ActionKind::MatchRotation || kind == ActionKind::LookAtObject;
}

std::span<const EventCatalogItem> ObjectConditionItems() { return kNoItems; }
std::span<const EventCatalogItem> ObjectActionItems() { return kNoItems; }
std::span<const EventCatalogItem> GlobalConditionItems() { return kNoItems; }
std::span<const EventCatalogItem> GlobalActionItems() { return kNoItems; }

std::string_view ObjectPropertyLabel(const ObjectProperty property)
{
    constexpr auto labels = std::to_array<std::string_view>({
        "X position", "Y position", "Z position",
        "Center X position", "Center Y position", "Center Z position",
        "Bounding box left position", "Bounding box right position",
        "Bounding box bottom position", "Bounding box top position",
        "Bounding box back position", "Bounding box front position",
        "Bounding box center X position", "Bounding box center Y position",
        "Bounding box center Z position",
        "Width", "Height", "Depth", "Scale", "Scale on X axis", "Scale on Y axis",
        "Scale on Z axis",
        "Rotation on X axis (pitch)", "Rotation on Y axis (yaw)",
        "Rotation on Z axis (roll)",
        "Opacity", "Alpha cutoff", "Transmission",
        "Light intensity", "Light color R", "Light color G", "Light color B",
        "Light shadow strength", "Light shadow bias",
    });
    static_assert(labels.size() == static_cast<std::size_t>(ObjectProperty::Count));
    return NameOf(property, labels);
}

std::string_view CompareOpWords(const CompareOp op)
{
    constexpr auto words = std::to_array<std::string_view>({
        "is equal to", "is less than", "is greater than", "is less than or equal to",
        "is greater than or equal to", "is not equal to"});
    return NameOf(op, words);
}

namespace {

std::string ObjectName(const Scene& scene, const std::uint64_t id)
{
    const SceneObject* object = scene.FindObject(id);
    return object == nullptr ? std::string("(missing object)") : "\"" + object->name + "\"";
}

std::string Argument(const Action& action, const std::size_t index)
{
    if (index >= action.args.size() || action.args[index].empty())
        return "?";
    return action.args[index];
}

std::string VectorText(const Action& action, const std::size_t first)
{
    return "(" + Argument(action, first) + ", " + Argument(action, first + 1) + ", " +
        Argument(action, first + 2) + ")";
}

std::string_view LocalAxisName(const std::uint8_t axis)
{
    return axis == 1 ? "Up (+Y)" : axis == 2 ? "Forward (+Z)" : "Right (+X)";
}

std::string_view RotationAxisName(const std::uint8_t axis)
{
    return axis == 1 ? "Y (yaw)" : axis == 2 ? "Z (roll)" : "X (pitch)";
}

std::string_view CollisionShapeName(const std::uint8_t mode)
{
    return mode == 1 ? "oriented box" : mode == 2 ? "mesh" : "bounds";
}

std::string_view SurfaceTypeName(const std::uint8_t mode)
{
    switch (mode) {
    case 1: return "Cutout";
    case 2: return "Fade";
    case 3: return "Transparent";
    default: return "Opaque";
    }
}

std::string_view TransparencyStateName(const std::uint8_t mode)
{
    switch (mode) {
    case 1: return "partially transparent";
    case 2: return "fully invisible";
    case 3: return "using blending";
    default: return "fully opaque";
    }
}

std::string MaterialLabel(const std::uint16_t field)
{
    const MaterialPropertyInfo* info = MaterialPropertyAt(field);
    return info == nullptr ? std::string("?") : std::string(info->label);
}

std::string SlotText(const std::uint8_t slot)
{
    return slot == 0 ? std::string() : " (slot " + std::to_string(slot) + ")";
}

std::string ChoiceName(const MaterialPropertyInfo& info, const int value)
{
    const int index = value - static_cast<int>(info.minimum);
    if (index >= 0 && static_cast<std::size_t>(index) < info.choices.size())
        return std::string(info.choices[static_cast<std::size_t>(index)]);
    return std::to_string(value);
}

std::string ChoiceNameFromMode(const MaterialPropertyInfo& info, const std::uint8_t mode)
{
    return ChoiceName(info, MaterialChoiceValue(info, mode));
}

std::string_view ColorChannelName(const std::uint8_t axis)
{
    return axis == 1 ? "G" : axis == 2 ? "B" : "R";
}

std::string_view EasingName(const std::uint8_t easing)
{
    switch (easing) {
    case 1: return "smooth step";
    case 2: return "ease in";
    case 3: return "ease out";
    default: return "linear";
    }
}

std::string EasingSuffix(const std::uint8_t easing)
{
    return easing == 0 ? std::string() : " (" + std::string(EasingName(easing)) + ")";
}

} // namespace

std::string DescribeCondition(const Scene& scene, const Condition& condition)
{
    std::string sentence = condition.negate ? "NOT " : "";
    switch (condition.kind) {
    case ConditionKind::AnyKeyPressed: sentence += "Any key is pressed"; break;
    case ConditionKind::AnyKeyReleased: sentence += "Any key was released"; break;
    case ConditionKind::KeyJustPressed:
        sentence += std::string(ToString(condition.key)) + " key was just pressed";
        break;
    case ConditionKind::KeyPressed:
        sentence += std::string(ToString(condition.key)) + " key is pressed";
        break;
    case ConditionKind::KeyReleased:
        sentence += std::string(ToString(condition.key)) + " key was released";
        break;
    case ConditionKind::ObjectNumber:
        sentence += std::string(ObjectPropertyLabel(condition.property)) + " of " +
            ObjectName(scene, condition.objectId) + " " +
            std::string(CompareOpWords(condition.compare)) + " " +
            (condition.value.empty() ? "?" : condition.value);
        break;
    case ConditionKind::ObjectDistance:
        sentence += "Distance between " + ObjectName(scene, condition.objectId) + " and " +
            ObjectName(scene, condition.otherObjectId) + " " +
            std::string(CompareOpWords(condition.compare)) + " " +
            (condition.value.empty() ? "?" : condition.value);
        break;
    case ConditionKind::ObjectAngle:
        sentence += "Rotation of " + ObjectName(scene, condition.objectId) + " on " +
            std::string(RotationAxisName(condition.axis)) + " " +
            std::string(CompareOpWords(condition.compare)) + " " +
            (condition.value.empty() ? "?" : condition.value);
        break;
    case ConditionKind::ObjectFacingObject:
        sentence += "Angle between " + ObjectName(scene, condition.objectId) + " facing " +
            std::string(LocalAxisName(condition.axis)) + " and " +
            ObjectName(scene, condition.otherObjectId) + " " +
            std::string(CompareOpWords(condition.compare)) + " " +
            (condition.value.empty() ? "?" : condition.value);
        break;
    case ConditionKind::ObjectAngleBetween:
        sentence += "Angle between the rotations of " + ObjectName(scene, condition.objectId) +
            " and " + ObjectName(scene, condition.otherObjectId) + " " +
            std::string(CompareOpWords(condition.compare)) + " " +
            (condition.value.empty() ? "?" : condition.value);
        break;
    case ConditionKind::ObjectCollision:
        sentence += ObjectName(scene, condition.objectId) + " is colliding with " +
            ObjectName(scene, condition.otherObjectId) + " (" +
            std::string(CollisionShapeName(condition.mode)) + ")";
        break;
    case ConditionKind::ObjectCollisionStarted:
        sentence += ObjectName(scene, condition.objectId) + " started colliding with " +
            ObjectName(scene, condition.otherObjectId) + " (" +
            std::string(CollisionShapeName(condition.mode)) + ")";
        break;
    case ConditionKind::ObjectCollisionEnded:
        sentence += ObjectName(scene, condition.objectId) + " stopped colliding with " +
            ObjectName(scene, condition.otherObjectId) + " (" +
            std::string(CollisionShapeName(condition.mode)) + ")";
        break;
    case ConditionKind::ObjectInside:
        sentence += ObjectName(scene, condition.objectId) + " is inside " +
            ObjectName(scene, condition.otherObjectId) + " (" +
            std::string(CollisionShapeName(condition.mode)) + ")";
        break;
    case ConditionKind::ObjectSurfaceType:
        sentence += "Surface type of " + ObjectName(scene, condition.objectId) + " is " +
            std::string(SurfaceTypeName(condition.mode));
        break;
    case ConditionKind::ObjectTransparencyState:
        sentence += "Transparency state of " + ObjectName(scene, condition.objectId) + " is " +
            std::string(TransparencyStateName(condition.mode));
        break;
    case ConditionKind::MaterialNumber:
        sentence += MaterialLabel(condition.materialProperty) + " of " +
            ObjectName(scene, condition.objectId) + SlotText(condition.slot) + " " +
            std::string(CompareOpWords(condition.compare)) + " " +
            (condition.value.empty() ? "?" : condition.value);
        break;
    case ConditionKind::MaterialColor:
        sentence += MaterialLabel(condition.materialProperty) + " (" +
            std::string(ColorChannelName(condition.axis)) + ") of " +
            ObjectName(scene, condition.objectId) + SlotText(condition.slot) + " " +
            std::string(CompareOpWords(condition.compare)) + " " +
            (condition.value.empty() ? "?" : condition.value);
        break;
    case ConditionKind::MaterialChoice: {
        const MaterialPropertyInfo* info = MaterialPropertyAt(condition.materialProperty);
        sentence += MaterialLabel(condition.materialProperty) + " of " +
            ObjectName(scene, condition.objectId) + SlotText(condition.slot) + " is " +
            (info == nullptr ? std::to_string(condition.mode)
                             : ChoiceNameFromMode(*info, condition.mode));
        break;
    }
    case ConditionKind::MaterialTexture:
        sentence += MaterialLabel(condition.materialProperty) + " of " +
            ObjectName(scene, condition.objectId) + SlotText(condition.slot);
        if (condition.mode == 1)
            sentence += condition.text.empty() ? " has no texture"
                                               : " is \"" + condition.text + "\"";
        else
            sentence += " has a texture";
        break;
    case ConditionKind::MaterialTweening:
        sentence += (condition.materialProperty == 0
                         ? std::string("Any material property")
                         : MaterialLabel(condition.materialProperty)) +
            " of " + ObjectName(scene, condition.objectId) + SlotText(condition.slot) +
            " is tweening";
        break;
    case ConditionKind::ObjectOpacityFading:
        sentence += "Opacity of " + ObjectName(scene, condition.objectId) + " is fading";
        break;
    case ConditionKind::AnyMouseButtonPressed:
        sentence += "Any mouse button is pressed";
        break;
    case ConditionKind::AnyMouseButtonReleased:
        sentence += "Any mouse button was released";
        break;
    case ConditionKind::MouseButtonJustPressed:
        sentence += std::string(ToString(condition.button)) +
            " mouse button was just pressed";
        break;
    case ConditionKind::MouseButtonPressed:
        sentence += std::string(ToString(condition.button)) + " mouse button is pressed";
        break;
    case ConditionKind::MouseButtonReleased:
        sentence += std::string(ToString(condition.button)) +
            " mouse button was released";
        break;
    case ConditionKind::MouseWheel:
        sentence += condition.mode == 0 ? "Mouse wheel scrolled up"
                                        : "Mouse wheel scrolled down";
        break;
    case ConditionKind::MouseMoved: sentence += "Mouse moved"; break;
    case ConditionKind::MouseInViewport: sentence += "Mouse is in the viewport"; break;
    case ConditionKind::MouseOnGround: sentence += "Mouse is over the ground plane"; break;
    case ConditionKind::MouseOverObject:
        sentence += "Mouse is over " + ObjectName(scene, condition.objectId) +
            (condition.mode == 0 ? " (topmost)" : " (ignoring occlusion)");
        break;
    case ConditionKind::MouseOverStarted:
        sentence += "Mouse started hovering " + ObjectName(scene, condition.objectId);
        break;
    case ConditionKind::MouseOverEnded:
        sentence += "Mouse stopped hovering " + ObjectName(scene, condition.objectId);
        break;
    case ConditionKind::ObjectClicked:
        sentence += ObjectName(scene, condition.objectId) + " was clicked with the " +
            std::string(ToString(condition.button)) + " mouse button";
        break;
    case ConditionKind::ObjectDragging:
        sentence += ObjectName(scene, condition.objectId) + " is dragged with the " +
            std::string(ToString(condition.button)) + " mouse button";
        break;
    case ConditionKind::CursorLocked: sentence += "The mouse cursor is locked"; break;
    case ConditionKind::LightEnabled:
        sentence += ObjectName(scene, condition.objectId) + " light is on";
        break;
    case ConditionKind::LightShadowsEnabled:
        sentence += ObjectName(scene, condition.objectId) + " light casts shadows";
        break;
    case ConditionKind::LightShadowQuality:
        sentence += "Shadow quality of " + ObjectName(scene, condition.objectId) + " is " +
            std::string(ShadowQualityName(static_cast<ShadowQuality>(condition.mode)));
        break;
    case ConditionKind::And: sentence += "All of the following conditions"; break;
    case ConditionKind::Or: sentence += "Any of the following conditions"; break;
    case ConditionKind::Not: sentence += "Not all of the following conditions"; break;
    case ConditionKind::TriggerOnceWhileTrue:
        sentence += "Trigger once while true";
        break;
    case ConditionKind::CompareNumbers:
        sentence += "Compare " + (condition.value.empty() ? std::string("?") : condition.value) +
            " " + std::string(CompareOpWords(condition.compare)) + " " +
            (condition.secondValue.empty() ? std::string("?") : condition.secondValue);
        break;
    case ConditionKind::CompareStrings:
        sentence += "Compare strings " +
            (condition.value.empty() ? std::string("?") : condition.value) + " " +
            std::string(CompareOpWords(condition.compare)) + " " +
            (condition.secondValue.empty() ? std::string("?") : condition.secondValue);
        break;
    case ConditionKind::AtBeginningOfScene:
        sentence += "It is the beginning of the scene";
        break;
    case ConditionKind::SceneExists:
        sentence += "Scene " +
            (condition.value.empty() ? std::string("?") : condition.value) + " exists";
        break;
    case ConditionKind::GameJustResumed:
        sentence += "The game has just resumed";
        break;
    case ConditionKind::SceneJustResumed:
        sentence += "The scene has just resumed";
        break;
    case ConditionKind::ScenePreloaded:
        sentence += "Scene " +
            (condition.value.empty() ? std::string("?") : condition.value) + " is preloaded";
        break;
    case ConditionKind::ObjectPreloaded:
        sentence += ObjectName(scene, condition.objectId) + " is preloaded";
        break;
    case ConditionKind::SceneLoadingProgress:
        sentence += "Loading progress of scene " +
            (condition.value.empty() ? std::string("?") : condition.value) + " " +
            std::string(CompareOpWords(condition.compare)) + " " +
            (condition.secondValue.empty() ? std::string("?") : condition.secondValue);
        break;
    default: sentence += "Unknown condition"; break;
    }
    return sentence;
}

std::string DescribeAction(const Scene& scene, const Action& action)
{
    const std::string name = ObjectName(scene, action.objectId);
    switch (action.kind) {
    case ActionKind::ObjectNumber: {
        const std::string property = std::string(ObjectPropertyLabel(action.property)) + " of " + name;
        switch (action.modify) {
        case ModifyOp::Set: return "Set " + property + " to " + Argument(action, 0);
        case ModifyOp::Add: return "Add " + Argument(action, 0) + " to " + property;
        case ModifyOp::Subtract: return "Subtract " + Argument(action, 0) + " from " + property;
        case ModifyOp::Multiply: return "Multiply " + property + " by " + Argument(action, 0);
        case ModifyOp::Divide: return "Divide " + property + " by " + Argument(action, 0);
        default: return property;
        }
    }
    case ActionKind::SetPosition:
        return "Set position of " + name + " to " + VectorText(action, 0);
    case ActionKind::SetCenterPosition:
        return "Set center position of " + name + " to " + VectorText(action, 0);
    case ActionKind::SetSize:
        return "Set size of " + name + " to " + VectorText(action, 0);
    case ActionKind::SetScale:
        return "Set scale of " + name + " to " + VectorText(action, 0);
    case ActionKind::PutAroundObject:
        return "Put " + name + " around " + ObjectName(scene, action.otherObjectId) +
            " (distance " + Argument(action, 0) + ", azimuth " + Argument(action, 1) +
            ", elevation " + Argument(action, 2) + ")";
    case ActionKind::PutAroundPosition:
        return "Put " + name + " around position " + VectorText(action, 0) + " (distance " +
            Argument(action, 3) + ", azimuth " + Argument(action, 4) + ", elevation " +
            Argument(action, 5) + ")";
    case ActionKind::SeparateObjects:
        return "Separate " + name + " from " + ObjectName(scene, action.otherObjectId);
    case ActionKind::MoveLocal:
        return "Move " + name + " along local " + std::string(LocalAxisName(action.localAxis)) +
            " by " + Argument(action, 0);
    case ActionKind::SetRotation:
        return "Set rotation of " + name + " to " + VectorText(action, 0) +
            " (pitch, yaw, roll)";
    case ActionKind::RotateLocal:
        return "Rotate " + name + " around its local " +
            std::string(LocalAxisName(action.localAxis)) + " by " + Argument(action, 0);
    case ActionKind::RotateWorld:
        return "Rotate " + name + " around world " +
            std::string(LocalAxisName(action.localAxis)) + " by " + Argument(action, 0);
    case ActionKind::MatchRotation:
        return "Match rotation of " + name + " to " + ObjectName(scene, action.otherObjectId);
    case ActionKind::LookAtObject:
        return "Make " + name + " look at " + ObjectName(scene, action.otherObjectId);
    case ActionKind::LookAtPosition:
        return "Make " + name + " look at position " + VectorText(action, 0);
    case ActionKind::RotateTowardAngle:
        return "Rotate " + name + " on " + std::string(RotationAxisName(action.localAxis)) +
            " toward " + Argument(action, 0) + " by at most " + Argument(action, 1);
    case ActionKind::SetMaterialNumber: {
        const std::string property =
            MaterialLabel(action.materialProperty) + " of " + name + SlotText(action.slot);
        switch (action.modify) {
        case ModifyOp::Set: return "Set " + property + " to " + Argument(action, 0);
        case ModifyOp::Add: return "Add " + Argument(action, 0) + " to " + property;
        case ModifyOp::Subtract: return "Subtract " + Argument(action, 0) + " from " + property;
        case ModifyOp::Multiply: return "Multiply " + property + " by " + Argument(action, 0);
        case ModifyOp::Divide: return "Divide " + property + " by " + Argument(action, 0);
        default: return property;
        }
    }
    case ActionKind::SetMaterialColor:
        return "Set " + MaterialLabel(action.materialProperty) + " of " + name +
            SlotText(action.slot) + " to " + VectorText(action, 0);
    case ActionKind::SetMaterialChoice: {
        const MaterialPropertyInfo* info = MaterialPropertyAt(action.materialProperty);
        return "Set " + MaterialLabel(action.materialProperty) + " of " + name +
            SlotText(action.slot) + " to " +
            (info == nullptr ? std::to_string(action.mode)
                             : ChoiceNameFromMode(*info, action.mode));
    }
    case ActionKind::SetMaterialTexture:
        return action.text.empty()
            ? "Clear " + MaterialLabel(action.materialProperty) + " of " + name +
                SlotText(action.slot)
            : "Set " + MaterialLabel(action.materialProperty) + " of " + name +
                SlotText(action.slot) + " to \"" + action.text + "\"";
    case ActionKind::TweenMaterialNumber:
        return "Tween " + MaterialLabel(action.materialProperty) + " of " + name +
            SlotText(action.slot) + " to " + Argument(action, 0) + " over " +
            Argument(action, 1) + " seconds" + EasingSuffix(action.mode);
    case ActionKind::TweenMaterialColor:
        return "Tween " + MaterialLabel(action.materialProperty) + " of " + name +
            SlotText(action.slot) + " to " + VectorText(action, 0) + " over " +
            Argument(action, 3) + " seconds" + EasingSuffix(action.mode);
    case ActionKind::ResetMaterialProperty:
        return action.materialProperty == 0
            ? "Reset all material properties of " + name
            : "Reset " + MaterialLabel(action.materialProperty) + " of " + name +
                SlotText(action.slot);
    case ActionKind::FadeOpacity:
        return "Fade opacity of " + name + " to " + Argument(action, 0) + " over " +
            Argument(action, 1) + " seconds" + EasingSuffix(action.mode);
    case ActionKind::SetCursorMode:
        return "Set mouse cursor to " + std::string(ToString(static_cast<CursorMode>(action.mode)));
    case ActionKind::SetLightColor:
        return "Set the light color of " + name + " to (" + Argument(action, 0) + ", " +
            Argument(action, 1) + ", " + Argument(action, 2) + ")";
    case ActionKind::SetLightEnabled:
        return action.mode == 2 ? "Toggle " + name + " light"
            : action.mode == 1 ? "Turn on " + name + " light"
                               : "Turn off " + name + " light";
    case ActionKind::SetLightShadowsEnabled:
        return action.mode == 2 ? "Toggle shadows of " + name
            : action.mode == 1 ? "Turn on shadows of " + name
                               : "Turn off shadows of " + name;
    case ActionKind::SetLightShadowQuality:
        return "Set the shadow quality of " + name + " to " +
            std::string(ShadowQualityName(static_cast<ShadowQuality>(action.mode)));
    case ActionKind::CreateObject:
        return "Create an instance of " + name + " at (" + Argument(action, 0) + ", " +
            Argument(action, 1) + ", " + Argument(action, 2) + ")";
    case ActionKind::DeleteObject:
        return action.mode == 1 ? "Delete every instance of " + name
                                : "Delete " + name;
    case ActionKind::ChangeScene:
        return "Change the scene to " +
            (action.text.empty() ? std::string("?") : action.text) +
            (action.mode == 1 ? " (stop other paused scenes)" : std::string());
    case ActionKind::PauseSceneAndStart:
        return "Pause this scene and start " +
            (action.text.empty() ? std::string("?") : action.text);
    case ActionKind::ReturnToPreviousScene:
        return "Return to the previous scene";
    case ActionKind::PreloadScene:
        return "Preload the assets of scene " +
            (action.text.empty() ? std::string("?") : action.text);
    case ActionKind::PreloadObject:
        return "Preload the assets of " + name;
    default: return "Unknown action";
    }
}

bool IsMaterialConditionKind(const ConditionKind kind)
{
    switch (kind) {
    case ConditionKind::MaterialNumber:
    case ConditionKind::MaterialColor:
    case ConditionKind::MaterialChoice:
    case ConditionKind::MaterialTexture:
    case ConditionKind::MaterialTweening:
    case ConditionKind::ObjectOpacityFading: return true;
    default: return false;
    }
}

bool IsMaterialActionKind(const ActionKind kind)
{
    switch (kind) {
    case ActionKind::SetMaterialNumber:
    case ActionKind::SetMaterialColor:
    case ActionKind::SetMaterialChoice:
    case ActionKind::SetMaterialTexture:
    case ActionKind::TweenMaterialNumber:
    case ActionKind::TweenMaterialColor:
    case ActionKind::ResetMaterialProperty:
    case ActionKind::FadeOpacity: return true;
    default: return false;
    }
}

} // namespace eg
