#pragma once

#include <eg/engine/AssetPreloader.hpp>
#include <eg/engine/EventSheet.hpp>
#include <eg/engine/CollisionMesh.hpp>
#include <eg/engine/Expression.hpp>
#include <eg/engine/KeyCode.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/ObjectMetrics.hpp>
#include <eg/engine/Scene.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <utility>
#include <vector>

namespace eg {

// The event runtime compiles a sheet into flat arrays once (at Play start or
// when the scene structure changes) and then executes it per fixed tick with
// no allocation, no string work and no searches.

enum class EventLogKind : std::uint8_t {
    DivideByZero,
    NonFiniteResult,
    UnsupportedWrite,
    InvalidCondition,
    InvalidWrite,
    OutOfRange,
    DroppedRow,
};

struct EventLogEntry {
    EventLogKind kind = EventLogKind::NonFiniteResult;
    std::uint64_t rowId = 0; // source condition/action id, unique in the sheet
};

using EventLogSink = void (*)(void* context, const EventLogEntry& entry);

// Live instances the create action can make in one Play session. Deleting
// frees a place.
inline constexpr std::size_t kMaxRuntimeInstances = 1000;

enum class ConditionOp : std::uint8_t {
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
    AnyMouseButtonPressed,
    AnyMouseButtonReleased,
    MouseButtonJustPressed,
    MouseButtonPressed,
    MouseButtonReleased,
    MouseWheel,
    MouseMoved,
    MouseInViewport,
    MouseOnGround,
    MouseOverObject, // mode: 0 TopMost, 1 IgnoreOcclusion
    MouseOverStarted,
    MouseOverEnded,
    ObjectClicked,  // button pressed while hovering the object
    ObjectDragging, // the press started on the object and the button is held
    CursorLocked,
    LightEnabled,
    LightShadowsEnabled,
    LightShadowQuality,
    And, // container: every child true
    Or,  // container: any child true
    Not, // container: not every child true
    TriggerOnce,       // reached this tick, not on the previous one
    CompareTwoNumbers, // value vs second value
    CompareTwoStrings, // string expressions, = and != only
    AtBeginningOfScene,
    SceneExists,
    GameJustResumed,
    SceneJustResumed, // this scene became active again through Pop
    ScenePreloaded,       // every asset of the named scene is ready
    ObjectPreloaded,      // every file asset of the object is ready
    SceneLoadingProgress, // ready/total of the named scene vs second value
    AlwaysFalse, // missing object reference: invalid, even when negated
    Count,
};

enum class ActionOp : std::uint8_t {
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
    ResetMaterialProperty,
    TweenMaterialNumber,
    TweenMaterialColor,
    SetCursorMode,
    SetLightColor,
    SetLightEnabled,
    SetLightShadowsEnabled,
    SetLightShadowQuality,
    CreateObject,
    DeleteObject,
    ChangeScene,           // replace this scene (applied by the scene stack)
    PauseSceneAndStart,    // push the named scene over this one
    ReturnToPreviousScene, // pop back to the scene below
    PreloadScene,          // start reading the named scene's assets
    PreloadObject,         // start reading the object's assets
    Count,
};

// One expression slot: either a folded constant or a slice of the shared
// bytecode array.
struct CompiledValue {
    std::uint32_t bytecodeOffset = 0;
    std::uint16_t bytecodeLength = 0;
    bool isConstant = false;
    float constant = 0.0F;
};

struct CompiledCondition {
    std::uint32_t object = kNoObjectIndex;
    std::uint32_t otherObject = kNoObjectIndex;
    std::uint32_t value = 0; // index into CompiledSheet::values
    std::uint32_t secondValue = 0; // right side of CompareTwoNumbers
    std::uint64_t rowId = 0;
    std::uint32_t edge = 0xffffffffU; // index into the runtime's edge state
    // Index into CompiledSheet::conditions just past this row's subtree
    // (its own index + 1 for a leaf). Containers jump there to skip the
    // children a short-circuit already decided.
    std::uint32_t subtreeEnd = 0;
    float constant = 0.0F;
    ConditionOp opcode = ConditionOp::AnyKeyPressed;
    bool negate = false;
    bool constantValue = false;
    bool secondConstantValue = false;
    float secondConstant = 0.0F;
    ObjectProperty property = ObjectProperty::PositionX;
    CompareOp compare = CompareOp::Equal;
    KeyCode key = KeyCode::None;
    MouseButton button = MouseButton::None;
    std::uint8_t axis = 0; // 0 = X, 1 = Y, 2 = Z
    std::uint8_t mode = 0; // shape / surface type / transparency state
    // Material rows: resolved registry entry and slot; the texture hashes are
    // compared instead of the path strings.
    std::uint16_t materialProperty = 0; // 1-based registry index
    std::uint8_t slot = 0; // 0 = all slots
    std::uint64_t textHash = 0; // hash of Condition::text ("is exactly")
    // Mouse hover rows: index into the per-frame hover results (sized at
    // Compile), 0xffffffff when the row does not use one.
    std::uint32_t hoverSlot = 0xffffffffU;
    // Trigger-once rows: index into the runtime's reached-tick table,
    // remapped by row id at every Compile so a recompile keeps the history.
    std::uint32_t triggerSlot = 0xffffffffU;
    // String rows: indices into CompiledSheet::stringValues.
    std::uint32_t stringValue = 0;
    std::uint32_t secondStringValue = 0;
};

struct CompiledAction {
    std::uint32_t object = kNoObjectIndex;
    std::uint32_t otherObject = kNoObjectIndex;
    std::uint32_t args = 0; // first index into CompiledSheet::values
    std::uint64_t rowId = 0;
    std::uint8_t argCount = 0;
    ActionOp opcode = ActionOp::ObjectNumber;
    ObjectProperty property = ObjectProperty::PositionX;
    ModifyOp modify = ModifyOp::Set;
    std::uint8_t localAxis = 0;
    // Material rows: resolved registry entry, slot and mode; reset actions own
    // a range of snapshots taken at Compile.
    std::uint16_t materialProperty = 0; // 1-based registry index
    std::uint8_t slot = 0; // 0 = all slots
    std::uint8_t mode = 0; // choice value / tween easing
    std::uint32_t resetBegin = 0;
    std::uint32_t resetCount = 0;
    // Texture actions: the validated path and its hash (assigned at Tick).
    std::string text;
    std::uint64_t textHash = 0;
    // Scene switch actions: index into CompiledSheet::stringValues holding
    // the scene name expression.
    std::uint32_t stringValue = 0;
};

struct CompiledEvent {
    // Fields ordered so the struct stays 24 bytes with the subtree end.
    std::uint32_t conditionBegin = 0;
    std::uint32_t actionBegin = 0;
    // Index of the first compiled event after this event's subtree (always
    // > this event's index, and events.size() for the last event).
    std::uint32_t subtreeEnd = 0;
    std::uint16_t conditionCount = 0;
    std::uint16_t actionCount = 0;
    std::uint64_t sourceId = 0; // Event::id, for debug highlighting
};

// What the compiled sheet needs from the mouse, computed once at Compile so a
// keyboard-only sheet costs nothing (no sampling, no ray, no picking).
struct MouseUsage {
    bool buttons = false;    // button conditions
    bool motion = false;     // moved / wheel / in viewport / mouse values
    bool objectPick = false; // hover / click / drag on objects
    bool ground = false;     // ground position values
    bool drag = false;       // drag capture needs the topmost object
    bool topMost = false;    // a TopMost hover row needs the nearest object
    bool cursorLock = false; // a cursor mode action or locked condition
    bool any() const
    {
        return buttons || motion || objectPick || ground || cursorLock;
    }
};

struct CompiledSheet {
    // One term of a string expression: a literal slice owned by the sheet,
    // the current scene name, or a numeric value index.
    struct StringTerm {
        enum class Kind : std::uint8_t { Literal, SceneName, Number, SceneNameAt };
        Kind kind = Kind::Literal;
        std::string literal;
        std::uint32_t value = 0;
    };
    // One string expression: either a folded constant or a term range.
    struct StringValue {
        std::uint32_t termsBegin = 0;
        std::uint16_t termCount = 0;
        bool isConstant = false;
        std::string constant;
    };
    std::vector<CompiledEvent> events;
    std::vector<CompiledCondition> conditions;
    std::vector<CompiledAction> actions;
    std::vector<CompiledValue> values;
    std::vector<ExprOp> bytecode;
    std::vector<StringValue> stringValues;
    std::vector<StringTerm> stringTerms;
    // Resolved names behind the dynamic PushScene queries (loading progress
    // and preloaded), deduplicated at Compile; op.object indexes this table.
    std::vector<std::string> sceneQueryNames;
    std::uint64_t sceneRevision = 0;
    MouseUsage mouse;
    bool empty() const { return events.empty(); }
    bool usesMouse() const { return mouse.any(); }
};

// Supplies the shared collision mesh for an object (models from the editor
// cache, primitives generated once). Null find = no mesh data.
struct MeshProvider {
    void* context = nullptr;
    const CollisionMesh* (*find)(void* context, const SceneObject& object) = nullptr;
};

// Supplies a fresh copy of a named scene for the scene stack (the editor
// loads it from the project). Returning false means the scene does not
// exist (or cannot be loaded): the switch silently does nothing.
struct SceneProvider {
    void* context = nullptr;
    bool (*load)(void* context, const std::string& name, Scene& outScene) = nullptr;
};

// What a scene switch action asked for during a tick. The event runtime
// only records the request; the scene stack applies it after the tick ends,
// so a switch never interrupts the sheet that asked for it.
enum class SceneSwitchKind : std::uint8_t { None, Change, PauseAndStart, Return };

struct SceneSwitchRequest {
    SceneSwitchKind kind = SceneSwitchKind::None;
    std::string name; // evaluated scene name (empty for Return)
    // Change only: also stop every paused scene below before pushing.
    bool stopOthers = false;
};

// Plain counters for the editor's debug display. They only ever increment,
// so the cost is a few adds in the collision path.
struct EventRuntimeStats {
    std::uint64_t aabbTests = 0;
    std::uint64_t obbTests = 0;
    std::uint64_t meshPairTests = 0;
    std::uint64_t triangleTests = 0;
    std::uint64_t cacheHits = 0;
    std::uint64_t budgetSkips = 0;
    // Material activity counters (plain increments, no timing).
    std::uint64_t materialWrites = 0;
    std::uint64_t clampedWrites = 0;
    std::uint64_t skippedWrites = 0;
    std::uint64_t resets = 0;
    std::uint64_t tweenUpdates = 0;
    std::uint64_t textureSwaps = 0;
    // Mouse picking (plain increments, no timing).
    std::uint64_t mousePickTests = 0;
    std::uint64_t mousePickBroadReject = 0;
    std::uint64_t mousePickFrames = 0;
};

// One slot of the flat pair cache (open addressing, sized at Compile).
struct CollisionCacheEntry {
    std::uint32_t first = kNoObjectIndex;
    std::uint32_t second = kNoObjectIndex;
    std::uint32_t stampFirst = 0;
    std::uint32_t stampSecond = 0;
    std::uint8_t mode = 0;
    std::uint8_t result = 0;
};

// Edge-condition state, rolled once at the start of every tick so it stays
// correct even when an earlier condition short-circuits the event.
struct CollisionEdgeState {
    std::uint32_t condition = 0; // index into CompiledSheet::conditions
    std::uint8_t previous = 0;
    std::uint8_t current = 0;
    std::uint8_t invalid = 0;
    bool evaluated = false;
};

struct EventRuntimeSettings {
    BoundsProvider bounds;
    MeshProvider mesh;
    SceneProvider sceneProvider;
    // Shared asset preloader for the preload actions/conditions. Owned by
    // the caller (the scene stack or the host); null disables preloading
    // (the rows then never pass / do nothing). Its lifetime must outlast
    // the runtime.
    AssetPreloader* preloader = nullptr;
    EventLogSink logSink = nullptr;
    void* logContext = nullptr;
    std::uint64_t randomSeed = 0x9e3779b97f4a7c15ULL;
    // Project root for validating texture paths at Compile (empty = the
    // syntactic rules only).
    std::filesystem::path projectRoot;
    // Name of the scene being played (SceneName() / Does scene exist). The
    // editor fills it from the project; empty outside a project.
    std::string sceneName;
    // Every project scene name for Does scene exist (empty = only sceneName).
    std::vector<std::string> sceneNames;
    // Scene stack context, filled by the scene stack before Start (empty {}
    // for a standalone runtime): the scene directly below this one and every
    // paused scene below it, bottom first. These never change while this
    // runtime lives, so expressions read them as constants.
    std::string previousSceneName;
    std::vector<std::string> pausedSceneNames;
};

// One material the renderer should prepare at Play start: the material and
// the pipeline variants it can reach (bit i = variant i, i = blend * 3 +
// cull). Produced by Compile, consumed by the renderer's prewarm.
struct MaterialPrewarmRequest {
    Material material;
    std::uint32_t variantMask = 0;
};

// Per-material prewarm cap (MATERIAL_CONTROL_PLAN 6.4 item 16): past it
// bindings are created lazily and PrewarmOverflowed() reports it.
inline constexpr std::size_t kMaximumPrewarmBindingsPerMaterial = 64;

struct TickContext;

class EventRuntime {
public:
    // Compiles the scene's sheet, seeds the random state and resets time.
    // May reserve texture string capacity in the scene (the runtime scene
    // copy), never in an edit scene the caller keeps.
    void Start(Scene& scene, const EventRuntimeSettings& settings);
    // Executes one fixed tick on the runtime scene. Recompiles first when the
    // scene's structure revision changed since the last compile.
    void Tick(Scene& scene, float fixedDelta, const InputSnapshot& input);
    void Stop();
    // The game was paused and resumed (RuntimeSession::Resume or the play
    // window regaining focus): GameJustResumed holds for the next tick.
    void NotifyResumed() { m_resumedPending = true; }
    // This scene became active again after a scene above it returned: the
    // SceneJustResumed condition holds for the next tick.
    void NotifySceneResumed() { m_sceneResumedPending = true; }
    // The switch the sheet asked for during the last tick (None when it did
    // not). SceneRuntime consumes it after the tick with TakeSceneSwitch().
    const SceneSwitchRequest& PendingSceneSwitch() const { return m_pendingSwitch; }
    SceneSwitchRequest TakeSceneSwitch()
    {
        SceneSwitchRequest taken = std::move(m_pendingSwitch);
        m_pendingSwitch = SceneSwitchRequest{};
        return taken;
    }

