#pragma once

#include <eg/engine/KeyCode.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace eg {

// Event sheets are per-scene visual logic: a list of events, each with
// conditions (ANDed together) and actions that run in order when every
// condition passes. Values are plain expression source text; the catalog
// owns the stable names used by the file format and the UI.

enum class CompareOp : std::uint8_t {
    Equal,
    Less,
    Greater,
    LessEqual,
    GreaterEqual,
    NotEqual,
    Count,
};

enum class ModifyOp : std::uint8_t {
    Set,
    Add,
    Subtract,
    Multiply,
    Divide,
    Count,
};

// Numeric values an object exposes (world units, Y up).
enum class ObjectProperty : std::uint8_t {
    PositionX,
    PositionY,
    PositionZ,
    CenterX,
    CenterY,
    CenterZ,
    BoundsLeft,
    BoundsRight,
    BoundsBottom,
    BoundsTop,
    BoundsBack,
    BoundsFront,
    BoundsCenterX,
    BoundsCenterY,
    BoundsCenterZ,
    Width,
    Height,
    Depth,
    Scale,
    ScaleX,
    ScaleY,
    ScaleZ,
    RotationX, // Euler pitch, degrees, wrapped to [-180, 180)
    RotationY, // Euler yaw
    RotationZ, // Euler roll
    Opacity,      // effective opacity, 0..1 (read only)
    AlphaCutoff,  // material alpha cutoff, 0..1 (read only)
    Transmission, // material transmission, 0..1 (read only)
    // Directional light numbers: intensity 0..16, color channels and shadow
    // strength 0..1, shadow bias 0..0.1. They read and write the light, never
    // the object bounds.
    LightIntensity,
    LightColorR,
    LightColorG,
    LightColorB,
    LightShadowStrength,
    LightShadowBias,
    Count,
};

enum class ConditionKind : std::uint8_t {
    AnyKeyPressed,
    AnyKeyReleased,
    KeyJustPressed,
    KeyPressed,
    KeyReleased,
    ObjectNumber,
    ObjectDistance,
    ObjectAngle,
    ObjectFacingObject,
    ObjectAngleBetween,
    ObjectCollision,
    ObjectCollisionStarted,
    ObjectCollisionEnded,
    ObjectInside,
    ObjectSurfaceType,
    ObjectTransparencyState,
    MaterialNumber,
    MaterialColor,
    MaterialChoice,
    MaterialTexture,
    MaterialTweening,
    ObjectOpacityFading,
    // Mouse (the button conditions use Condition::button).
    AnyMouseButtonPressed,
    AnyMouseButtonReleased,
    MouseButtonJustPressed,
    MouseButtonPressed,
    MouseButtonReleased,
    MouseWheel,    // mode: 0 = up, 1 = down
    MouseMoved,
    MouseInViewport,
    MouseOnGround, // the ray hits the ground plane (so ground values are real)
    MouseOverObject, // mode: 0 = TopMost, 1 = IgnoreOcclusion
    MouseOverStarted,
    MouseOverEnded,
    ObjectClicked,  // button pressed while hovering the object
    ObjectDragging, // the press started on the object and the button is held
    CursorLocked,   // the game has the cursor locked (MouseSnapshot::locked)
    // Directional light state (the object must be a light).
    LightEnabled,
    LightShadowsEnabled,
    LightShadowQuality, // mode: ShadowQuality value
    // Others: condition containers. They group the following deeper rows
    // (Condition::depth) and are the only kinds that may have children.
    And, // every child true
    Or,  // any child true
    Not, // not every child true (invalid children stay invalid)
    // Others: events and control flow.
    TriggerOnceWhileTrue, // reached this tick, not reached on the previous one
    CompareNumbers,       // value (left) vs secondValue (right)
    CompareStrings,       // value vs secondValue, string expressions, = and != only
    // Others: scene (the ones that need no scene stack or preloader yet).
    AtBeginningOfScene, // true on the first tick of this scene instance only
    SceneExists,        // value (string expression) names a project scene
    GameJustResumed,    // true for one tick after EventRuntime::NotifyResumed
    SceneJustResumed,   // true for one tick after this scene became active again
    // Others: preloading (the scene stack's AssetPreloader).
    ScenePreloaded,        // value (string expression) names the scene
    ObjectPreloaded,       // the object's file assets are all ready
    SceneLoadingProgress,  // value: scene name expression, secondValue: progress
    Count,
};

