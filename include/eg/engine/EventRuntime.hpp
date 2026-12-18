#pragma once

#include <eg/engine/EventSheet.hpp>
#include <eg/engine/CollisionMesh.hpp>
#include <eg/engine/Expression.hpp>
#include <eg/engine/KeyCode.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/ObjectMetrics.hpp>
#include <eg/engine/Scene.hpp>

#include <array>
#include <cstdint>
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

inline constexpr std::uint32_t kNoObjectIndex = 0xffffffffU;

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
    AlwaysFalse, // missing object reference: never true, even when negated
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
    ResetMaterialProperty,
    TweenMaterialNumber,
    TweenMaterialColor,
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
    std::uint64_t rowId = 0;
    std::uint32_t edge = 0xffffffffU; // index into the runtime's edge state
    float constant = 0.0F;
    ConditionOp opcode = ConditionOp::AnyKeyPressed;
    bool negate = false;
    bool constantValue = false;
    ObjectProperty property = ObjectProperty::PositionX;
    CompareOp compare = CompareOp::Equal;
    KeyCode key = KeyCode::None;
    std::uint8_t axis = 0; // 0 = X, 1 = Y, 2 = Z
    std::uint8_t mode = 0; // shape / surface type / transparency state
    // Material rows: resolved registry entry and slot; the texture hashes are
    // compared instead of the path strings.
    std::uint16_t materialProperty = 0; // 1-based registry index
    std::uint8_t slot = 0; // 0 = all slots
    std::uint64_t textHash = 0; // hash of Condition::text ("is exactly")
    std::uint64_t textureHash = 0; // hash of the current path
    bool textureEmpty = true; // the current path is empty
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
};

struct CompiledEvent {
    std::uint32_t conditionBegin = 0;
    std::uint32_t actionBegin = 0;
    std::uint64_t sourceId = 0; // Event::id, for debug highlighting
    std::uint16_t conditionCount = 0;
    std::uint16_t actionCount = 0;
};

struct CompiledSheet {
    std::vector<CompiledEvent> events;
    std::vector<CompiledCondition> conditions;
    std::vector<CompiledAction> actions;
    std::vector<CompiledValue> values;
    std::vector<ExprOp> bytecode;
    std::uint64_t sceneRevision = 0;
    bool empty() const { return events.empty(); }
};

// Supplies the shared collision mesh for an object (models from the editor
// cache, primitives generated once). Null find = no mesh data.
struct MeshProvider {
    void* context = nullptr;
    const CollisionMesh* (*find)(void* context, const SceneObject& object) = nullptr;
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
    EventLogSink logSink = nullptr;
    void* logContext = nullptr;
    std::uint64_t randomSeed = 0x9e3779b97f4a7c15ULL;
};

struct TickContext;

class EventRuntime {
public:
    // Compiles the scene's sheet, seeds the random state and resets time.
    void Start(const Scene& scene, const EventRuntimeSettings& settings);
    // Executes one fixed tick on the runtime scene. Recompiles first when the
    // scene's structure revision changed since the last compile.
    void Tick(Scene& scene, float fixedDelta, const InputSnapshot& input);
    void Stop();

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
    const EventRuntimeStats& Stats() const { return m_stats; }
    // Rows dropped by the last Compile (invalid expressions).
    std::size_t DroppedRowCount() const { return m_droppedRows; }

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

    // One tween target collected during Compile.
    struct MaterialTweenKey {
        std::uint32_t object = kNoObjectIndex;
        std::uint16_t materialProperty = 0;
        std::uint8_t slot = 0;
    };

    void CompileMaterialTweens(const Scene& scene);
    void InsertTween(const MaterialTweenKey& key, std::uint64_t objectId);
    MaterialTween* FindTween(std::uint32_t object, std::uint8_t slot, std::uint16_t property);
    void ActivateTween(MaterialTween& tween);
    void DeactivateTween(MaterialTween& tween);
    void UpdateMaterialTweens(Scene& scene, float delta);
    void CancelTween(std::uint32_t object, std::uint8_t slot, std::uint16_t property);

    void CompileMaterialPromotions();
    void InsertPromotion(std::uint32_t object, std::uint8_t slot);
    MaterialPromotion* FindPromotion(std::uint32_t object, std::uint8_t slot);
    void PromoteOpacity(std::uint32_t object, std::uint8_t slot, Material& material);
    void ClearPromotion(std::uint32_t object, std::uint8_t slot);
    void RestorePromotion(std::uint32_t object, std::uint8_t slot, Material& material);

    void Compile(const Scene& scene);
    bool CompileCondition(const Condition& condition, const Scene& scene);
    bool CompileAction(const Action& action, const Scene& scene);
    bool AppendExpression(const std::string& text, const Scene& scene, std::uint32_t& valueIndex);
    float EvaluateValue(std::uint32_t valueIndex, TickContext& context);
    bool EvaluateCondition(std::size_t conditionIndex, const CompiledCondition& condition,
                           TickContext& context);
    // Pair tests behind the collision conditions, using the pair cache.
    PairOutcome TestOverlap(std::uint32_t first, std::uint32_t second, std::uint8_t mode,
                            TickContext& context);
    bool TestInside(std::uint32_t first, std::uint32_t second, std::uint8_t mode,
                    TickContext& context, bool& invalid);
    const CollisionMesh* CollisionMeshFor(const SceneObject& object);
    void RollEdgeStates(TickContext& context);
    std::array<CollisionMesh, 3> m_primitiveMeshes; // sphere, capsule, cylinder
    std::uint32_t m_meshPairsThisTick = 0; // per-tick budget counter
    void RunAction(std::size_t actionIndex, const CompiledAction& action,
                   TickContext& context);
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
    std::vector<MaterialPromotion> m_promotions;
    std::uint32_t m_promotionMask = 0;
    std::vector<std::pair<std::uint32_t, std::uint8_t>> m_pendingPromotions;
    std::vector<MaterialResetSnapshot> m_resetSnapshots;
    std::vector<MaterialTween> m_tweens;
    std::uint32_t m_tweenMask = 0;
    std::vector<std::uint32_t> m_activeTweens;
    std::vector<std::uint32_t> m_objectTweens;
    std::vector<MaterialTweenKey> m_pendingTweens;
    EventRuntimeStats m_stats;
    std::uint32_t m_pairCacheMask = 0;
    std::vector<std::uint64_t> m_firedEvents;
    bool m_debugTrace = false;
    double m_elapsed = 0.0;
    std::uint64_t m_tickCount = 0;
    std::uint64_t m_randomState = 0x9e3779b97f4a7c15ULL;
    std::size_t m_droppedRows = 0;
    bool m_running = false;
};

} // namespace eg