    // Debug highlighting: when enabled, Tick records the source ids of the
    // events that ran. Off by default and costs one branch per event.
    void SetDebugTrace(bool enabled);
    const std::vector<std::uint64_t>& FiredEvents() const { return m_firedEvents; }

    // Call after something outside the runtime changed a scene transform
    // (the editor's gizmo or properties during Play): derived bounds and
    // cached collision pairs are recomputed on the next use.
    void InvalidateTransforms();

    bool IsRunning() const { return m_running; }
    const CompiledSheet& Sheet() const { return m_sheet; }
    // Cursor mode the sheet asked for (the editor decides whether it can be
    // applied through CursorLockPolicy).
    CursorMode RequestedCursorMode() const { return m_requestedCursor; }
    const EventRuntimeStats& Stats() const { return m_stats; }
    // Rows dropped by the last Compile (invalid expressions).
    std::size_t DroppedRowCount() const { return m_droppedRows; }
    // Materials the renderer should prepare at Play start.
    const std::vector<MaterialPrewarmRequest>& PrewarmRequests() const
    {
        return m_prewarmRequests;
    }
    // True when one material needed more prewarmed bindings than the cap.
    bool PrewarmOverflowed() const { return m_prewarmOverflow; }

private:
    enum class PairOutcome : std::uint8_t { Invalid, Separated, Overlapping };