enum class ActionKind : std::uint8_t {
    ObjectNumber,
    SetPosition,
    SetCenterPosition,
    SetSize,
    SetScale,
    PutAroundObject,
    PutAroundPosition,
    SeparateObjects,
    MoveLocal,
    SetRotation,
    RotateLocal,
    RotateWorld,
    MatchRotation,
    LookAtObject,
    LookAtPosition,
    RotateTowardAngle,
    SetMaterialNumber,
    SetMaterialColor,
    SetMaterialChoice,
    SetMaterialTexture,
    TweenMaterialNumber,
    TweenMaterialColor,
    ResetMaterialProperty,
    FadeOpacity,
    SetCursorMode, // mode = CursorMode (global action, no object)
    // Directional light state (the object must be a light).
    SetLightColor,          // args: R, G, B
    SetLightEnabled,        // mode: 0 off, 1 on, 2 toggle
    SetLightShadowsEnabled, // mode: 0 off, 1 on, 2 toggle
    SetLightShadowQuality,  // mode: ShadowQuality value
    // Others: runtime instances.
    CreateObject, // objectId = source, args: X, Y, Z
    DeleteObject, // objectId = target, mode: 0 this object, 1 all instances of it
    // Scene stack (global actions, no object). The scene name for the first
    // two is a string expression in Action::text; the switch itself is
    // applied by the scene stack after the current tick ends.
    ChangeScene,            // replace the current scene with the named one
    PauseSceneAndStart,     // keep the current scene paused under the named one
    ReturnToPreviousScene,  // pop back to the scene below (no-op at the bottom)
    // Others: preloading.
    PreloadScene,  // text (string expression) names the scene to read assets for
    PreloadObject, // objectId = the object whose assets to read
    Count,
};

struct Condition {
    std::uint64_t id = 0; // unique inside the sheet, never reused
    ConditionKind kind = ConditionKind::AnyKeyPressed;
    bool negate = false; // "NOT" modifier (never on containers)
    // Nesting level inside one event's conditions: 0 = top level. The
    // children of a container are the following rows with a greater depth,
    // until one with depth <= its own appears (its subtree range).
    std::uint8_t depth = 0;
    std::uint64_t objectId = 0; // 0 = none
    std::uint64_t otherObjectId = 0;
    ObjectProperty property = ObjectProperty::PositionX;
    KeyCode key = KeyCode::None;
    MouseButton button = MouseButton::None; // mouse button conditions
    CompareOp compare = CompareOp::Equal;
    std::uint8_t axis = 0; // 0 = X, 1 = Y, 2 = Z for the angle conditions
    std::uint8_t mode = 0; // shape / surface type / transparency state, per kind
    // Material rows: materialProperty is a 1-based index into the material
    // registry (0 = none, so a default row is independent of table order),
    // slot 0 = all slots, text = texture path or material text.
    std::uint16_t materialProperty = 0;
    std::uint8_t slot = 0;
    std::string text;
    std::string value; // expression source (left side for CompareNumbers)
    std::string secondValue; // right side for CompareNumbers
    bool operator==(const Condition&) const = default;
};

struct Action {
    std::uint64_t id = 0;
    ActionKind kind = ActionKind::ObjectNumber;
    std::uint64_t objectId = 0;
    std::uint64_t otherObjectId = 0;
    ObjectProperty property = ObjectProperty::PositionX;
    ModifyOp modify = ModifyOp::Set;
    std::uint8_t localAxis = 0;
    std::uint8_t mode = 0; // material choice value / tween easing
    std::uint16_t materialProperty = 0; // 1-based registry index, 0 = none / any
    std::uint8_t slot = 0; // 0 = all slots, 1..N = slot N-1
    std::string text; // texture path or material text
    std::vector<std::string> args; // expression sources, count fixed per kind
    bool operator==(const Action&) const = default;
};

struct Event {
    std::uint64_t id = 0;
    bool enabled = true;
    // Nesting level in the flat pre-order event list: 0 = top level. The
    // children of an event are the following events with a greater depth,
    // until one with depth <= its own appears (its subtree range).
    std::uint8_t depth = 0;
    std::vector<Condition> conditions; // AND; empty = always
    std::vector<Action> actions; // run in order
    bool operator==(const Event&) const = default;
};

// Owned by Scene. Ids come from one shared monotonic counter and are never
// reused, so events keep referring to objects (and rows keep their identity)
// across edits, undo and reloads. Events are stored flat in pre-order with a
// depth per event, so a subtree is one contiguous range.
struct EventSheet {
    static constexpr std::size_t MaxEvents = 10000;
    // Deepest nesting level an event can have (0 = top level).
    static constexpr std::uint8_t MaxEventDepth = 8;
    // Deepest nesting level a condition can have inside one event (0 = top
    // level). Only the And/Or/Not containers may have children.
    static constexpr std::uint8_t MaxConditionDepth = 8;
    static constexpr std::size_t MaxConditionsPerEvent = 256;
    static constexpr std::size_t MaxActionsPerEvent = 256;
    static constexpr std::size_t MaxExpressionLength = 2048;
    static constexpr std::size_t MaxArgsPerAction = 8;
    // Texture paths and other material text (matches the registry's path limit).
    static constexpr std::size_t MaxMaterialTextLength = 1024;
    // Hard limits for the material runtime tables (validated, not a slowdown).
    static constexpr std::size_t MaxTweenTargets = 2048;
    static constexpr std::size_t MaxResetSnapshots = 2048;
    // Returned by the hierarchy queries when there is no such event/index.
    static constexpr std::size_t npos = static_cast<std::size_t>(-1);