    // Promotion: a slot whose Opaque surface switched to Fade because opacity
    // was written. Open addressing, sized at Compile; empty entries have
    // object == kNoObjectIndex.
    struct MaterialPromotion {
        std::uint32_t object = kNoObjectIndex;
        std::uint8_t slot = 0;
        std::uint8_t originalSurface = 0;
        bool promoted = false;
    };

    // One snapshot for reset actions: the object-level entry holds the shadow
    // flags, material entries hold slot k (0 for a single material).
    struct MaterialResetSnapshot {
        Material material;
        std::uint8_t slot = 0;
        bool objectLevel = false;
        bool castShadow = false;
        bool receiveShadow = false;
    };

    // One animated (object, slot, property) target. The table is open
    // addressing sized at Compile; Tick visits only m_activeTweens.
    struct MaterialTween {
        std::uint32_t object = kNoObjectIndex;
        std::uint64_t objectId = 0; // keeps active tweens across recompiles
        std::uint16_t materialProperty = 0;
        std::uint8_t slot = 0;
        float start[3] = {};
        float target[3] = {};
        float elapsed = 0.0F;
        float duration = 0.0F;
        std::uint8_t easing = 0;
        bool active = false;
        bool listed = false; // present in m_activeTweens
    };

    // One target key (object, slot, property) collected during Compile.
    struct MaterialTargetKey {
        std::uint32_t object = kNoObjectIndex;
        std::uint16_t materialProperty = 0;
        std::uint8_t slot = 0;
    };