    std::vector<Event> events;
    std::uint64_t nextId = 1;

    bool operator==(const EventSheet&) const = default;

    std::uint64_t AllocateId() { return nextId++; }

    Event* FindEvent(std::uint64_t id);
    const Event* FindEvent(std::uint64_t id) const;

    // Hierarchy queries on the flat pre-order list. The subtree of event
    // `index` is [index, SubtreeEnd(index)): itself and all of its
    // descendants, contiguous.
    std::size_t IndexOf(std::uint64_t eventId) const; // npos when missing
    std::size_t SubtreeEnd(std::size_t index) const; // events.size() when invalid
    std::size_t ParentIndex(std::size_t index) const; // npos for top level
    std::size_t ChildCount(std::size_t index) const; // direct children
    std::size_t SubtreeSize(std::uint64_t eventId) const; // 0 when missing

    // Each add returns nullptr when the hard limit is reached or the parent
    // row does not exist. Removes and moves return false in the same cases.
    Event* AddEvent();
    // Inserts a sibling right after the whole subtree of eventId.
    Event* InsertEventAfter(std::uint64_t eventId);
    // Inserts a new last child of parentId (fails at MaxEventDepth).
    Event* AddChildEvent(std::uint64_t parentId);
    // Removes the event and its whole subtree.
    bool RemoveEvent(std::uint64_t id);
    // Moves the event among its siblings (delta < 0 moves up), carrying its
    // subtree.
    bool MoveEvent(std::uint64_t id, int delta);
    // Duplicates the whole subtree (fresh ids) right after the original.
    Event* DuplicateEvent(std::uint64_t id);
    // Indent: the event becomes the last child of the previous sibling.
    bool Indent(std::uint64_t id);
    // Outdent: only the last child of its parent; it becomes a sibling of
    // the parent. Anything else must be moved with MoveSubtree (drag).
    bool Outdent(std::uint64_t id);
    // The drag/drop primitive: moves the subtree of id so its root starts at
    // insertIndex with depth newDepth (the target index is in the list
    // without the moved range... it is a raw pre-move index outside the
    // moved range). Depths inside the subtree shift together. Returns the
    // new index of the root, or npos when the move is illegal; nothing
    // changes on failure.
    std::size_t MoveSubtree(std::uint64_t id, std::size_t insertIndex,
                            std::uint8_t newDepth);
    // A deep copy of the subtree with depths relative to the root (root
    // depth 0) and unchanged ids; InsertSubtree assigns fresh ids.
    std::vector<Event> CopySubtree(std::uint64_t id) const;
    // Inserts a relative-depth subtree before insertIndex, rebased to depth,
    // with fresh ids for events and rows. Returns the new root or nullptr.
    Event* InsertSubtree(std::size_t insertIndex, std::uint8_t depth,
                         std::vector<Event> subtree);

    Condition* AddCondition(std::uint64_t eventId);
    // Inserts a new last child of a container condition (fails when the
    // parent is not an And/Or/Not container or the depth limit is reached).
    Condition* AddChildCondition(std::uint64_t eventId, std::uint64_t parentConditionId);
    // The subtree of condition `index` is [index, ConditionSubtreeEnd):
    // the row itself and all of its descendant rows, contiguous.
    static std::size_t ConditionSubtreeEnd(const std::vector<Condition>& conditions,
                                           std::size_t index);
    // Removes the condition and its whole subtree.
    bool RemoveCondition(std::uint64_t eventId, std::uint64_t conditionId);
    // Moves the condition (with its subtree) among its siblings.
    bool MoveCondition(std::uint64_t eventId, std::uint64_t conditionId, int delta);
    // Duplicates the condition and its whole subtree (fresh ids) right
    // after the original block.
    Condition* DuplicateCondition(std::uint64_t eventId, std::uint64_t conditionId);

    Action* AddAction(std::uint64_t eventId);
    bool RemoveAction(std::uint64_t eventId, std::uint64_t actionId);
    bool MoveAction(std::uint64_t eventId, std::uint64_t actionId, int delta);
    Action* DuplicateAction(std::uint64_t eventId, std::uint64_t actionId);
};

// True for the And/Or/Not condition containers: the only kinds that may
// have child rows (rows after them with a greater Condition::depth).
bool IsConditionContainer(ConditionKind kind);

// Checks the hard limits, enum ranges, id uniqueness and that nextId is ahead
// of every stored id. The editor and the scene loader both call it; an empty
// sheet is valid.
bool ValidateEventSheet(const EventSheet& sheet, std::string* error = nullptr);

} // namespace eg