    void CompileMaterialTweens(const Scene& scene);
    void InsertTween(const MaterialTargetKey& key, std::uint64_t objectId);
    MaterialTween* FindTween(std::uint32_t object, std::uint8_t slot, std::uint16_t property);
    void ActivateTween(MaterialTween& tween);
    void DeactivateTween(MaterialTween& tween);
    void UpdateMaterialTweens(Scene& scene, float delta);
    void CancelTween(std::uint32_t object, std::uint8_t slot, std::uint16_t property);

    // One (object, slot, texture property) current path hash: conditions read
    // it and texture writes update it, so Tick never hashes or compares
    // strings. Open addressing sized at Compile.
    struct MaterialTextureState {
        std::uint32_t object = kNoObjectIndex;
        std::uint16_t materialProperty = 0;
        std::uint8_t slot = 0;
        std::uint64_t hash = 0;
        bool empty = true;
    };

    void CompileMaterialTextures(const Scene& scene);
    void InsertTextureState(const MaterialTargetKey& key, std::uint64_t hash, bool empty);
    MaterialTextureState* FindTextureState(std::uint32_t object, std::uint8_t slot,
                                           std::uint16_t property);
    void BuildPrewarmRequests(const Scene& scene);
    void AddPrewarmRequest(const Material& material, std::uint32_t variantMask);

    void CompileMaterialPromotions();
    void InsertPromotion(std::uint32_t object, std::uint8_t slot);
    MaterialPromotion* FindPromotion(std::uint32_t object, std::uint8_t slot);
    void PromoteOpacity(std::uint32_t object, std::uint8_t slot, Material& material);
    void ClearPromotion(std::uint32_t object, std::uint8_t slot);
    void RestorePromotion(std::uint32_t object, std::uint8_t slot, Material& material);

    void Compile(Scene& scene);
    bool CompileCondition(const Condition& condition, const Scene& scene);
    bool CompileAction(const Action& action, Scene& scene);
    bool AppendExpression(const std::string& text, const Scene& scene, std::uint32_t& valueIndex);
    bool RewriteNumberOps(CompiledExpression& expression, const Scene& scene);
    bool AppendCompiledNumber(const CompiledExpression& expression,
                              std::uint32_t& valueIndex);
    bool AppendStringExpression(const std::string& text, const Scene& scene,
                                std::uint32_t& valueIndex);
    bool EvaluateString(std::uint32_t valueIndex, TickContext& context, std::string& out);
    float EvaluateValue(std::uint32_t valueIndex, TickContext& context);
    // Three-state leaf result: a missing/deleted object or a non-finite
    // comparison is Invalid (false even negated), never a plain false a
    // Not container could invert into a pass.
    enum class ConditionOutcome : std::uint8_t { True, False, Invalid };
    ConditionOutcome EvaluateLeafCondition(std::size_t conditionIndex,
                                           const CompiledCondition& condition,
                                           TickContext& context);
    // Evaluates the condition subtree rooted at conditionIndex with an
    // index loop over the compiled subtree ends (no recursion): And stops
    // at the first false child, Or at the first true one, Not scans every
    // child so an invalid child can never be inverted into a pass. An
    // empty container is Invalid.
    ConditionOutcome EvaluateConditionTree(std::size_t conditionIndex,
                                           TickContext& context);
    // Pair tests behind the collision conditions, using the pair cache.
    PairOutcome TestOverlap(std::uint32_t first, std::uint32_t second, std::uint8_t mode,
                            TickContext& context);
    bool TestInside(std::uint32_t first, std::uint32_t second, std::uint8_t mode,
                    TickContext& context, bool& invalid);
    const CollisionMesh* CollisionMeshFor(const SceneObject& object);
    void RollEdgeStates(TickContext& context);
    // Hover/pick state for the mouse object conditions, refreshed once per
    // frame (the snapshot carries the latch's frame counter).
    bool TestHoverObject(std::uint32_t objectIndex, TickContext& context, float& distance);
    void UpdateMouseHover(TickContext& context);
    std::uint32_t HoverSlotFor(std::uint32_t objectIndex) const;
    bool HoveredObject(std::uint32_t objectIndex, std::uint8_t mode) const;
    std::array<CollisionMesh, 3> m_primitiveMeshes; // sphere, capsule, cylinder
    std::uint32_t m_meshPairsThisTick = 0; // per-tick budget counter
    void RunAction(std::size_t actionIndex, const CompiledAction& action,
                   TickContext& context);
    // Marks a live slot dead and drops the runtime state keyed by its index
    // (derived bounds, tweens, promotions, hover, drag).
    void DeleteRuntimeObject(Scene& scene, std::uint32_t index);
    // Drops the runtime state keyed by an object index: on delete and when a
    // dead slot is reused by a new instance.
    void ReleaseRuntimeSlot(std::uint32_t index);
    void ReportSkipped(std::size_t actionIndex, const CompiledAction& action,
                       EventLogKind kind);
    void ReportInvalidCondition(std::size_t conditionIndex, const CompiledCondition& condition);

    CompiledSheet m_sheet;
    EventRuntimeSettings m_settings;
    DerivedCache m_derived;
    std::vector<bool> m_logged;
    std::vector<bool> m_conditionLogged;
    std::vector<CollisionCacheEntry> m_pairCache;
    std::vector<CollisionEdgeState> m_edgeStates;
    // Last tick each trigger-once row was reached, remapped by row id at
    // Compile (sized 1:1 with the trigger rows).
    struct TriggerOnceState {
        std::uint64_t rowId = 0;
        std::uint64_t lastReachedTick = 0;
        bool hasReached = false;
    };
    std::vector<TriggerOnceState> m_triggerStates;
    std::vector<MaterialPromotion> m_promotions;
    std::uint32_t m_promotionMask = 0;
    std::vector<std::pair<std::uint32_t, std::uint8_t>> m_pendingPromotions;
    std::vector<MaterialResetSnapshot> m_resetSnapshots;
    std::vector<MaterialTween> m_tweens;
    std::uint32_t m_tweenMask = 0;
    std::vector<std::uint32_t> m_activeTweens;
    std::vector<std::uint32_t> m_objectTweens;
    std::vector<MaterialTargetKey> m_pendingTweens;
    std::vector<MaterialTextureState> m_textureStates;
    std::uint32_t m_textureMask = 0;
    std::vector<MaterialTargetKey> m_pendingTextures;
    std::vector<MaterialPrewarmRequest> m_prewarmRequests;
    bool m_prewarmOverflow = false;
    EventRuntimeStats m_stats;
    std::uint32_t m_pairCacheMask = 0;
    std::vector<std::uint64_t> m_firedEvents;
    bool m_debugTrace = false;
    // Mouse picking, sized at Compile: unique objects referenced by hover
    // rows, their per-frame hit results, and the topmost hit.
    std::vector<std::uint32_t> m_hoverObjects;
    std::vector<std::uint8_t> m_hoverHits;
    std::vector<float> m_hoverDistances;
    std::uint32_t m_hoverFrame = 0xffffffffU;
    std::uint32_t m_topmostObject = kNoObjectIndex;
    float m_topmostDistance = 0.0F;
    // Drag capture: the object index and id (remapped by id after a
    // recompile) and the button that started the drag.
    std::uint32_t m_dragObject = kNoObjectIndex;
    std::uint64_t m_dragObjectId = 0;
    MouseButton m_dragButton = MouseButton::None;
    // Last Set cursor mode write of the frame; reset by Start and Stop.
    CursorMode m_requestedCursor = CursorMode::Normal;
    double m_elapsed = 0.0;
    std::uint64_t m_tickCount = 0;
    // String comparison scratch buffers, capacity reserved at Compile so a
    // warmed-up Tick allocates nothing.
    std::string m_stringLeft;
    std::string m_stringRight;
    // GameJustResumed latch: set by NotifyResumed, consumed by the next Tick.
    bool m_resumedPending = false;
    bool m_resumedThisTick = false;
    // SceneJustResumed latch: set by NotifySceneResumed, consumed likewise.
    bool m_sceneResumedPending = false;
    bool m_sceneResumedThisTick = false;
    // Scene switch requested by an action this tick; the last one wins.
    SceneSwitchRequest m_pendingSwitch;
    // Scratch buffer for evaluating a switch action's scene name, reserved
    // at Compile when the sheet has switch actions.
    std::string m_sceneNameBuffer;
    std::uint64_t m_randomState = 0x9e3779b97f4a7c15ULL;
    std::size_t m_droppedRows = 0;
    // Live instances created by the create action (reset by Start and Stop).
    std::size_t m_runtimeInstances = 0;
    bool m_running = false;
};

} // namespace eg
