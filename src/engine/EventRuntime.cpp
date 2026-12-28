#include <eg/engine/EventRuntime.hpp>

#include <eg/engine/AngleMath.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/MaterialQuery.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/RayMath.hpp>
#include <eg/engine/StringExpression.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace eg {

struct TickContext {
    Scene* scene = nullptr;
    DerivedCache* derived = nullptr;
    BoundsProvider bounds;
    const InputSnapshot* input = nullptr;
    ExpressionEnvironment environment;
    // Dynamic scene queries read through here (the shared preloader and the
    // sheet's resolved name table); set next to the object reader in Tick.
    AssetPreloader* preloader = nullptr;
    const std::vector<std::string>* sceneQueryNames = nullptr;
    // Redirects from created instances: rows after a creation in the same
    // subtree see the instance instead of the source object (last creation
    // wins). Scoped by the compiled event index, popped when the subtree ends.
    struct Redirect {
        std::uint32_t sourceIndex = kNoObjectIndex;
        std::uint32_t instanceIndex = kNoObjectIndex;
        std::uint32_t generation = 0; // instance slot generation at creation
        std::uint32_t untilEvent = 0; // compiled event index, exclusive
    };
    std::array<Redirect, EventSheet::MaxEventDepth + 2> redirects{};
    std::size_t redirectCount = 0;
    std::uint32_t currentSubtreeEnd = 0;

    std::uint32_t Resolve(const std::uint32_t index) const
    {
        if (redirectCount == 0 || index == kNoObjectIndex)
            return index;
        for (std::size_t entry = redirectCount; entry > 0; --entry) {
            const Redirect& redirect = redirects[entry - 1];
            if (redirect.sourceIndex != index)
                continue;
            // The instance must still be the same live object: a deleted or
            // reused slot never resolves, so a stale redirect cannot reach a
            // new object that took its place.
            if (scene == nullptr || scene->IsRuntimeSlotDead(redirect.instanceIndex) ||
                scene->Objects()[redirect.instanceIndex].runtimeGeneration !=
                    redirect.generation)
                return kNoObjectIndex;
            return redirect.instanceIndex;
        }
        return index;
    }
};

namespace {

constexpr std::uint32_t kMeshPairBudget = 256;

std::size_t KeyIndex(const KeyCode key)
{
    return static_cast<std::size_t>(key);
}

std::uint32_t FindObjectIndex(const Scene& scene, const std::uint64_t id)
{
    if (id == 0)
        return kNoObjectIndex;
    const std::vector<SceneObject>& objects = scene.Objects();
    for (std::size_t index = 0; index < objects.size(); ++index) {
        if (objects[index].id == id && !objects[index].runtimeDead)
            return static_cast<std::uint32_t>(index);
    }
    return kNoObjectIndex;
}

std::uint64_t ResolveObjectName(const Scene& scene, const std::string_view name)
{
    std::uint64_t foundId = 0;
    std::size_t matches = 0;
    for (const SceneObject& object : scene.Objects()) {
        if (object.runtimeDead)
            continue;
        if (object.name == name) {
            foundId = object.id;
            ++matches;
        }
    }
    return matches == 1 ? foundId : 0;
}

bool ReadObjectValue(TickContext& context, const std::uint32_t index,
                     const ObjectProperty property, float& result)
{
    if (index == kNoObjectIndex || index >= context.scene->Objects().size())
        return false;
    const SceneObject& object = context.scene->Objects()[index];
    if (object.runtimeDead)
        return false; // a deleted object has no values
    // Light numbers never need the object bounds (a light has none).
    if (IsLightProperty(property))
        return ReadObjectProperty(object, property, context.bounds, result);
    const DerivedObject& derived = context.derived->Get(index, object, context.bounds);
    switch (property) {
    case ObjectProperty::CenterX: result = derived.center.x; return derived.valid;
    case ObjectProperty::CenterY: result = derived.center.y; return derived.valid;
    case ObjectProperty::CenterZ: result = derived.center.z; return derived.valid;
    case ObjectProperty::BoundsLeft: result = derived.minimum.x; return derived.valid;
    case ObjectProperty::BoundsRight: result = derived.maximum.x; return derived.valid;
    case ObjectProperty::BoundsBottom: result = derived.minimum.y; return derived.valid;
    case ObjectProperty::BoundsTop: result = derived.maximum.y; return derived.valid;
    case ObjectProperty::BoundsBack: result = derived.minimum.z; return derived.valid;
    case ObjectProperty::BoundsFront: result = derived.maximum.z; return derived.valid;
    case ObjectProperty::BoundsCenterX: result = derived.center.x; return derived.valid;
    case ObjectProperty::BoundsCenterY: result = derived.center.y; return derived.valid;
    case ObjectProperty::BoundsCenterZ: result = derived.center.z; return derived.valid;
    default: break;
    }
    return ReadObjectProperty(object, property, context.bounds, result);
}

float ReadObjectThunk(void* context, const std::uint64_t object, const ObjectProperty property)
{
    auto& tick = *static_cast<TickContext*>(context);
    float result = 0.0F;
    // An undefined property reads as NaN, never as 0: a condition on it must
    // not accidentally pass and an action must skip it.
    return ReadObjectValue(tick, tick.Resolve(static_cast<std::uint32_t>(object)), property,
                           result)
        ? result
        : QuietNaN();
}

// Only the two dynamic queries reach the evaluator: the constant ones are
// folded to PushConstant by RewriteNumberOps at Compile. Without a preloader
// (or a name outside the table) the result is NaN, never a silent 0.
float ReadSceneThunk(void* context, const SceneQuery query, const std::uint64_t index)
{
    auto& tick = *static_cast<TickContext*>(context);
    if (tick.preloader == nullptr || tick.sceneQueryNames == nullptr ||
        index >= tick.sceneQueryNames->size())
        return QuietNaN();
    const std::string& name = (*tick.sceneQueryNames)[static_cast<std::size_t>(index)];
    switch (query) {
    case SceneQuery::LoadingProgress: {
        float progress = 0.0F;
        return tick.preloader->SceneProgress(name, progress)
            ? SafeClamp(progress, 0.0F, 1.0F)
            : QuietNaN();
    }
    case SceneQuery::Preloaded: return tick.preloader->IsScenePreloaded(name) ? 1.0F : 0.0F;
    default: return QuietNaN();
    }
}

bool CompareValues(const float left, const float right, const CompareOp op)
{
    return Compare(left, op, right);
}

bool FiniteVec3(const Vec3& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

// Restores one registry property from a Compile-time snapshot. Returns true
// when the value actually changed. Texture assigns stay inside the capacity
// the field already has, so no allocation happens in Tick.
bool RestoreMaterialProperty(Material& material, const MaterialPropertyInfo& property,
                             const Material& snapshot)
{
    switch (property.type) {
    case MaterialPropertyType::Number:
        if (material.*property.number == snapshot.*property.number)
            return false;
        material.*property.number = snapshot.*property.number;
        return true;
    case MaterialPropertyType::Color: {
        const Vec3 current = material.*property.color;
        const Vec3 saved = snapshot.*property.color;
        if (current.x == saved.x && current.y == saved.y && current.z == saved.z)
            return false;
        material.*property.color = saved;
        return true;
    }
    case MaterialPropertyType::Choice:
    case MaterialPropertyType::Channel:
        if (property.intGetter(material) == property.intGetter(snapshot))
            return false;
        property.intSetter(material, property.intGetter(snapshot));
        return true;
    case MaterialPropertyType::Bool:
        if (material.*property.boolean == snapshot.*property.boolean)
            return false;
        material.*property.boolean = snapshot.*property.boolean;
        return true;
    case MaterialPropertyType::Texture:
        if (material.*property.texture == snapshot.*property.texture)
            return false;
        (material.*property.texture).assign(snapshot.*property.texture);
        return true;
    }
    return false;
}

} // namespace

void EventRuntime::Start(Scene& scene, const EventRuntimeSettings& settings)
{
    m_settings = settings;
    m_elapsed = 0.0;
    m_tickCount = 0;
    m_randomState = settings.randomSeed;
    m_running = true;
    m_runtimeInstances = 0;
    m_triggerStates.clear();
    m_resumedPending = false;
    m_resumedThisTick = false;
    m_sceneResumedPending = false;
    m_sceneResumedThisTick = false;
    m_pendingSwitch = SceneSwitchRequest{};
    m_requestedCursor = CursorMode::Normal;
    // A new run starts with no hover history and no drag.
    m_hoverFrame = 0xffffffffU;
    m_dragObject = kNoObjectIndex;
    m_dragObjectId = 0;
    m_dragButton = MouseButton::None;
    Compile(scene);
}

void EventRuntime::Stop()
{
    m_running = false;
    m_sheet = CompiledSheet{};
    m_derived.Reset(0);
    m_logged.clear();
    m_conditionLogged.clear();
    m_pairCache.clear();
    m_edgeStates.clear();
    m_triggerStates.clear();
    m_promotions.clear();
    m_pendingPromotions.clear();
    m_resetSnapshots.clear();
    m_promotionMask = 0;
    m_tweens.clear();
    m_activeTweens.clear();
    m_objectTweens.clear();
    m_pendingTweens.clear();
    m_tweenMask = 0;
    m_textureStates.clear();
    m_pendingTextures.clear();
    m_prewarmRequests.clear();
    m_textureMask = 0;
    m_prewarmOverflow = false;
    m_pairCacheMask = 0;
    m_stats = EventRuntimeStats{};
    m_firedEvents.clear();
    m_hoverObjects.clear();
    m_hoverHits.clear();
    m_hoverDistances.clear();
    m_hoverFrame = 0xffffffffU;
    m_topmostObject = kNoObjectIndex;
    m_topmostDistance = 0.0F;
    m_dragObject = kNoObjectIndex;
    m_dragObjectId = 0;
    m_dragButton = MouseButton::None;
    m_requestedCursor = CursorMode::Normal;
    m_elapsed = 0.0;
    m_tickCount = 0;
    m_runtimeInstances = 0;
    m_resumedPending = false;
    m_resumedThisTick = false;
    m_sceneResumedPending = false;
    m_sceneResumedThisTick = false;
    m_pendingSwitch = SceneSwitchRequest{};
}

void EventRuntime::SetDebugTrace(const bool enabled)
{
    m_debugTrace = enabled;
    if (!enabled)
        m_firedEvents.clear();
}

void EventRuntime::InvalidateTransforms()
{
    m_derived.InvalidateAll();
    for (CollisionCacheEntry& entry : m_pairCache)
        entry = CollisionCacheEntry{};
    // Edge conditions start a new history: no spurious "started".
    for (CollisionEdgeState& edge : m_edgeStates)
        edge.evaluated = false;
    // The hover cache was computed from the old transforms.
    m_hoverFrame = 0xffffffffU;
}

void EventRuntime::Compile(Scene& scene)
{
    m_sheet = CompiledSheet{};
    m_sheet.sceneRevision = scene.StructureRevision();
    m_droppedRows = 0;
    m_resetSnapshots.clear();
    m_pendingPromotions.clear();
    m_pendingTweens.clear();
    m_pendingTextures.clear();
    m_prewarmRequests.clear();
    m_prewarmOverflow = false;
    m_derived.Reset(scene.Objects().size());

    // Open parents (compiled indices) by depth: each compiled event learns
    // where its subtree ends. Fixed size, no allocation, no recursion.
    std::array<std::size_t, EventSheet::MaxEventDepth + 1> openParents{};
    int openTop = -1;
    const auto closeToDepth = [&openParents, &openTop, this](const std::uint8_t depth) {
        while (openTop >= 0 && openTop >= static_cast<int>(depth)) {
            const std::size_t open = openParents[static_cast<std::size_t>(openTop)];
            if (open < m_sheet.events.size())
                m_sheet.events[open].subtreeEnd =
                    static_cast<std::uint32_t>(m_sheet.events.size());
            --openTop;
        }
    };
    const std::vector<Event>& rawEvents = scene.Events().events;
    for (std::size_t eventIndex = 0; eventIndex < rawEvents.size(); ++eventIndex) {
        const Event& event = rawEvents[eventIndex];
        closeToDepth(event.depth);
        if (!event.enabled) {
            // A disabled event disables its whole subtree.
            eventIndex = scene.Events().SubtreeEnd(eventIndex) - 1;
            continue;
        }
        const auto conditionBegin = static_cast<std::uint32_t>(m_sheet.conditions.size());
        const auto actionBegin = static_cast<std::uint32_t>(m_sheet.actions.size());
        bool valid = true;
        std::uint64_t droppedRowId = 0;
        for (const Condition& condition : event.conditions) {
            droppedRowId = condition.id;
            if (!CompileCondition(condition, scene)) {
                valid = false;
                break;
            }
        }
        if (valid) {
            for (const Action& action : event.actions) {
                droppedRowId = action.id;
                if (!CompileAction(action, scene)) {
                    valid = false;
                    break;
                }
            }
        }
        if (valid) {
            // Every compiled condition learns where its subtree ends, from
            // the raw depths: a leaf ends right after itself, a container
            // after its last descendant. The evaluator jumps there.
            const std::size_t count = m_sheet.conditions.size() - conditionBegin;
            for (std::size_t row = 0; row < count; ++row) {
                const std::uint8_t depth = event.conditions[row].depth;
                std::size_t end = row + 1;
                while (end < count && event.conditions[end].depth > depth)
                    ++end;
                m_sheet.conditions[conditionBegin + row].subtreeEnd =
                    static_cast<std::uint32_t>(conditionBegin + end);
            }
        }
        if (!valid) {
            // Incomplete events are dropped entirely (invalid expression),
            // and the row is reported so it never disappears silently.
            m_sheet.conditions.resize(conditionBegin);
            m_sheet.actions.resize(actionBegin);
            if (m_settings.logSink != nullptr)
                m_settings.logSink(m_settings.logContext,
                                   EventLogEntry{EventLogKind::DroppedRow, droppedRowId});
            ++m_droppedRows;
            // The subtree goes with it: children only run after their parent.
            eventIndex = scene.Events().SubtreeEnd(eventIndex) - 1;
            continue;
        }
        CompiledEvent compiled;
        compiled.conditionBegin = conditionBegin;
        compiled.conditionCount =
            static_cast<std::uint16_t>(m_sheet.conditions.size() - conditionBegin);
        compiled.actionBegin = actionBegin;
        compiled.actionCount =
            static_cast<std::uint16_t>(m_sheet.actions.size() - actionBegin);
        compiled.sourceId = event.id;
        openParents[event.depth] = m_sheet.events.size();
        openTop = event.depth;
        m_sheet.events.push_back(compiled);
    }
    closeToDepth(0);

    // Creating objects appends to the object list during Tick: reserve it and
    // the per-object derived cache once, at Compile, so Tick never allocates.
    const bool createsObjects =
        std::any_of(m_sheet.actions.begin(), m_sheet.actions.end(),
                    [](const CompiledAction& action) {
                        return action.opcode == ActionOp::CreateObject;
                    });
    if (createsObjects) {
        scene.Objects().reserve(scene.Objects().size() + kMaxRuntimeInstances);
        m_derived.Reset(scene.Objects().size() + kMaxRuntimeInstances);
    }
    m_logged.assign(m_sheet.actions.size(), false);
    m_conditionLogged.assign(m_sheet.conditions.size(), false);
    m_stats = EventRuntimeStats{};
    m_edgeStates.clear();
    for (std::size_t index = 0; index < m_sheet.conditions.size(); ++index) {
        CompiledCondition& condition = m_sheet.conditions[index];
        if (condition.opcode != ConditionOp::ObjectCollisionStarted &&
            condition.opcode != ConditionOp::ObjectCollisionEnded &&
            condition.opcode != ConditionOp::MouseOverStarted &&
            condition.opcode != ConditionOp::MouseOverEnded)
            continue;
        condition.edge = static_cast<std::uint32_t>(m_edgeStates.size());
        CollisionEdgeState state;
        state.condition = static_cast<std::uint32_t>(index);
        m_edgeStates.push_back(state);
    }
    // Trigger-once history survives a recompile by row id: a recompiled row
    // keeps whether (and when) it was last reached.
    {
        const std::vector<TriggerOnceState> previous = m_triggerStates;
        m_triggerStates.clear();
        for (CompiledCondition& condition : m_sheet.conditions) {
            if (condition.opcode != ConditionOp::TriggerOnce)
                continue;
            TriggerOnceState state;
            state.rowId = condition.rowId;
            for (const TriggerOnceState& saved : previous) {
                if (saved.rowId == condition.rowId) {
                    state = saved;
                    break;
                }
            }
            condition.triggerSlot = static_cast<std::uint32_t>(m_triggerStates.size());
            m_triggerStates.push_back(state);
        }
    }
    // Unique objects referenced by hover rows; the per-frame hover results
    // are sized here so Tick never allocates.
    m_hoverObjects.clear();
    for (CompiledCondition& condition : m_sheet.conditions) {
        if (condition.opcode != ConditionOp::MouseOverObject &&
            condition.opcode != ConditionOp::MouseOverStarted &&
            condition.opcode != ConditionOp::MouseOverEnded &&
            condition.opcode != ConditionOp::ObjectClicked &&
            condition.opcode != ConditionOp::ObjectDragging)
            continue;
        std::uint32_t slot = kNoObjectIndex;
        for (std::size_t existing = 0; existing < m_hoverObjects.size(); ++existing) {
            if (m_hoverObjects[existing] == condition.object) {
                slot = static_cast<std::uint32_t>(existing);
                break;
            }
        }
        if (slot == kNoObjectIndex) {
            slot = static_cast<std::uint32_t>(m_hoverObjects.size());
            m_hoverObjects.push_back(condition.object);
        }
        condition.hoverSlot = slot;
    }
    m_hoverHits.assign(m_hoverObjects.size(), 0);
    m_hoverDistances.assign(m_hoverObjects.size(), 0.0F);
    m_hoverFrame = 0xffffffffU; // force a pick on the first tick
    // A drag keeps its object across recompiles by id; a deleted one is dropped.
    if (m_dragObjectId != 0) {
        m_dragObject = kNoObjectIndex;
        for (std::uint32_t index = 0; index < scene.Objects().size(); ++index) {
            if (scene.Objects()[index].id == m_dragObjectId &&
                !scene.Objects()[index].runtimeDead) {
                m_dragObject = index;
                break;
            }
        }
        if (m_dragObject == kNoObjectIndex) {
            m_dragObjectId = 0;
            m_dragButton = MouseButton::None;
        }
    }
    std::size_t pairCount = 0;
    for (const CompiledCondition& condition : m_sheet.conditions) {
        if (condition.opcode == ConditionOp::ObjectCollision ||
            condition.opcode == ConditionOp::ObjectCollisionStarted ||
            condition.opcode == ConditionOp::ObjectCollisionEnded)
            ++pairCount;
    }
    std::size_t cacheSize = 16;
    while (cacheSize < pairCount * 2)
        cacheSize *= 2;
    m_pairCache.assign(cacheSize, CollisionCacheEntry{});
    m_pairCacheMask = static_cast<std::uint32_t>(cacheSize - 1);
    // Low-poly primitive meshes are built once and shared by every runtime.
    if (m_primitiveMeshes[0].Empty()) {
        BuildPrimitiveCollisionMesh(ObjectType::Sphere, m_primitiveMeshes[0]);
        BuildPrimitiveCollisionMesh(ObjectType::Capsule, m_primitiveMeshes[1]);
        BuildPrimitiveCollisionMesh(ObjectType::Cylinder, m_primitiveMeshes[2]);
    }
    m_firedEvents.clear();
    m_firedEvents.reserve(m_sheet.events.size());
    CompileMaterialPromotions();
    CompileMaterialTweens(scene);
    CompileMaterialTextures(scene);
    BuildPrewarmRequests(scene);
    // String scratch capacity is reserved here so Tick never allocates.
    m_stringLeft.reserve(kMaxStringResultBytes);
    m_stringRight.reserve(kMaxStringResultBytes);
}

void EventRuntime::CompileMaterialPromotions()
{
    std::size_t size = 4;
    while (size < m_pendingPromotions.size() * 2)
        size *= 2;
    m_promotions.assign(size, MaterialPromotion{});
    m_promotionMask = static_cast<std::uint32_t>(size - 1);
    for (const auto& [object, slot] : m_pendingPromotions)
        InsertPromotion(object, slot);
    m_pendingPromotions.clear();
}

void EventRuntime::InsertPromotion(const std::uint32_t object, const std::uint8_t slot)
{
    if (m_promotions.empty())
        return;
    std::uint32_t index =
        ((object * 0x9e3779b1U) ^ (static_cast<std::uint32_t>(slot) * 0x85ebca77U)) &
        m_promotionMask;
    for (std::size_t probe = 0; probe < m_promotions.size(); ++probe) {
        MaterialPromotion& entry = m_promotions[index];
        if (entry.object == kNoObjectIndex) {
            entry.object = object;
            entry.slot = slot;
            return;
        }
        if (entry.object == object && entry.slot == slot)
            return;
        index = (index + 1) & m_promotionMask;
    }
}

EventRuntime::MaterialPromotion* EventRuntime::FindPromotion(const std::uint32_t object,
                                                             const std::uint8_t slot)
{
    if (m_promotions.empty())
        return nullptr;
    std::uint32_t index =
        ((object * 0x9e3779b1U) ^ (static_cast<std::uint32_t>(slot) * 0x85ebca77U)) &
        m_promotionMask;
    for (std::size_t probe = 0; probe < m_promotions.size(); ++probe) {
        MaterialPromotion& entry = m_promotions[index];
        if (entry.object == kNoObjectIndex)
            return nullptr;
        if (entry.object == object && entry.slot == slot)
            return &entry;
        index = (index + 1) & m_promotionMask;
    }
    return nullptr;
}

void EventRuntime::PromoteOpacity(const std::uint32_t object, const std::uint8_t slot,
                                  Material& material)
{
    MaterialPromotion* promotion = FindPromotion(object, slot);
    if (promotion == nullptr || promotion->promoted)
        return;
    if (material.surfaceType != SurfaceType::Opaque)
        return;
    promotion->originalSurface = static_cast<std::uint8_t>(material.surfaceType);
    promotion->promoted = true;
    material.surfaceType = SurfaceType::Fade;
}

void EventRuntime::ClearPromotion(const std::uint32_t object, const std::uint8_t slot)
{
    if (MaterialPromotion* promotion = FindPromotion(object, slot))
        promotion->promoted = false;
}

void EventRuntime::RestorePromotion(const std::uint32_t object, const std::uint8_t slot,
                                    Material& material)
{
    MaterialPromotion* promotion = FindPromotion(object, slot);
    if (promotion == nullptr || !promotion->promoted)
        return;
    material.surfaceType = static_cast<SurfaceType>(promotion->originalSurface);
    promotion->promoted = false;
}

void EventRuntime::CompileMaterialTweens(const Scene& scene)
{
    // Active tweens survive a recompile when their object still exists.
    struct SavedTween {
        std::uint64_t objectId = 0;
        std::uint16_t materialProperty = 0;
        std::uint8_t slot = 0;
        float start[3] = {};
        float target[3] = {};
        float elapsed = 0.0F;
        float duration = 0.0F;
        std::uint8_t easing = 0;
    };
    std::vector<SavedTween> saved;
    for (const MaterialTween& tween : m_tweens) {
        if (!tween.active)
            continue;
        SavedTween entry;
        entry.objectId = tween.objectId;
        entry.materialProperty = tween.materialProperty;
        entry.slot = tween.slot;
        entry.elapsed = tween.elapsed;
        entry.duration = tween.duration;
        entry.easing = tween.easing;
        for (int channel = 0; channel < 3; ++channel) {
            entry.start[channel] = tween.start[channel];
            entry.target[channel] = tween.target[channel];
        }
        saved.push_back(entry);
    }

    // The hard limit bounds the table: extra targets compile to no-ops.
    const std::size_t targetCount =
        (std::min)(m_pendingTweens.size(), EventSheet::MaxTweenTargets);
    std::size_t size = 4;
    while (size < targetCount * 2)
        size *= 2;
    m_tweens.assign(size, MaterialTween{});
    m_tweenMask = static_cast<std::uint32_t>(size - 1);
    m_activeTweens.clear();
    // Every tween is listed at most once, so this capacity is enough: the
    // active list never allocates during a tick.
    m_activeTweens.reserve(targetCount);
    m_objectTweens.assign(scene.Objects().size(), 0);
    for (std::size_t index = 0; index < targetCount; ++index) {
        const MaterialTargetKey& key = m_pendingTweens[index];
        const std::uint64_t objectId =
            key.object < scene.Objects().size() ? scene.Objects()[key.object].id : 0;
        InsertTween(key, objectId);
    }
    m_pendingTweens.clear();

    for (const SavedTween& entry : saved) {
        std::uint32_t object = kNoObjectIndex;
        for (std::size_t index = 0; index < scene.Objects().size(); ++index) {
            if (scene.Objects()[index].id == entry.objectId) {
                object = static_cast<std::uint32_t>(index);
                break;
            }
        }
        if (object == kNoObjectIndex)
            continue;
        MaterialTween* tween = FindTween(object, entry.slot, entry.materialProperty);
        if (tween == nullptr)
            continue;
        tween->elapsed = entry.elapsed;
        tween->duration = entry.duration;
        tween->easing = entry.easing;
        for (int channel = 0; channel < 3; ++channel) {
            tween->start[channel] = entry.start[channel];
            tween->target[channel] = entry.target[channel];
        }
        ActivateTween(*tween);
    }
}

void EventRuntime::InsertTween(const MaterialTargetKey& key, const std::uint64_t objectId)
{
    if (m_tweens.empty())
        return;
    std::uint32_t index = ((key.object * 0x9e3779b1U) ^
                           (static_cast<std::uint32_t>(key.materialProperty) * 0x85ebca77U) ^
                           (static_cast<std::uint32_t>(key.slot) * 0xc2b2ae35U)) &
        m_tweenMask;
    for (std::size_t probe = 0; probe < m_tweens.size(); ++probe) {
        MaterialTween& tween = m_tweens[index];
        if (tween.object == kNoObjectIndex) {
            tween.object = key.object;
            tween.objectId = objectId;
            tween.materialProperty = key.materialProperty;
            tween.slot = key.slot;
            return;
        }
        if (tween.object == key.object && tween.materialProperty == key.materialProperty &&
            tween.slot == key.slot)
            return;
        index = (index + 1) & m_tweenMask;
    }
}

EventRuntime::MaterialTween* EventRuntime::FindTween(const std::uint32_t object,
                                                     const std::uint8_t slot,
                                                     const std::uint16_t property)
{
    if (m_tweens.empty())
        return nullptr;
    std::uint32_t index = ((object * 0x9e3779b1U) ^
                           (static_cast<std::uint32_t>(property) * 0x85ebca77U) ^
                           (static_cast<std::uint32_t>(slot) * 0xc2b2ae35U)) &
        m_tweenMask;
    for (std::size_t probe = 0; probe < m_tweens.size(); ++probe) {
        MaterialTween& tween = m_tweens[index];
        if (tween.object == kNoObjectIndex)
            return nullptr;
        if (tween.object == object && tween.materialProperty == property &&
            tween.slot == slot)
            return &tween;
        index = (index + 1) & m_tweenMask;
    }
    return nullptr;
}

void EventRuntime::ActivateTween(MaterialTween& tween)
{
    if (!tween.active) {
        tween.active = true;
        if (tween.object < m_objectTweens.size())
            ++m_objectTweens[tween.object];
    }
    if (!tween.listed) {
        tween.listed = true;
        m_activeTweens.push_back(
            static_cast<std::uint32_t>(&tween - m_tweens.data()));
    }
}

void EventRuntime::DeactivateTween(MaterialTween& tween)
{
    if (!tween.active)
        return;
    tween.active = false;
    if (tween.object < m_objectTweens.size() && m_objectTweens[tween.object] > 0)
        --m_objectTweens[tween.object];
}

void EventRuntime::CancelTween(const std::uint32_t object, const std::uint8_t slot,
                               const std::uint16_t property)
{
    if (MaterialTween* tween = FindTween(object, slot, property))
        DeactivateTween(*tween);
}

void EventRuntime::UpdateMaterialTweens(Scene& scene, const float delta)
{
    if (m_activeTweens.empty())
        return;
    std::size_t write = 0;
    for (std::size_t read = 0; read < m_activeTweens.size(); ++read) {
        const std::uint32_t index = m_activeTweens[read];
        MaterialTween& tween = m_tweens[index];
        if (!tween.active) {
            tween.listed = false;
            continue;
        }
        tween.elapsed += delta;
        const float progress = tween.duration > 0.0F
            ? (std::min)(tween.elapsed / tween.duration, 1.0F)
            : 1.0F;
        const float eased = EasingFloat(tween.easing, progress);
        Material* material = tween.object < scene.Objects().size()
            ? MaterialForSlot(scene.Objects()[tween.object], tween.slot)
            : nullptr;
        const MaterialPropertyInfo* property = MaterialPropertyAt(tween.materialProperty);
        if (material == nullptr || property == nullptr) {
            DeactivateTween(tween);
            tween.listed = false;
            continue;
        }
        Material& target = *material;
        if (property->type == MaterialPropertyType::Number) {
            const float value = progress >= 1.0F
                ? tween.target[0]
                : tween.start[0] + (tween.target[0] - tween.start[0]) * eased;
            target.*property->number = value;
            if (property->id == "opacity")
                PromoteOpacity(tween.object, tween.slot, target);
        } else if (property->type == MaterialPropertyType::Color) {
            Vec3& color = target.*(property->color);
            float* channels[3] = {&color.x, &color.y, &color.z};
            for (int channel = 0; channel < 3; ++channel) {
                *channels[channel] = progress >= 1.0F
                    ? tween.target[channel]
                    : tween.start[channel] +
                        (tween.target[channel] - tween.start[channel]) * eased;
            }
        }
        ++m_stats.tweenUpdates;
        if (progress >= 1.0F) {
            DeactivateTween(tween);
            tween.listed = false;
            continue;
        }
        m_activeTweens[write++] = index;
    }
    m_activeTweens.resize(write);
}

void EventRuntime::CompileMaterialTextures(const Scene& scene)
{
    std::size_t size = 4;
    while (size < m_pendingTextures.size() * 2)
        size *= 2;
    m_textureStates.assign(size, MaterialTextureState{});
    m_textureMask = static_cast<std::uint32_t>(size - 1);
    for (const MaterialTargetKey& key : m_pendingTextures) {
        std::uint64_t hash = kMaterialTextureHashOffset;
        bool empty = true;
        const MaterialPropertyInfo* property = MaterialPropertyAt(key.materialProperty);
        if (property != nullptr && property->texture != nullptr) {
            if (const Material* material =
                    MaterialForSlot(scene.Objects()[key.object], key.slot)) {
                const std::string& path = material->*property->texture;
                hash = MaterialTextureHash(path);
                empty = path.empty();
            }
        }
        InsertTextureState(key, hash, empty);
    }
    m_pendingTextures.clear();
}

void EventRuntime::InsertTextureState(const MaterialTargetKey& key,
                                      const std::uint64_t hash, const bool empty)
{
    if (m_textureStates.empty())
        return;
    std::uint32_t index = ((key.object * 0x9e3779b1U) ^
                           (static_cast<std::uint32_t>(key.materialProperty) * 0x85ebca77U) ^
                           (static_cast<std::uint32_t>(key.slot) * 0xc2b2ae35U)) &
        m_textureMask;
    for (std::size_t probe = 0; probe < m_textureStates.size(); ++probe) {
        MaterialTextureState& state = m_textureStates[index];
        if (state.object == kNoObjectIndex) {
            state.object = key.object;
            state.materialProperty = key.materialProperty;
            state.slot = key.slot;
            state.hash = hash;
            state.empty = empty;
            return;
        }
        if (state.object == key.object && state.materialProperty == key.materialProperty &&
            state.slot == key.slot)
            return;
        index = (index + 1) & m_textureMask;
    }
}

EventRuntime::MaterialTextureState* EventRuntime::FindTextureState(
    const std::uint32_t object, const std::uint8_t slot, const std::uint16_t property)
{
    if (m_textureStates.empty())
        return nullptr;
    std::uint32_t index = ((object * 0x9e3779b1U) ^
                           (static_cast<std::uint32_t>(property) * 0x85ebca77U) ^
                           (static_cast<std::uint32_t>(slot) * 0xc2b2ae35U)) &
        m_textureMask;
    for (std::size_t probe = 0; probe < m_textureStates.size(); ++probe) {
        MaterialTextureState& state = m_textureStates[index];
        if (state.object == kNoObjectIndex)
            return nullptr;
        if (state.object == object && state.materialProperty == property &&
            state.slot == slot)
            return &state;
        index = (index + 1) & m_textureMask;
    }
    return nullptr;
}

void EventRuntime::AddPrewarmRequest(const Material& material,
                                     const std::uint32_t variantMask)
{
    for (MaterialPrewarmRequest& request : m_prewarmRequests) {
        if (request.material == material) {
            request.variantMask |= variantMask;
            return;
        }
    }
    m_prewarmRequests.push_back({material, variantMask});
}

void EventRuntime::BuildPrewarmRequests(const Scene& scene)
{
    // Counts the bindings one source (object, slot) requested, for the cap.
    struct Source {
        std::uint32_t object;
        std::uint8_t slot;
        std::size_t count;
    };
    std::vector<Source> sources;
    const auto sourceIndex = [&sources](const std::uint32_t object, const std::uint8_t slot) {
        for (std::size_t index = 0; index < sources.size(); ++index) {
            if (sources[index].object == object && sources[index].slot == slot)
                return index;
        }
        sources.push_back({object, slot, 0});
        return sources.size() - 1;
    };
    for (const CompiledAction& action : m_sheet.actions) {
        if (action.materialProperty == 0 || action.object == kNoObjectIndex)
            continue;
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr || property->target != MaterialTarget::Material)
            continue;
        const SceneObject& object = scene.Objects()[action.object];
        ForEachTargetSlot(object, action.slot, [&](const std::uint8_t actualSlot) {
            const Material* material = MaterialForSlot(object, actualSlot);
            if (material == nullptr)
                return;
            std::uint32_t mask =
                1U << static_cast<unsigned>(MaterialVariantIndex(*material));
            Material variant = *material;
            bool hasVariant = false;
            if (action.opcode == ActionOp::SetMaterialChoice &&
                property->id == "surfaceType") {
                variant.surfaceType = static_cast<SurfaceType>(
                    MaterialChoiceValue(*property, action.mode));
                hasVariant = true;
            } else if (action.opcode == ActionOp::SetMaterialChoice &&
                       property->id == "renderFace") {
                variant.renderFace = static_cast<RenderFace>(
                    MaterialChoiceValue(*property, action.mode));
                hasVariant = true;
            } else if (property->id == "opacity" &&
                       material->surfaceType == SurfaceType::Opaque) {
                variant.surfaceType = SurfaceType::Fade;
                hasVariant = true;
            }
            if (hasVariant)
                mask |= 1U << static_cast<unsigned>(MaterialVariantIndex(variant));
            const bool texture =
                action.opcode == ActionOp::SetMaterialTexture &&
                property->type == MaterialPropertyType::Texture;
            const std::size_t index = sourceIndex(action.object, actualSlot);
            if (sources[index].count + (texture ? 2U : 1U) >
                kMaximumPrewarmBindingsPerMaterial) {
                m_prewarmOverflow = true;
                return;
            }
            AddPrewarmRequest(*material, mask);
            ++sources[index].count;
            if (texture) {
                Material swapped = *material;
                (swapped.*property->texture) = action.text;
                AddPrewarmRequest(swapped, mask);
                ++sources[index].count;
            }
        });
    }
}
bool EventRuntime::CompileCondition(const Condition& condition, const Scene& scene)
{
    CompiledCondition compiled;
    compiled.negate = condition.negate;
    compiled.property = condition.property;
    compiled.compare = condition.compare;
    compiled.key = condition.key;
    compiled.button = condition.button;
    compiled.axis = condition.axis;
    compiled.mode = condition.mode;
    compiled.rowId = condition.id;
    switch (condition.kind) {
    case ConditionKind::AnyKeyPressed: compiled.opcode = ConditionOp::AnyKeyPressed; break;
    case ConditionKind::AnyKeyReleased: compiled.opcode = ConditionOp::AnyKeyReleased; break;
    case ConditionKind::KeyJustPressed: compiled.opcode = ConditionOp::KeyJustPressed; break;
    case ConditionKind::KeyPressed: compiled.opcode = ConditionOp::KeyPressed; break;
    case ConditionKind::KeyReleased: compiled.opcode = ConditionOp::KeyReleased; break;
    case ConditionKind::ObjectNumber: {
        compiled.opcode = ConditionOp::ObjectNumber;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex) {
            compiled.opcode = ConditionOp::AlwaysFalse;
            break;
        }
        if (!AppendExpression(condition.value, scene, compiled.value))
            return false;
        compiled.constantValue = m_sheet.values[compiled.value].isConstant;
        compiled.constant = m_sheet.values[compiled.value].constant;
        break;
    }
    case ConditionKind::ObjectDistance: {
        compiled.opcode = ConditionOp::ObjectDistance;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        compiled.otherObject = FindObjectIndex(scene, condition.otherObjectId);
        if (compiled.object == kNoObjectIndex || compiled.otherObject == kNoObjectIndex) {
            compiled.opcode = ConditionOp::AlwaysFalse;
            break;
        }
        if (!AppendExpression(condition.value, scene, compiled.value))
            return false;
        compiled.constantValue = m_sheet.values[compiled.value].isConstant;
        compiled.constant = m_sheet.values[compiled.value].constant;
        break;
    }
    case ConditionKind::ObjectAngle: {
        compiled.opcode = ConditionOp::ObjectAngle;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex) {
            compiled.opcode = ConditionOp::AlwaysFalse;
            break;
        }
        compiled.property = condition.axis == 1 ? ObjectProperty::RotationY
            : condition.axis == 2                ? ObjectProperty::RotationZ
                                                : ObjectProperty::RotationX;
        if (!AppendExpression(condition.value, scene, compiled.value))
            return false;
        compiled.constantValue = m_sheet.values[compiled.value].isConstant;
        compiled.constant = m_sheet.values[compiled.value].constant;
        break;
    }
    case ConditionKind::ObjectFacingObject:
    case ConditionKind::ObjectAngleBetween: {
        const bool facing = condition.kind == ConditionKind::ObjectFacingObject;
        compiled.opcode =
            facing ? ConditionOp::ObjectFacingObject : ConditionOp::ObjectAngleBetween;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        compiled.otherObject = FindObjectIndex(scene, condition.otherObjectId);
        if (compiled.object == kNoObjectIndex || compiled.otherObject == kNoObjectIndex) {
            compiled.opcode = ConditionOp::AlwaysFalse;
            break;
        }
        if (!AppendExpression(condition.value, scene, compiled.value))
            return false;
        compiled.constantValue = m_sheet.values[compiled.value].isConstant;
        compiled.constant = m_sheet.values[compiled.value].constant;
        break;
    }
    case ConditionKind::ObjectCollision:
    case ConditionKind::ObjectCollisionStarted:
    case ConditionKind::ObjectCollisionEnded:
    case ConditionKind::ObjectInside: {
        compiled.opcode = condition.kind == ConditionKind::ObjectCollision
            ? ConditionOp::ObjectCollision
            : condition.kind == ConditionKind::ObjectCollisionStarted
            ? ConditionOp::ObjectCollisionStarted
            : condition.kind == ConditionKind::ObjectCollisionEnded
            ? ConditionOp::ObjectCollisionEnded
            : ConditionOp::ObjectInside;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        compiled.otherObject = FindObjectIndex(scene, condition.otherObjectId);
        if (compiled.object == kNoObjectIndex || compiled.otherObject == kNoObjectIndex ||
            compiled.object == compiled.otherObject)
            compiled.opcode = ConditionOp::AlwaysFalse;
        break;
    }
    case ConditionKind::ObjectSurfaceType: {
        compiled.opcode = ConditionOp::ObjectSurfaceType;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex)
            compiled.opcode = ConditionOp::AlwaysFalse;
        break;
    }
    case ConditionKind::ObjectTransparencyState: {
        compiled.opcode = ConditionOp::ObjectTransparencyState;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex)
            compiled.opcode = ConditionOp::AlwaysFalse;
        break;
    }
    case ConditionKind::MaterialNumber:
    case ConditionKind::MaterialColor:
    case ConditionKind::MaterialChoice:
    case ConditionKind::MaterialTexture: {
        compiled.opcode = condition.kind == ConditionKind::MaterialNumber
            ? ConditionOp::MaterialNumber
            : condition.kind == ConditionKind::MaterialColor
            ? ConditionOp::MaterialColor
            : condition.kind == ConditionKind::MaterialChoice
            ? ConditionOp::MaterialChoice
            : ConditionOp::MaterialTexture;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        compiled.materialProperty = condition.materialProperty;
        compiled.slot = condition.slot;
        if (compiled.object == kNoObjectIndex) {
            compiled.opcode = ConditionOp::AlwaysFalse;
            break;
        }
        if (condition.kind == ConditionKind::MaterialNumber ||
            condition.kind == ConditionKind::MaterialColor) {
            if (!AppendExpression(condition.value, scene, compiled.value))
                return false;
            compiled.constantValue = m_sheet.values[compiled.value].isConstant;
            compiled.constant = m_sheet.values[compiled.value].constant;
            break;
        }
        if (condition.kind == ConditionKind::MaterialTexture) {
            const MaterialPropertyInfo* property =
                MaterialPropertyAt(condition.materialProperty);
            if (property == nullptr) {
                compiled.opcode = ConditionOp::AlwaysFalse;
                break;
            }
            compiled.textHash = MaterialTextureHash(condition.text);
            std::uint8_t actualSlot = 0;
            if (!FirstTargetSlot(scene.Objects()[compiled.object], condition.slot,
                                 actualSlot)) {
                compiled.opcode = ConditionOp::AlwaysFalse;
                break;
            }
            // The state table holds the current path hash for both reads
            // and writes.
            m_pendingTextures.push_back(
                {compiled.object, condition.materialProperty, actualSlot});
        }
        break;
    }
    case ConditionKind::MaterialTweening:
    case ConditionKind::ObjectOpacityFading:
        compiled.opcode = ConditionOp::MaterialTweening;
        compiled.materialProperty = condition.kind == ConditionKind::ObjectOpacityFading
            ? MaterialPropertyIndex("opacity")
            : condition.materialProperty;
        compiled.slot = condition.kind == ConditionKind::ObjectOpacityFading ? 0 : condition.slot;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex)
            compiled.opcode = ConditionOp::AlwaysFalse;
        break;
    case ConditionKind::AnyMouseButtonPressed:
        compiled.opcode = ConditionOp::AnyMouseButtonPressed;
        m_sheet.mouse.buttons = true;
        break;
    case ConditionKind::AnyMouseButtonReleased:
        compiled.opcode = ConditionOp::AnyMouseButtonReleased;
        m_sheet.mouse.buttons = true;
        break;
    case ConditionKind::MouseButtonJustPressed:
        compiled.opcode = ConditionOp::MouseButtonJustPressed;
        m_sheet.mouse.buttons = true;
        break;
    case ConditionKind::MouseButtonPressed:
        compiled.opcode = ConditionOp::MouseButtonPressed;
        m_sheet.mouse.buttons = true;
        break;
    case ConditionKind::MouseButtonReleased:
        compiled.opcode = ConditionOp::MouseButtonReleased;
        m_sheet.mouse.buttons = true;
        break;
    case ConditionKind::MouseWheel:
        compiled.opcode = ConditionOp::MouseWheel;
        m_sheet.mouse.motion = true;
        break;
    case ConditionKind::MouseMoved:
        compiled.opcode = ConditionOp::MouseMoved;
        m_sheet.mouse.motion = true;
        break;
    case ConditionKind::MouseInViewport:
        compiled.opcode = ConditionOp::MouseInViewport;
        m_sheet.mouse.motion = true;
        break;
    case ConditionKind::MouseOnGround:
        compiled.opcode = ConditionOp::MouseOnGround;
        m_sheet.mouse.ground = true;
        break;
    case ConditionKind::CursorLocked:
        compiled.opcode = ConditionOp::CursorLocked;
        m_sheet.mouse.cursorLock = true;
        break;
    case ConditionKind::MouseOverObject:
        compiled.opcode = ConditionOp::MouseOverObject;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex)
            compiled.opcode = ConditionOp::AlwaysFalse;
        m_sheet.mouse.objectPick = true;
        if (condition.mode == 0)
            m_sheet.mouse.topMost = true;
        break;
    case ConditionKind::MouseOverStarted:
    case ConditionKind::MouseOverEnded:
        compiled.opcode = condition.kind == ConditionKind::MouseOverStarted
            ? ConditionOp::MouseOverStarted
            : ConditionOp::MouseOverEnded;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex)
            compiled.opcode = ConditionOp::AlwaysFalse;
        m_sheet.mouse.objectPick = true;
        if (condition.mode == 0)
            m_sheet.mouse.topMost = true;
        break;
    case ConditionKind::ObjectClicked:
    case ConditionKind::ObjectDragging:
        compiled.opcode = condition.kind == ConditionKind::ObjectClicked
            ? ConditionOp::ObjectClicked
            : ConditionOp::ObjectDragging;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex)
            compiled.opcode = ConditionOp::AlwaysFalse;
        m_sheet.mouse.objectPick = true;
        if (condition.kind == ConditionKind::ObjectDragging) {
            m_sheet.mouse.drag = true;
        } else if (condition.mode == 0) {
            m_sheet.mouse.topMost = true;
        }
        break;
    case ConditionKind::LightEnabled:
    case ConditionKind::LightShadowsEnabled:
    case ConditionKind::LightShadowQuality: {
        compiled.opcode = condition.kind == ConditionKind::LightEnabled
            ? ConditionOp::LightEnabled
            : condition.kind == ConditionKind::LightShadowsEnabled
            ? ConditionOp::LightShadowsEnabled
            : ConditionOp::LightShadowQuality;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex ||
            scene.Objects()[compiled.object].type != ObjectType::DirectionalLight)
            compiled.opcode = ConditionOp::AlwaysFalse;
        break;
    }
    case ConditionKind::And:
    case ConditionKind::Or:
    case ConditionKind::Not:
        // Containers carry no object or expression; their children are the
        // following deeper rows. Negation is a validation error on them and
        // is ignored here so a hand-built sheet cannot smuggle it in.
        compiled.opcode = condition.kind == ConditionKind::And
            ? ConditionOp::And
            : condition.kind == ConditionKind::Or ? ConditionOp::Or : ConditionOp::Not;
        compiled.negate = false;
        break;
    case ConditionKind::TriggerOnceWhileTrue:
        compiled.opcode = ConditionOp::TriggerOnce;
        break;
    case ConditionKind::CompareNumbers: {
        compiled.opcode = ConditionOp::CompareTwoNumbers;
        if (!AppendExpression(condition.value, scene, compiled.value))
            return false;
        compiled.constantValue = m_sheet.values[compiled.value].isConstant;
        compiled.constant = m_sheet.values[compiled.value].constant;
        if (!AppendExpression(condition.secondValue, scene, compiled.secondValue))
            return false;
        compiled.secondConstantValue =
            m_sheet.values[compiled.secondValue].isConstant;
        compiled.secondConstant = m_sheet.values[compiled.secondValue].constant;
        break;
    }
    case ConditionKind::CompareStrings:
        compiled.opcode = ConditionOp::CompareTwoStrings;
        if (!AppendStringExpression(condition.value, scene, compiled.stringValue) ||
            !AppendStringExpression(condition.secondValue, scene,
                                    compiled.secondStringValue))
            return false;
        break;
    case ConditionKind::AtBeginningOfScene:
        compiled.opcode = ConditionOp::AtBeginningOfScene;
        break;
    case ConditionKind::GameJustResumed:
        compiled.opcode = ConditionOp::GameJustResumed;
        break;
    case ConditionKind::SceneJustResumed:
        compiled.opcode = ConditionOp::SceneJustResumed;
        break;
    case ConditionKind::SceneExists:
        compiled.opcode = ConditionOp::SceneExists;
        if (!AppendStringExpression(condition.value, scene, compiled.stringValue))
            return false;
        {
            // A constant name is searched once here; the evaluator then
            // never touches strings for this row (negate still applies).
            const CompiledSheet::StringValue& value =
                m_sheet.stringValues[compiled.stringValue];
            if (value.isConstant && value.constant.size() <= kMaxStringResultBytes) {
                bool exists = value.constant == m_settings.sceneName;
                for (const std::string& name : m_settings.sceneNames)
                    exists = exists || value.constant == name;
                compiled.secondConstantValue = true;
                compiled.secondConstant = exists ? 1.0F : 0.0F;
            }
        }
        break;
    case ConditionKind::ScenePreloaded:
        compiled.opcode = ConditionOp::ScenePreloaded;
        if (!AppendStringExpression(condition.value, scene, compiled.stringValue))
            return false;
        break;
    case ConditionKind::ObjectPreloaded:
        compiled.opcode = ConditionOp::ObjectPreloaded;
        compiled.object = FindObjectIndex(scene, condition.objectId);
        if (compiled.object == kNoObjectIndex)
            compiled.opcode = ConditionOp::AlwaysFalse;
        break;
    case ConditionKind::SceneLoadingProgress:
        compiled.opcode = ConditionOp::SceneLoadingProgress;
        if (!AppendStringExpression(condition.value, scene, compiled.stringValue))
            return false;
        if (!AppendExpression(condition.secondValue, scene, compiled.secondValue))
            return false;
        compiled.secondConstantValue =
            m_sheet.values[compiled.secondValue].isConstant;
        compiled.secondConstant = m_sheet.values[compiled.secondValue].constant;
        break;
    default: return false;
    }
    m_sheet.conditions.push_back(compiled);
    return true;
}

bool EventRuntime::CompileAction(const Action& action, Scene& scene)
{
    CompiledAction compiled;
    compiled.property = action.property;
    compiled.modify = action.modify;
    compiled.localAxis = action.localAxis;
    compiled.rowId = action.id;
    if (action.kind == ActionKind::SetCursorMode) {
        // A global action: it needs no object.
        compiled.opcode = ActionOp::SetCursorMode;
        compiled.mode = action.mode;
        m_sheet.mouse.cursorLock = true;
        m_sheet.actions.push_back(compiled);
        return true;
    }
    if (action.kind == ActionKind::ChangeScene ||
        action.kind == ActionKind::PauseSceneAndStart ||
        action.kind == ActionKind::ReturnToPreviousScene ||
        action.kind == ActionKind::PreloadScene) {
        // Global actions: they record a switch request the scene stack
        // applies after the tick. The name is a string expression.
        compiled.opcode = action.kind == ActionKind::ChangeScene
            ? ActionOp::ChangeScene
            : action.kind == ActionKind::PauseSceneAndStart
            ? ActionOp::PauseSceneAndStart
            : action.kind == ActionKind::PreloadScene
            ? ActionOp::PreloadScene
            : ActionOp::ReturnToPreviousScene;
        if (action.kind == ActionKind::ChangeScene)
            compiled.mode = action.mode; // 0 = keep paused scenes, 1 = stop them
        if (action.kind != ActionKind::ReturnToPreviousScene) {
            if (!AppendStringExpression(action.text, scene, compiled.stringValue))
                return false; // dropped row, reported at Play start
            // The name evaluates into this buffer every tick it runs.
            if (m_sceneNameBuffer.capacity() < kMaxStringResultBytes)
                m_sceneNameBuffer.reserve(kMaxStringResultBytes);
        }
        m_sheet.actions.push_back(compiled);
        return true;
    }
    compiled.object = FindObjectIndex(scene, action.objectId);
    if (compiled.object == kNoObjectIndex && action.kind != ActionKind::CreateObject)
        return true; // missing object: the action is skipped, the event stays

    std::size_t argumentCount = 0;
    switch (action.kind) {
    case ActionKind::ObjectNumber:
        compiled.opcode = ActionOp::ObjectNumber;
        argumentCount = 1;
        break;
    case ActionKind::SetPosition:
        compiled.opcode = ActionOp::SetPosition;
        argumentCount = 3;
        break;
    case ActionKind::SetCenterPosition:
        compiled.opcode = ActionOp::SetCenterPosition;
        argumentCount = 3;
        break;
    case ActionKind::SetSize:
        compiled.opcode = ActionOp::SetSize;
        argumentCount = 3;
        break;
    case ActionKind::SetScale:
        compiled.opcode = ActionOp::SetScale;
        argumentCount = 3;
        break;
    case ActionKind::PutAroundObject:
        compiled.opcode = ActionOp::PutAroundObject;
        compiled.otherObject = FindObjectIndex(scene, action.otherObjectId);
        if (compiled.otherObject == kNoObjectIndex)
            return true;
        argumentCount = 3;
        break;
    case ActionKind::PutAroundPosition:
        compiled.opcode = ActionOp::PutAroundPosition;
        argumentCount = 6;
        break;
    case ActionKind::SeparateObjects:
        compiled.opcode = ActionOp::SeparateObjects;
        compiled.otherObject = FindObjectIndex(scene, action.otherObjectId);
        if (compiled.otherObject == kNoObjectIndex)
            return true;
        // Separating an object from itself would never stop pushing it.
        if (compiled.otherObject == compiled.object)
            return true;
        argumentCount = 0;
        break;
    case ActionKind::MoveLocal:
        compiled.opcode = ActionOp::MoveLocal;
        argumentCount = 1;
        break;
    case ActionKind::SetRotation:
        compiled.opcode = ActionOp::SetRotation;
        argumentCount = 3;
        break;
    case ActionKind::RotateLocal:
        compiled.opcode = ActionOp::RotateLocal;
        argumentCount = 1;
        break;
    case ActionKind::RotateWorld:
        compiled.opcode = ActionOp::RotateWorld;
        argumentCount = 1;
        break;
    case ActionKind::MatchRotation:
        compiled.opcode = ActionOp::MatchRotation;
        compiled.otherObject = FindObjectIndex(scene, action.otherObjectId);
        if (compiled.otherObject == kNoObjectIndex)
            return true;
        argumentCount = 0;
        break;
    case ActionKind::LookAtObject:
        compiled.opcode = ActionOp::LookAtObject;
        compiled.otherObject = FindObjectIndex(scene, action.otherObjectId);
        if (compiled.otherObject == kNoObjectIndex)
            return true;
        argumentCount = 0;
        break;
    case ActionKind::LookAtPosition:
        compiled.opcode = ActionOp::LookAtPosition;
        argumentCount = 3;
        break;
    case ActionKind::RotateTowardAngle:
        compiled.opcode = ActionOp::RotateTowardAngle;
        argumentCount = 2;
        break;
    case ActionKind::SetMaterialNumber:
    case ActionKind::SetMaterialColor:
    case ActionKind::SetMaterialChoice: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr)
            return true; // invalid row: the runtime skips it
        compiled.opcode = action.kind == ActionKind::SetMaterialNumber
            ? ActionOp::SetMaterialNumber
            : action.kind == ActionKind::SetMaterialColor ? ActionOp::SetMaterialColor
                                                          : ActionOp::SetMaterialChoice;
        compiled.materialProperty = action.materialProperty;
        compiled.slot = action.slot;
        compiled.mode = action.mode;
        argumentCount = action.kind == ActionKind::SetMaterialColor
            ? 3
            : action.kind == ActionKind::SetMaterialNumber ? 1 : 0;
        // Rows that can change the surface reserve their promotion entries.
        if (property->target == MaterialTarget::Material &&
            (property->id == "opacity" || property->id == "surfaceType")) {
            ForEachTargetSlot(scene.Objects()[compiled.object],
                              action.slot, [this, &compiled](const std::uint8_t actualSlot) {
                                  m_pendingPromotions.emplace_back(compiled.object, actualSlot);
                              });
        }
        break;
    }
    case ActionKind::ResetMaterialProperty: {
        compiled.opcode = ActionOp::ResetMaterialProperty;
        compiled.materialProperty = action.materialProperty;
        compiled.slot = action.slot;
        compiled.resetBegin = static_cast<std::uint32_t>(m_resetSnapshots.size());
        const SceneObject& target = scene.Objects()[compiled.object];
        // One object-level snapshot (shadow flags) per reset row.
        MaterialResetSnapshot objectSnapshot;
        objectSnapshot.objectLevel = true;
        objectSnapshot.castShadow = target.castShadow;
        objectSnapshot.receiveShadow = target.receiveShadow;
        // The hard limit bounds the table: a row past it becomes a no-op.
        if (m_resetSnapshots.size() >= EventSheet::MaxResetSnapshots)
            return true;
        m_resetSnapshots.push_back(std::move(objectSnapshot));
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr || property->target == MaterialTarget::Material) {
            const bool touchesSurface = property == nullptr || property->id == "opacity" ||
                property->id == "surfaceType";
            ForEachTargetSlot(target, action.slot, [this, &compiled, &target,
                                                    touchesSurface](
                                                       const std::uint8_t actualSlot) {
                if (touchesSurface)
                    m_pendingPromotions.emplace_back(compiled.object, actualSlot);
                const Material* material = MaterialForSlot(target, actualSlot);
                if (material == nullptr)
                    return;
                if (m_resetSnapshots.size() >= EventSheet::MaxResetSnapshots)
                    return;
                MaterialResetSnapshot snapshot;
                snapshot.material = *material;
                snapshot.slot = actualSlot;
                m_resetSnapshots.push_back(std::move(snapshot));
            });
        }
        compiled.resetCount =
            static_cast<std::uint32_t>(m_resetSnapshots.size()) - compiled.resetBegin;
        break;
    }
    case ActionKind::TweenMaterialNumber:
    case ActionKind::TweenMaterialColor:
    case ActionKind::FadeOpacity: {
        const bool fade = action.kind == ActionKind::FadeOpacity;
        const bool color = action.kind == ActionKind::TweenMaterialColor;
        const MaterialPropertyInfo* property = fade
            ? FindMaterialProperty("opacity")
            : MaterialPropertyAt(action.materialProperty);
        if (property == nullptr)
            return true; // invalid row: the runtime skips it
        compiled.opcode = color ? ActionOp::TweenMaterialColor : ActionOp::TweenMaterialNumber;
        compiled.materialProperty =
            fade ? MaterialPropertyIndex("opacity") : action.materialProperty;
        compiled.slot = action.slot;
        compiled.mode = action.mode;
        argumentCount = color ? 4 : 2;
        ForEachTargetSlot(scene.Objects()[compiled.object], action.slot,
                          [this, &compiled, &property](const std::uint8_t actualSlot) {
            m_pendingTweens.push_back(
                {compiled.object, compiled.materialProperty, actualSlot});
            if (property->id == "opacity")
                m_pendingPromotions.emplace_back(compiled.object, actualSlot);
        });
        break;
    }
    case ActionKind::SetMaterialTexture: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr || property->texture == nullptr)
            return true; // invalid row: the runtime skips it
        if (!action.text.empty()) {
            if (!IsValidMaterialTexturePath(action.text))
                return false; // dropped row, reported at Play start
            if (!m_settings.projectRoot.empty()) {
                const std::optional<std::filesystem::path> file =
                    ResolveProjectPath(m_settings.projectRoot, action.text);
                std::error_code code;
                if (!file || !std::filesystem::is_regular_file(*file, code))
                    return false;
            }
        }
        compiled.opcode = ActionOp::SetMaterialTexture;
        compiled.materialProperty = action.materialProperty;
        compiled.slot = action.slot;
        compiled.text = action.text;
        compiled.textHash = MaterialTextureHash(action.text);
        SceneObject& target = scene.Objects()[compiled.object];
        ForEachTargetSlot(target, action.slot,
                          [this, &compiled, &property, &target](const std::uint8_t actualSlot) {
            m_pendingTextures.push_back(
                {compiled.object, compiled.materialProperty, actualSlot});
            // assign() into this capacity never allocates in Tick.
            if (Material* material = MaterialForSlot(target, actualSlot)) {
                std::string& field = material->*property->texture;
                if (field.capacity() < compiled.text.size())
                    field.reserve(compiled.text.size());
            }
        });
        break;
    }
    case ActionKind::SetLightColor:
    case ActionKind::SetLightEnabled:
    case ActionKind::SetLightShadowsEnabled:
    case ActionKind::SetLightShadowQuality: {
        if (scene.Objects()[compiled.object].type != ObjectType::DirectionalLight)
            return true; // a light action on anything else does nothing
        compiled.opcode = action.kind == ActionKind::SetLightColor
            ? ActionOp::SetLightColor
            : action.kind == ActionKind::SetLightEnabled
            ? ActionOp::SetLightEnabled
            : action.kind == ActionKind::SetLightShadowsEnabled
            ? ActionOp::SetLightShadowsEnabled
            : ActionOp::SetLightShadowQuality;
        compiled.mode = action.mode;
        argumentCount = action.kind == ActionKind::SetLightColor ? 3 : 0;
        break;
    }
    case ActionKind::CreateObject:
        compiled.opcode = ActionOp::CreateObject;
        argumentCount = 3;
        break;
    case ActionKind::DeleteObject:
        if (scene.Objects()[compiled.object].type == ObjectType::DirectionalLight)
            return true; // lights are scene places: events never delete them
        compiled.opcode = ActionOp::DeleteObject;
        compiled.mode = action.mode;
        argumentCount = 0;
        break;
    case ActionKind::PreloadObject:
        compiled.opcode = ActionOp::PreloadObject;
        argumentCount = 0;
        break;
    default: return false;
    }
    compiled.args = static_cast<std::uint32_t>(m_sheet.values.size());
    compiled.argCount = static_cast<std::uint8_t>(argumentCount);
    for (std::size_t index = 0; index < argumentCount; ++index) {
        std::uint32_t valueIndex = 0;
        const std::string text = index < action.args.size() ? action.args[index] : std::string{};
        if (!AppendExpression(text, scene, valueIndex))
            return false;
    }
    m_sheet.actions.push_back(compiled);
    return true;
}

bool EventRuntime::AppendExpression(const std::string& text, const Scene& scene,
                                    std::uint32_t& valueIndex)
{
    ExpressionContext context;
    context.resolveObject = [](void* userContext, const std::string_view name) {
        return ResolveObjectName(*static_cast<const Scene*>(userContext), name);
    };
    // The resolver only reads; the callback's void* interface predates it.
    context.objectContext = const_cast<Scene*>(&scene);
    CompiledExpression expression;
    ExpressionError error;
    if (!CompileExpression(text, context, expression, &error))
        return false;
    return RewriteNumberOps(expression, scene) && AppendCompiledNumber(expression, valueIndex);
}

bool EventRuntime::RewriteNumberOps(CompiledExpression& expression, const Scene& scene)
{
    for (ExprOp& op : expression.code) {
        if (op.opcode == ExprOpCode::PushMouse) {
            // A mouse value in any expression means the sheet needs the
            // mouse sampled; ground values need the world ray.
            m_sheet.mouse.motion = true;
            const auto channel = static_cast<MouseChannel>(op.function);
            if (channel == MouseChannel::GroundX || channel == MouseChannel::GroundZ)
                m_sheet.mouse.ground = true;
            continue;
        }
        if (op.opcode == ExprOpCode::PushScene) {
            // The stack context and the project list never change while this
            // runtime lives, so every query except the two preloader-backed
            // ones folds to a constant here, once, at Compile.
            if (op.object >= expression.sceneArguments.size())
                return false;
            const SceneArgument& argument =
                expression.sceneArguments[static_cast<std::size_t>(op.object)];
            const SceneQuery query = static_cast<SceneQuery>(op.function);
            std::string name;
            switch (argument.source) {
            case SceneArgument::Source::Literal: name = argument.literal; break;
            case SceneArgument::Source::Current: name = m_settings.sceneName; break;
            case SceneArgument::Source::Previous: name = m_settings.previousSceneName; break;
            }
            float folded = 0.0F;
            bool fold = true;
            std::uint64_t foundIndex = 0;
            switch (query) {
            case SceneQuery::Exists: {
                bool exists = name == m_settings.sceneName;
                for (const std::string& candidate : m_settings.sceneNames)
                    exists = exists || name == candidate;
                folded = exists ? 1.0F : 0.0F;
                break;
            }
            case SceneQuery::Paused: {
                bool paused = false;
                for (const std::string& candidate : m_settings.pausedSceneNames)
                    paused = paused || name == candidate;
                folded = paused ? 1.0F : 0.0F;
                break;
            }
            case SceneQuery::Index: {
                bool found = false;
                for (std::uint64_t candidateIndex = 0;
                     candidateIndex < m_settings.sceneNames.size(); ++candidateIndex) {
                    if (name == m_settings.sceneNames[static_cast<std::size_t>(candidateIndex)]) {
                        found = true;
                        foundIndex = candidateIndex;
                        break;
                    }
                }
                if (!found && m_settings.sceneNames.empty() && name == m_settings.sceneName) {
                    found = true;
                    foundIndex = 0;
                }
                folded = found ? static_cast<float>(foundIndex) : QuietNaN();
                break;
            }
            case SceneQuery::Count:
                folded = m_settings.sceneNames.empty()
                    ? 1.0F
                    : static_cast<float>(m_settings.sceneNames.size());
                break;
            case SceneQuery::StackDepth:
                folded = static_cast<float>(m_settings.pausedSceneNames.size() + 1);
                break;
            case SceneQuery::LoadingProgress:
            case SceneQuery::Preloaded:
                fold = false;
                break;
            }
            if (fold) {
                op.opcode = ExprOpCode::PushConstant;
                op.function = 0;
                op.object = 0;
                op.constant = folded;
            } else {
                std::uint64_t nameIndex = m_sheet.sceneQueryNames.size();
                for (std::uint64_t candidateIndex = 0;
                     candidateIndex < m_sheet.sceneQueryNames.size(); ++candidateIndex) {
                    if (name == m_sheet.sceneQueryNames[static_cast<std::size_t>(candidateIndex)]) {
                        nameIndex = candidateIndex;
                        break;
                    }
                }
                if (nameIndex == m_sheet.sceneQueryNames.size())
                    m_sheet.sceneQueryNames.push_back(name);
                op.object = nameIndex;
            }
            continue;
        }
        if (op.opcode != ExprOpCode::PushObject)
            continue;
        const std::uint32_t index = FindObjectIndex(scene, op.object);
        if (index == kNoObjectIndex)
            return false;
        op.object = index;
    }
    return true;
}

bool EventRuntime::AppendCompiledNumber(const CompiledExpression& expression,
                                        std::uint32_t& valueIndex)
{
    CompiledValue value;
    value.isConstant = expression.isConstant;
    value.constant = expression.constantValue;
    if (!expression.isConstant) {
        value.bytecodeOffset = static_cast<std::uint32_t>(m_sheet.bytecode.size());
        value.bytecodeLength = static_cast<std::uint16_t>(expression.code.size());
        m_sheet.bytecode.insert(m_sheet.bytecode.end(), expression.code.begin(),
                                expression.code.end());
    }
    valueIndex = static_cast<std::uint32_t>(m_sheet.values.size());
    m_sheet.values.push_back(value);
    return true;
}

bool EventRuntime::AppendStringExpression(const std::string& text, const Scene& scene,
                                          std::uint32_t& valueIndex)
{
    ExpressionContext context;
    context.resolveObject = [](void* userContext, const std::string_view name) {
        return ResolveObjectName(*static_cast<const Scene*>(userContext), name);
    };
    context.objectContext = const_cast<Scene*>(&scene);
    CompiledStringExpression compiled;
    StringExpressionError error;
    if (!CompileStringExpression(text, context, m_settings.sceneName,
                                 m_settings.previousSceneName, compiled, &error))
        return false;
    CompiledSheet::StringValue value;
    value.isConstant = compiled.isConstant;
    if (compiled.isConstant) {
        value.constant = std::move(compiled.constant);
    } else {
        value.termsBegin = static_cast<std::uint32_t>(m_sheet.stringTerms.size());
        for (CompiledStringExpression::Term& term : compiled.terms) {
            CompiledSheet::StringTerm stored;
            switch (term.kind) {
            case CompiledStringExpression::Term::Kind::Literal:
                stored.kind = CompiledSheet::StringTerm::Kind::Literal;
                stored.literal = std::move(term.literal);
                break;
            case CompiledStringExpression::Term::Kind::SceneName:
                stored.kind = CompiledSheet::StringTerm::Kind::SceneName;
                break;
            case CompiledStringExpression::Term::Kind::Number:
                stored.kind = CompiledSheet::StringTerm::Kind::Number;
                if (!RewriteNumberOps(term.number, scene) ||
                    !AppendCompiledNumber(term.number, stored.value))
                    return false;
                break;
            case CompiledStringExpression::Term::Kind::SceneNameAt:
                stored.kind = CompiledSheet::StringTerm::Kind::SceneNameAt;
                if (!RewriteNumberOps(term.number, scene) ||
                    !AppendCompiledNumber(term.number, stored.value))
                    return false;
                break;
            }
            m_sheet.stringTerms.push_back(std::move(stored));
        }
        value.termCount = static_cast<std::uint16_t>(m_sheet.stringTerms.size() -
                                                     value.termsBegin);
    }
    valueIndex = static_cast<std::uint32_t>(m_sheet.stringValues.size());
    m_sheet.stringValues.push_back(std::move(value));
    return true;
}

bool EventRuntime::EvaluateString(const std::uint32_t valueIndex, TickContext& context,
                                  std::string& out)
{
    out.clear();
    const CompiledSheet::StringValue& value = m_sheet.stringValues[valueIndex];
    if (value.isConstant) {
        if (value.constant.size() > kMaxStringResultBytes)
            return false;
        out.assign(value.constant);
        return true;
    }
    const auto append = [&out](const std::string_view piece) {
        if (out.size() + piece.size() > kMaxStringResultBytes)
            return false;
        out.append(piece);
        return true;
    };
    for (std::uint16_t index = 0; index < value.termCount; ++index) {
        const CompiledSheet::StringTerm& term =
            m_sheet.stringTerms[value.termsBegin + index];
        switch (term.kind) {
        case CompiledSheet::StringTerm::Kind::Literal:
            if (!append(term.literal))
                return false;
            break;
        case CompiledSheet::StringTerm::Kind::SceneName:
            if (!append(m_settings.sceneName))
                return false;
            break;
        case CompiledSheet::StringTerm::Kind::Number: {
            const float number = EvaluateValue(term.value, context);
            if (!std::isfinite(number))
                return false;
            char buffer[64]{};
            const auto converted = std::to_chars(buffer, buffer + sizeof(buffer), number);
            if (converted.ec != std::errc{} ||
                !append(std::string_view(buffer, converted.ptr)))
                return false;
            break;
        }
        case CompiledSheet::StringTerm::Kind::SceneNameAt: {
            const float number = EvaluateValue(term.value, context);
            // The index must be finite, integral and in range; anything
            // else makes the whole string invalid (never a silent name).
            if (!std::isfinite(number) ||
                !CompareValues(number, std::trunc(number), CompareOp::Equal))
                return false;
            const std::size_t count =
                m_settings.sceneNames.empty() ? 1 : m_settings.sceneNames.size();
            if (number < 0.0F || number >= static_cast<float>(count))
                return false;
            const std::size_t index = static_cast<std::size_t>(number);
            if (!append(m_settings.sceneNames.empty() ? m_settings.sceneName
                                                     : m_settings.sceneNames[index]))
                return false;
            break;
        }
        }
    }
    return true;
}

float EventRuntime::EvaluateValue(const std::uint32_t valueIndex, TickContext& context)
{
    const CompiledValue& value = m_sheet.values[valueIndex];
    if (value.isConstant)
        return value.constant;
    return EvaluateExpression(m_sheet.bytecode.data() + value.bytecodeOffset,
                              value.bytecodeLength, context.environment);
}

EventRuntime::ConditionOutcome EventRuntime::EvaluateLeafCondition(const std::size_t conditionIndex,
                                     const CompiledCondition& condition, TickContext& context)
{
    const std::uint32_t objectIndex = context.Resolve(condition.object);
    const std::uint32_t otherObjectIndex = context.Resolve(condition.otherObject);
    // A deleted object (or a redirect to one) makes the row invalid: it is
    // false even when negated. Presence rows are the exception: they ask
    // whether the object is there at all (colliding, inside, hovered,
    // clicked, dragged, tweening), and a deleted object simply is not, so
    // they read false instead (their helpers return that) and NOT can pass.
    // Rows that read the object's own values stay invalid above: a deleted
    // object's value does not exist.
    const bool presenceRow = condition.opcode == ConditionOp::ObjectCollision ||
        condition.opcode == ConditionOp::ObjectCollisionStarted ||
        condition.opcode == ConditionOp::ObjectCollisionEnded ||
        condition.opcode == ConditionOp::ObjectInside ||
        condition.opcode == ConditionOp::MouseOverObject ||
        condition.opcode == ConditionOp::MouseOverStarted ||
        condition.opcode == ConditionOp::MouseOverEnded ||
        condition.opcode == ConditionOp::ObjectClicked ||
        condition.opcode == ConditionOp::ObjectDragging ||
        condition.opcode == ConditionOp::MaterialTweening;
    if (!presenceRow &&
        ((condition.object != kNoObjectIndex &&
          context.scene->IsRuntimeSlotDead(objectIndex)) ||
         (condition.otherObject != kNoObjectIndex &&
          context.scene->IsRuntimeSlotDead(otherObjectIndex))))
        return ConditionOutcome::Invalid;
    if (condition.opcode == ConditionOp::AlwaysFalse)
        return ConditionOutcome::Invalid; // missing reference: invalid even when negated
    bool result = false;
    switch (condition.opcode) {
    case ConditionOp::AnyKeyPressed: result = context.input->anyDown; break;
    case ConditionOp::AnyKeyReleased: result = context.input->anyReleasedEdge; break;
    case ConditionOp::KeyJustPressed:
        result = context.input->pressedEdge.test(KeyIndex(condition.key));
        break;
    case ConditionOp::KeyPressed: result = context.input->down.test(KeyIndex(condition.key)); break;
    case ConditionOp::KeyReleased:
        result = context.input->releasedEdge.test(KeyIndex(condition.key));
        break;
    case ConditionOp::AnyMouseButtonPressed: result = context.input->mouse.down != 0; break;
    case ConditionOp::AnyMouseButtonReleased:
        result = context.input->mouse.releasedEdge != 0;
        break;
    case ConditionOp::MouseButtonJustPressed:
        result = (context.input->mouse.pressedEdge &
                  MouseButtonMask(condition.button)) != 0;
        break;
    case ConditionOp::MouseButtonPressed:
        result = (context.input->mouse.down & MouseButtonMask(condition.button)) != 0;
        break;
    case ConditionOp::MouseButtonReleased:
        result = (context.input->mouse.releasedEdge &
                  MouseButtonMask(condition.button)) != 0;
        break;
    case ConditionOp::MouseWheel:
        result = condition.mode == 0 ? context.input->mouse.wheel > 0.0F
                                     : context.input->mouse.wheel < 0.0F;
        break;
    case ConditionOp::MouseMoved:
        result = context.input->mouse.deltaX != 0.0F ||
            context.input->mouse.deltaY != 0.0F;
        break;
    case ConditionOp::MouseInViewport: result = context.input->mouse.inViewport; break;
    case ConditionOp::CursorLocked: result = context.input->mouse.locked; break;
    case ConditionOp::LightEnabled: {
        const SceneObject& object = context.scene->Objects()[objectIndex];
        result = object.directionalLight.enabled;
        break;
    }
    case ConditionOp::LightShadowsEnabled: {
        const SceneObject& object = context.scene->Objects()[objectIndex];
        result = object.directionalLight.shadowsEnabled;
        break;
    }
    case ConditionOp::LightShadowQuality: {
        const SceneObject& object = context.scene->Objects()[objectIndex];
        result = static_cast<std::uint8_t>(object.directionalLight.shadowQuality) ==
            condition.mode;
        break;
    }
    case ConditionOp::MouseOnGround: {
        float groundX = 0.0F;
        float groundZ = 0.0F;
        result = MouseGroundPosition(context.input->mouse, groundX, groundZ);
        break;
    }
    case ConditionOp::MouseOverObject:
        result = HoveredObject(objectIndex, condition.mode);
        break;
    case ConditionOp::MouseOverStarted:
    case ConditionOp::MouseOverEnded: {
        if (condition.edge >= m_edgeStates.size())
            return ConditionOutcome::Invalid;
        const CollisionEdgeState& edge = m_edgeStates[condition.edge];
        result = condition.opcode == ConditionOp::MouseOverStarted
            ? (edge.current != 0 && edge.previous == 0)
            : (edge.current == 0 && edge.previous != 0);
        break;
    }
    case ConditionOp::ObjectClicked:
        result = HoveredObject(objectIndex, condition.mode) &&
            (context.input->mouse.pressedEdge & MouseButtonMask(condition.button)) != 0;
        break;
    case ConditionOp::ObjectDragging:
        result = m_dragObject != kNoObjectIndex && m_dragObject == objectIndex &&
            m_dragButton == condition.button;
        break;
    case ConditionOp::ObjectNumber: {
        float objectValue = 0.0F;
        if (!ReadObjectValue(context, objectIndex, condition.property, objectValue))
            return ConditionOutcome::Invalid;
        const float value = EvaluateValue(condition.value, context);
        if (!std::isfinite(objectValue) || !std::isfinite(value)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = CompareValues(objectValue, value, condition.compare);
        break;
    }
    case ConditionOp::ObjectDistance: {
        const SceneObject& first = context.scene->Objects()[objectIndex];
        const SceneObject& second = context.scene->Objects()[otherObjectIndex];
        const DerivedObject& firstBounds = context.derived->Get(objectIndex, first,
                                                                context.bounds);
        const DerivedObject& secondBounds = context.derived->Get(otherObjectIndex, second,
                                                                 context.bounds);
        if (!firstBounds.valid || !secondBounds.valid)
            return ConditionOutcome::Invalid;
        const float deltaX = firstBounds.center.x - secondBounds.center.x;
        const float deltaY = firstBounds.center.y - secondBounds.center.y;
        const float deltaZ = firstBounds.center.z - secondBounds.center.z;
        const float squared = deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ;
        if (condition.constantValue) {
            const float constant = condition.constant;
            if (!std::isfinite(constant)) {
                // An invalid constant never satisfies a condition.
                ReportInvalidCondition(conditionIndex, condition);
                return ConditionOutcome::Invalid;
            } else if (constant < 0.0F) {
                // Distance is never negative, so the answer is exact.
                result = condition.compare == CompareOp::Greater ||
                    condition.compare == CompareOp::GreaterEqual ||
                    condition.compare == CompareOp::NotEqual;
            } else {
                const float constantSquared = constant * constant;
                switch (condition.compare) {
                case CompareOp::Less: result = squared < constantSquared; break;
                case CompareOp::Greater: result = squared > constantSquared; break;
                case CompareOp::LessEqual: result = squared <= constantSquared; break;
                case CompareOp::GreaterEqual: result = squared >= constantSquared; break;
                case CompareOp::Equal:
                    result = Compare(std::sqrt(squared), CompareOp::Equal, constant);
                    break;
                case CompareOp::NotEqual:
                    result = Compare(std::sqrt(squared), CompareOp::NotEqual, constant);
                    break;
                default: break;
                }
            }
        } else {
            const float value = EvaluateValue(condition.value, context);
            if (!std::isfinite(value)) {
                ReportInvalidCondition(conditionIndex, condition);
                return ConditionOutcome::Invalid;
            }
            result = CompareValues(std::sqrt(squared), value, condition.compare);
        }
        break;
    }
    case ConditionOp::ObjectAngle: {
        float objectValue = 0.0F;
        if (!ReadObjectValue(context, objectIndex, condition.property, objectValue))
            return ConditionOutcome::Invalid;
        const float value = EvaluateValue(condition.value, context);
        if (!std::isfinite(objectValue) || !std::isfinite(value)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = CompareValues(objectValue, value, condition.compare);
        break;
    }
    case ConditionOp::ObjectFacingObject: {
        const SceneObject& first = context.scene->Objects()[objectIndex];
        const SceneObject& second = context.scene->Objects()[otherObjectIndex];
        const DerivedObject& firstBounds = context.derived->Get(objectIndex, first,
                                                                context.bounds);
        const DerivedObject& secondBounds = context.derived->Get(otherObjectIndex, second,
                                                                 context.bounds);
        if (!firstBounds.valid || !secondBounds.valid)
            return ConditionOutcome::Invalid;
        const Vec3 direction{secondBounds.center.x - firstBounds.center.x,
                             secondBounds.center.y - firstBounds.center.y,
                             secondBounds.center.z - firstBounds.center.z};
        Vec3 localAxis{1.0F, 0.0F, 0.0F};
        if (condition.axis == 1)
            localAxis = {0.0F, 1.0F, 0.0F};
        else if (condition.axis == 2)
            localAxis = {0.0F, 0.0F, 1.0F};
        const Vec3 facing = RotateVector(RotationMatrix(first.transform.rotation), localAxis);
        const float angle = AngleBetweenDirections(facing, direction);
        const float value = EvaluateValue(condition.value, context);
        if (!std::isfinite(angle) || !std::isfinite(value)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = CompareValues(angle, value, condition.compare);
        break;
    }
    case ConditionOp::ObjectAngleBetween: {
        const SceneObject& first = context.scene->Objects()[objectIndex];
        const SceneObject& second = context.scene->Objects()[otherObjectIndex];
        const float angle = OrientationAngle(RotationMatrix(first.transform.rotation),
                                             RotationMatrix(second.transform.rotation));
        const float value = EvaluateValue(condition.value, context);
        if (!std::isfinite(angle) || !std::isfinite(value)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = CompareValues(angle, value, condition.compare);
        break;
    }
    case ConditionOp::ObjectSurfaceType: {
        const SceneObject& object = context.scene->Objects()[objectIndex];
        if (object.type == ObjectType::DirectionalLight) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = ObjectHasSurfaceType(object, static_cast<SurfaceType>(condition.mode));
        break;
    }
    case ConditionOp::ObjectTransparencyState: {
        const SceneObject& object = context.scene->Objects()[objectIndex];
        bool valid = false;
        const bool matches = ObjectTransparencyStateMatches(object, condition.mode, valid);
        if (!valid) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = matches;
        break;
    }
    case ConditionOp::ObjectCollision: {
        const PairOutcome outcome = TestOverlap(objectIndex, otherObjectIndex,
                                                condition.mode, context);
        if (outcome == PairOutcome::Invalid) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = outcome == PairOutcome::Overlapping;
        break;
    }
    case ConditionOp::ObjectCollisionStarted:
    case ConditionOp::ObjectCollisionEnded: {
        if (condition.edge >= m_edgeStates.size())
            return ConditionOutcome::Invalid;
        const CollisionEdgeState& edge = m_edgeStates[condition.edge];
        if (edge.invalid != 0) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = condition.opcode == ConditionOp::ObjectCollisionStarted
            ? (edge.current != 0 && edge.previous == 0)
            : (edge.current == 0 && edge.previous != 0);
        break;
    }
    case ConditionOp::ObjectInside: {
        bool invalid = false;
        const bool contained = TestInside(objectIndex, otherObjectIndex,
                                          condition.mode, context, invalid);
        if (invalid) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = contained;
        break;
    }
    case ConditionOp::MaterialNumber: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(condition.materialProperty);
        float propertyValue = 0.0F;
        if (property == nullptr ||
            !ReadMaterialNumber(*property, context.scene->Objects()[objectIndex],
                                condition.slot, propertyValue)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        const float value = EvaluateValue(condition.value, context);
        if (!std::isfinite(propertyValue) || !std::isfinite(value)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = CompareValues(propertyValue, value, condition.compare);
        break;
    }
    case ConditionOp::MaterialColor: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(condition.materialProperty);
        float propertyValue = 0.0F;
        if (property == nullptr ||
            !ReadMaterialColorChannel(*property, context.scene->Objects()[objectIndex],
                                      condition.slot, condition.axis, propertyValue)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        const float value = EvaluateValue(condition.value, context);
        if (!std::isfinite(propertyValue) || !std::isfinite(value)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = CompareValues(propertyValue, value, condition.compare);
        break;
    }
    case ConditionOp::MaterialChoice: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(condition.materialProperty);
        int propertyValue = 0;
        if (property == nullptr ||
            !ReadMaterialChoice(*property, context.scene->Objects()[objectIndex],
                                condition.slot, propertyValue)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = propertyValue == MaterialChoiceValue(*property, condition.mode);
        break;
    }
    case ConditionOp::MaterialTexture: {
        std::uint8_t actualSlot = 0;
        if (!FirstTargetSlot(context.scene->Objects()[objectIndex], condition.slot,
                             actualSlot)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        const MaterialTextureState* state =
            FindTextureState(objectIndex, actualSlot, condition.materialProperty);
        if (state == nullptr) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = condition.mode == 1 ? state->hash == condition.textHash : !state->empty;
        break;
    }
    case ConditionOp::MaterialTweening: {
        if (condition.materialProperty == 0) {
            result = objectIndex < m_objectTweens.size() &&
                m_objectTweens[objectIndex] > 0;
            break;
        }
        const SceneObject& object = context.scene->Objects()[objectIndex];
        bool tweening = false;
        const bool ok = ForEachTargetSlot(
            object, condition.slot, [&](const std::uint8_t actualSlot) {
                const MaterialTween* tween =
                    FindTween(objectIndex, actualSlot, condition.materialProperty);
                tweening = tweening || (tween != nullptr && tween->active);
            });
        if (!ok) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = tweening;
        break;
    }
    case ConditionOp::TriggerOnce: {
        // Reached means the evaluator got here: every earlier condition of
        // the event (and every And ancestor) already passed. A row skipped
        // by a short-circuit was not reached and keeps its older tick.
        if (condition.triggerSlot >= m_triggerStates.size())
            return ConditionOutcome::Invalid;
        TriggerOnceState& state = m_triggerStates[condition.triggerSlot];
        const bool reachedLastTick =
            state.hasReached && state.lastReachedTick + 1 == m_tickCount;
        result = !reachedLastTick;
        state.hasReached = true;
        state.lastReachedTick = m_tickCount;
        break;
    }
    case ConditionOp::CompareTwoNumbers: {
        const float left = condition.constantValue
            ? condition.constant
            : EvaluateValue(condition.value, context);
        const float right = condition.secondConstantValue
            ? condition.secondConstant
            : EvaluateValue(condition.secondValue, context);
        if (!std::isfinite(left) || !std::isfinite(right)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = CompareValues(left, right, condition.compare);
        break;
    }
    case ConditionOp::CompareTwoStrings: {
        if (condition.compare != CompareOp::Equal &&
            condition.compare != CompareOp::NotEqual) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        if (!EvaluateString(condition.stringValue, context, m_stringLeft) ||
            !EvaluateString(condition.secondStringValue, context, m_stringRight)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        const bool equal = m_stringLeft == m_stringRight;
        result = condition.compare == CompareOp::Equal ? equal : !equal;
        break;
    }
    case ConditionOp::AtBeginningOfScene:
        // m_tickCount is the running tick number (reset only by Start), so
        // a recompile mid-run can never make the beginning come back.
        result = m_tickCount == 1;
        break;
    case ConditionOp::GameJustResumed:
        result = m_resumedThisTick;
        break;
    case ConditionOp::SceneJustResumed:
        result = m_sceneResumedThisTick;
        break;
    case ConditionOp::SceneExists: {
        if (condition.secondConstantValue) {
            // Found (or not) at Compile; no string work per tick.
            result = condition.secondConstant > 0.5F;
            break;
        }
        if (!EvaluateString(condition.stringValue, context, m_stringLeft)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = m_stringLeft == m_settings.sceneName;
        for (const std::string& name : m_settings.sceneNames)
            result = result || m_stringLeft == name;
        break;
    }
    case ConditionOp::ScenePreloaded: {
        if (m_settings.preloader == nullptr || !EvaluateString(condition.stringValue, context, m_stringLeft)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = m_settings.preloader->IsScenePreloaded(m_stringLeft);
        break;
    }
    case ConditionOp::ObjectPreloaded: {
        if (m_settings.preloader == nullptr ||
            objectIndex >= context.scene->Objects().size()) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = m_settings.preloader->IsObjectPreloaded(
            context.scene->Objects()[objectIndex]);
        break;
    }
    case ConditionOp::SceneLoadingProgress: {
        const float expected = condition.secondConstantValue
            ? condition.secondConstant
            : EvaluateValue(condition.secondValue, context);
        float progress = 0.0F;
        if (m_settings.preloader == nullptr || !std::isfinite(expected) ||
            !EvaluateString(condition.stringValue, context, m_stringLeft) ||
            !m_settings.preloader->SceneProgress(m_stringLeft, progress)) {
            ReportInvalidCondition(conditionIndex, condition);
            return ConditionOutcome::Invalid;
        }
        result = CompareValues(progress, expected, condition.compare);
        break;
    }
    default: return ConditionOutcome::Invalid;
    }
    return (condition.negate ? !result : result)
        ? ConditionOutcome::True
        : ConditionOutcome::False;
}

EventRuntime::ConditionOutcome EventRuntime::EvaluateConditionTree(
    const std::size_t rootIndex, TickContext& context)
{
    // One open container per nesting level (depths are validated to at most
    // MaxConditionDepth). The loop walks the compiled conditions once:
    // entering a container pushes its frame, finishing a child incorporates
    // its outcome, and a decided container jumps straight to its subtree
    // end. Collision and mouse edge rows were already rolled for this tick
    // before any event ran, so skipping a subtree cannot lose an edge.
    struct Frame {
        ConditionOp opcode = ConditionOp::And;
        std::uint32_t end = 0; // first compiled condition after the subtree
        bool hasInvalid = false;
        bool hasFalse = false; // Not only: a false child makes it pass
    };
    std::array<Frame, EventSheet::MaxConditionDepth + 2> stack{};
    int open = -1;
    std::size_t cursor = rootIndex;
    std::size_t childEnd = rootIndex + 1; // end of the just-finished node
    ConditionOutcome outcome = ConditionOutcome::Invalid;
    bool haveOutcome = false;
    for (;;) {
        if (!haveOutcome) {
            const CompiledCondition& condition = m_sheet.conditions[cursor];
            if (condition.opcode == ConditionOp::And ||
                condition.opcode == ConditionOp::Or ||
                condition.opcode == ConditionOp::Not) {
                if (cursor + 1 >= condition.subtreeEnd ||
                    static_cast<std::size_t>(condition.subtreeEnd) >
                        m_sheet.conditions.size()) {
                    // An empty (or malformed) container never passes, not
                    // even inside a Not.
                    outcome = ConditionOutcome::Invalid;
                    childEnd = cursor + 1;
                    haveOutcome = true;
                } else {
                    if (open + 1 >= static_cast<int>(stack.size()))
                        return ConditionOutcome::Invalid;
                    stack[++open] = {condition.opcode, condition.subtreeEnd, false, false};
                    ++cursor;
                    continue;
                }
            } else {
                outcome = EvaluateLeafCondition(cursor, condition, context);
                childEnd = cursor + 1;
                haveOutcome = true;
            }
        }
        // Incorporate the finished node's outcome into its parents, popping
        // every container this outcome decides or completes.
        for (;;) {
            if (open < 0)
                return outcome;
            Frame& frame = stack[open];
            bool finish = false;
            ConditionOutcome frameOutcome = ConditionOutcome::Invalid;
            if (frame.opcode == ConditionOp::And) {
                if (outcome == ConditionOutcome::False) {
                    finish = true; // false dominates, invalid included
                    frameOutcome = ConditionOutcome::False;
                } else {
                    if (outcome == ConditionOutcome::Invalid)
                        frame.hasInvalid = true;
                    if (childEnd >= frame.end) {
                        finish = true;
                        frameOutcome = frame.hasInvalid ? ConditionOutcome::Invalid
                                                         : ConditionOutcome::True;
                    }
                }
            } else if (frame.opcode == ConditionOp::Or) {
                if (outcome == ConditionOutcome::True) {
                    finish = true; // true dominates, invalid included
                    frameOutcome = ConditionOutcome::True;
                } else {
                    if (outcome == ConditionOutcome::Invalid)
                        frame.hasInvalid = true;
                    if (childEnd >= frame.end) {
                        finish = true;
                        frameOutcome = frame.hasInvalid ? ConditionOutcome::Invalid
                                                         : ConditionOutcome::False;
                    }
                }
            } else { // Not: scan every child so invalid is never inverted
                if (outcome == ConditionOutcome::False)
                    frame.hasFalse = true;
                else if (outcome == ConditionOutcome::Invalid)
                    frame.hasInvalid = true;
                if (childEnd >= frame.end) {
                    finish = true;
                    frameOutcome = frame.hasInvalid
                        ? ConditionOutcome::Invalid
                        : (frame.hasFalse ? ConditionOutcome::True
                                          : ConditionOutcome::False);
                }
            }
            if (!finish) {
                cursor = childEnd;
                haveOutcome = false;
                break;
            }
            outcome = frameOutcome;
            childEnd = frame.end;
            --open;
        }
    }
}

void EventRuntime::ReportSkipped(const std::size_t actionIndex, const CompiledAction& action,
                                 const EventLogKind kind)
{
    if (actionIndex >= m_logged.size() || m_logged[actionIndex])
        return;
    m_logged[actionIndex] = true;
    if (m_settings.logSink != nullptr)
        m_settings.logSink(m_settings.logContext, EventLogEntry{kind, action.rowId});
}

void EventRuntime::ReportInvalidCondition(const std::size_t conditionIndex,
                                          const CompiledCondition& condition)
{
    if (conditionIndex >= m_conditionLogged.size() || m_conditionLogged[conditionIndex])
        return;
    m_conditionLogged[conditionIndex] = true;
    if (m_settings.logSink != nullptr)
        m_settings.logSink(m_settings.logContext,
                           EventLogEntry{EventLogKind::InvalidCondition, condition.rowId});
}

const CollisionMesh* EventRuntime::CollisionMeshFor(const SceneObject& object)
{
    switch (object.type) {
    case ObjectType::Model:
        return m_settings.mesh.find != nullptr
            ? m_settings.mesh.find(m_settings.mesh.context, object)
            : nullptr;
    case ObjectType::Sphere: return &m_primitiveMeshes[0];
    case ObjectType::Capsule: return &m_primitiveMeshes[1];
    case ObjectType::Cylinder: return &m_primitiveMeshes[2];
    default: return nullptr; // cube and plane are exact as oriented boxes
    }
}

EventRuntime::PairOutcome EventRuntime::TestOverlap(const std::uint32_t first,
                                                    const std::uint32_t second,
                                                    const std::uint8_t mode,
                                                    TickContext& context)
{
    Scene& scene = *context.scene;
    if (first >= scene.Objects().size() || second >= scene.Objects().size())
        return PairOutcome::Invalid;
    SceneObject& objectA = scene.Objects()[first];
    SceneObject& objectB = scene.Objects()[second];
    if (objectA.runtimeDead || objectB.runtimeDead)
        return PairOutcome::Separated; // a deleted object overlaps nothing
    if (objectA.type == ObjectType::DirectionalLight ||
        objectB.type == ObjectType::DirectionalLight)
        return PairOutcome::Invalid;
    const std::uint32_t stampA = context.derived->Stamp(first);
    const std::uint32_t stampB = context.derived->Stamp(second);
    const std::uint32_t low = (std::min)(first, second);
    const std::uint32_t high = (std::max)(first, second);
    const std::uint32_t stampLow = first == low ? stampA : stampB;
    const std::uint32_t stampHigh = first == low ? stampB : stampA;

    CollisionCacheEntry* entry = nullptr;
    std::uint32_t insertion = 0;
    bool hasInsertion = false;
    if (m_pairCacheMask != 0) {
        std::uint32_t slot = ((low * 73856093U) ^ (high * 19349663U) ^
                              (static_cast<std::uint32_t>(mode) * 83492791U)) &
            m_pairCacheMask;
        for (;;) {
            CollisionCacheEntry& candidate = m_pairCache[slot];
            if (candidate.first == kNoObjectIndex) {
                insertion = slot;
                hasInsertion = true;
                break;
            }
            if (candidate.first == low && candidate.second == high && candidate.mode == mode) {
                entry = &candidate;
                break;
            }
            slot = (slot + 1) & m_pairCacheMask;
        }
        if (entry != nullptr && entry->stampFirst == stampLow &&
            entry->stampSecond == stampHigh) {
            ++m_stats.cacheHits;
            return static_cast<PairOutcome>(entry->result);
        }
    }

    const DerivedObject& boundsA = context.derived->Get(first, objectA, context.bounds);
    const DerivedObject& boundsB = context.derived->Get(second, objectB, context.bounds);
    PairOutcome outcome = PairOutcome::Invalid;
    if (boundsA.valid && boundsB.valid) {
        ++m_stats.aabbTests;
        if (!AabbOverlap(boundsA.minimum, boundsA.maximum, boundsB.minimum,
                         boundsB.maximum)) {
            outcome = PairOutcome::Separated;
        } else if (mode == 0) {
            outcome = PairOutcome::Overlapping;
        } else if (mode == 1) {
            ++m_stats.obbTests;
            outcome = ObbOverlap(boundsA.center, boundsA.halfExtents, boundsA.rotation,
                                 boundsB.center, boundsB.halfExtents, boundsB.rotation)
                ? PairOutcome::Overlapping
                : PairOutcome::Separated;
        } else {
            const CollisionMesh* meshA = CollisionMeshFor(objectA);
            const CollisionMesh* meshB = CollisionMeshFor(objectB);
            if (meshA == nullptr || meshB == nullptr) {
                // No mesh data: the oriented box is the documented fallback.
                ++m_stats.obbTests;
                outcome = ObbOverlap(boundsA.center, boundsA.halfExtents, boundsA.rotation,
                                     boundsB.center, boundsB.halfExtents, boundsB.rotation)
                    ? PairOutcome::Overlapping
                    : PairOutcome::Separated;
            } else if (m_meshPairsThisTick >= kMeshPairBudget) {
                // Deterministic budget: reuse the oriented box for the rest.
                ++m_stats.budgetSkips;
                ++m_stats.obbTests;
                outcome = ObbOverlap(boundsA.center, boundsA.halfExtents, boundsA.rotation,
                                     boundsB.center, boundsB.halfExtents, boundsB.rotation)
                    ? PairOutcome::Overlapping
                    : PairOutcome::Separated;
            } else {
                ++m_meshPairsThisTick;
                ++m_stats.meshPairTests;
                Affine worldA;
                worldA.linear = RotationMatrix(objectA.transform.rotation);
                worldA.translation = objectA.transform.position;
                Affine worldB;
                worldB.linear = RotationMatrix(objectB.transform.rotation);
                worldB.translation = objectB.transform.position;
                if (MeshIntersectsMesh(*meshA, worldA, *meshB, worldB,
                                       &m_stats.triangleTests)) {
                    outcome = PairOutcome::Overlapping;
                } else {
                    bool contained = false;
                    if (meshA->closed && meshB->closed) {
                        const Vec3 pointA = TransformPoint(
                            worldA, meshA->positions[meshA->indices[0]]);
                        const Vec3 pointB = TransformPoint(
                            worldB, meshB->positions[meshB->indices[0]]);
                        contained = MeshContainsPoint(*meshB, worldB, pointA) ||
                            MeshContainsPoint(*meshA, worldA, pointB);
                    }
                    outcome = contained ? PairOutcome::Overlapping : PairOutcome::Separated;
                }
            }
        }
    }

    const CollisionCacheEntry filled{low, high, stampLow, stampHigh,
                                     static_cast<std::uint8_t>(mode),
                                     static_cast<std::uint8_t>(outcome)};
    if (entry != nullptr)
        *entry = filled;
    else if (hasInsertion)
        m_pairCache[insertion] = filled;
    return outcome;
}

bool EventRuntime::TestInside(const std::uint32_t first, const std::uint32_t second,
                              const std::uint8_t mode, TickContext& context, bool& invalid)
{
    invalid = false;
    Scene& scene = *context.scene;
    if (first >= scene.Objects().size() || second >= scene.Objects().size()) {
        invalid = true;
        return false;
    }
    const SceneObject& innerObject = scene.Objects()[first];
    const SceneObject& outerObject = scene.Objects()[second];
    if (innerObject.runtimeDead || outerObject.runtimeDead)
        return false; // a deleted object contains nothing (not invalid)
    if (innerObject.type == ObjectType::DirectionalLight ||
        outerObject.type == ObjectType::DirectionalLight) {
        invalid = true;
        return false;
    }
    const DerivedObject& inner =
        context.derived->Get(first, innerObject, context.bounds);
    const DerivedObject& outer =
        context.derived->Get(second, outerObject, context.bounds);
    if (!inner.valid || !outer.valid) {
        invalid = true;
        return false;
    }
    ++m_stats.aabbTests;
    if (mode == 0)
        return AabbContains(outer.minimum, outer.maximum, inner.minimum, inner.maximum);
    ++m_stats.obbTests;
    return ObbContains(outer.center, outer.halfExtents, outer.rotation, inner.center,
                       inner.halfExtents, inner.rotation);
}

namespace {

// Row-vector inverse rotation: value * rotation^T (rotation is orthonormal).
Vec3 InverseRotate(const Mat3& rotation, const Vec3& value)
{
    return {
        value.x * rotation.m[0][0] + value.y * rotation.m[0][1] + value.z * rotation.m[0][2],
        value.x * rotation.m[1][0] + value.y * rotation.m[1][1] + value.z * rotation.m[1][2],
        value.x * rotation.m[2][0] + value.y * rotation.m[2][1] + value.z * rotation.m[2][2],
    };
}

} // namespace

bool EventRuntime::TestHoverObject(const std::uint32_t objectIndex, TickContext& context,
                                   float& distance)
{
    distance = 0.0F;
    const MouseSnapshot& mouse = context.input->mouse;
    if (objectIndex == kNoObjectIndex || !mouse.hasRay)
        return false;
    Scene& scene = *context.scene;
    if (objectIndex >= scene.Objects().size())
        return false;
    const SceneObject& object = scene.Objects()[objectIndex];
    if (object.runtimeDead)
        return false;
    const DerivedObject& derived = context.derived->Get(objectIndex, object, context.bounds);
    if (!derived.valid)
        return false;
    const Vec3 origin{mouse.rayOrigin[0], mouse.rayOrigin[1], mouse.rayOrigin[2]};
    const Vec3 direction{mouse.rayDir[0], mouse.rayDir[1], mouse.rayDir[2]};
    ++m_stats.mousePickTests;
    // Broad phase: the world axis-aligned box rejects before any local math.
    float broadHit = 0.0F;
    if (!RayBox(origin, direction, derived.minimum, derived.maximum, broadHit)) {
        ++m_stats.mousePickBroadReject;
        return false;
    }
    // Narrow phase: the ray in the object's local shape space.
    const Transform& transform = object.transform;
    if (std::abs(transform.scale.x) < 1.0e-6F || std::abs(transform.scale.y) < 1.0e-6F ||
        std::abs(transform.scale.z) < 1.0e-6F)
        return false;
    Vec3 localOrigin = InverseRotate(
        derived.rotation, {origin.x - transform.position.x, origin.y - transform.position.y,
                           origin.z - transform.position.z});
    Vec3 localDirection = InverseRotate(derived.rotation, direction);
    localOrigin.x /= transform.scale.x;
    localOrigin.y /= transform.scale.y;
    localOrigin.z /= transform.scale.z;
    localDirection.x /= transform.scale.x;
    localDirection.y /= transform.scale.y;
    localDirection.z /= transform.scale.z;
    float localHit = 0.0F;
    Vec3 minimum{};
    Vec3 maximum{};
    bool hit = false;
    switch (object.type) {
    case ObjectType::Cube:
    case ObjectType::Plane:
    case ObjectType::Model:
        hit = LocalBounds(object, context.bounds, minimum, maximum) &&
            RayBox(localOrigin, localDirection, minimum, maximum, localHit);
        break;
    case ObjectType::Sphere:
        hit = RaySphere(localOrigin, localDirection, {0.0F, 0.0F, 0.0F}, 0.5F, localHit);
        break;
    case ObjectType::Cylinder:
        hit = RayCylinder(localOrigin, localDirection, localHit);
        break;
    case ObjectType::Capsule:
        hit = RayCapsule(localOrigin, localDirection, localHit);
        break;
    case ObjectType::DirectionalLight:
    case ObjectType::Count:
        return false;
    }
    if (!hit)
        return false;
    // Hit point back in world space; the distance is its projection on the
    // world direction (the local ray was denormalized by the scale).
    const Vec3 localPoint{localOrigin.x + localDirection.x * localHit,
                          localOrigin.y + localDirection.y * localHit,
                          localOrigin.z + localDirection.z * localHit};
    const Vec3 worldPoint =
        RotateVector(derived.rotation, {localPoint.x * transform.scale.x,
                                       localPoint.y * transform.scale.y,
                                       localPoint.z * transform.scale.z});
    const Vec3 offset{worldPoint.x + transform.position.x - origin.x,
                      worldPoint.y + transform.position.y - origin.y,
                      worldPoint.z + transform.position.z - origin.z};
    distance = offset.x * direction.x + offset.y * direction.y + offset.z * direction.z;
    return distance >= 0.0F;
}

std::uint32_t EventRuntime::HoverSlotFor(const std::uint32_t objectIndex) const
{
    for (std::size_t slot = 0; slot < m_hoverObjects.size(); ++slot) {
        if (m_hoverObjects[slot] == objectIndex)
            return static_cast<std::uint32_t>(slot);
    }
    return kNoObjectIndex;
}

bool EventRuntime::HoveredObject(const std::uint32_t objectIndex, const std::uint8_t mode) const
{
    if (objectIndex == kNoObjectIndex)
        return false;
    if (mode == 0)
        return m_topmostObject == objectIndex;
    const std::uint32_t slot = HoverSlotFor(objectIndex);
    return slot != kNoObjectIndex && m_hoverHits[slot] != 0;
}

void EventRuntime::UpdateMouseHover(TickContext& context)
{
    const MouseSnapshot& mouse = context.input->mouse;
    if (m_hoverFrame == mouse.frame)
        return; // once per frame: all ticks share the frame counter
    m_hoverFrame = mouse.frame;
    ++m_stats.mousePickFrames;
    const bool valid = mouse.inViewport && mouse.hasRay;
    for (std::size_t slot = 0; slot < m_hoverObjects.size(); ++slot) {
        float distance = 0.0F;
        const bool hit = valid && TestHoverObject(m_hoverObjects[slot], context, distance);
        m_hoverHits[slot] = hit ? 1 : 0;
        m_hoverDistances[slot] = distance;
    }
    m_topmostObject = kNoObjectIndex;
    m_topmostDistance = 0.0F;
    if (valid && (m_sheet.mouse.topMost || m_sheet.mouse.drag)) {
        for (std::uint32_t index = 0; index < context.scene->Objects().size(); ++index) {
            float distance = 0.0F;
            if (!TestHoverObject(index, context, distance))
                continue;
            if (m_topmostObject == kNoObjectIndex || distance < m_topmostDistance) {
                m_topmostObject = index;
                m_topmostDistance = distance;
            }
        }
    }
    if (!m_sheet.mouse.drag)
        return;
    const auto pressMask = mouse.pressedEdge;
    if (pressMask != 0 && m_topmostObject != kNoObjectIndex) {
        for (std::uint8_t bit = 0; bit < kMouseButtonCount; ++bit) {
            if ((pressMask & (1U << bit)) == 0)
                continue;
            m_dragObject = m_topmostObject;
            m_dragObjectId = context.scene->Objects()[m_topmostObject].id;
            m_dragButton = static_cast<MouseButton>(bit + 1);
            break;
        }
    }
    if (m_dragObject != kNoObjectIndex) {
        const bool buttonDown = (mouse.down & MouseButtonMask(m_dragButton)) != 0;
        const bool objectGone = m_dragObject >= context.scene->Objects().size() ||
            context.scene->Objects()[m_dragObject].id != m_dragObjectId;
        if (!buttonDown || objectGone) {
            m_dragObject = kNoObjectIndex;
            m_dragObjectId = 0;
            m_dragButton = MouseButton::None;
        }
    }
}

void EventRuntime::RollEdgeStates(TickContext& context)
{
    for (CollisionEdgeState& edge : m_edgeStates) {
        const CompiledCondition& condition = m_sheet.conditions[edge.condition];
        if (condition.opcode == ConditionOp::MouseOverStarted ||
            condition.opcode == ConditionOp::MouseOverEnded) {
            const std::uint8_t current = HoveredObject(condition.object, condition.mode) ? 1 : 0;
            edge.invalid = 0;
            // The first tick after Compile has no history: no spurious "started".
            edge.previous = edge.evaluated ? edge.current : current;
            edge.current = current;
            edge.evaluated = true;
            continue;
        }
        const PairOutcome outcome = TestOverlap(condition.object, condition.otherObject,
                                                condition.mode, context);
        const std::uint8_t current = outcome == PairOutcome::Overlapping ? 1 : 0;
        edge.invalid = outcome == PairOutcome::Invalid ? 1 : 0;
        // The first tick after Compile has no history: no spurious "started".
        edge.previous = edge.evaluated ? edge.current : current;
        edge.current = current;
        edge.evaluated = true;
    }
}

void EventRuntime::ReleaseRuntimeSlot(const std::uint32_t index)
{
    // Everything keyed by object index must not outlive the object identity.
    m_derived.Invalidate(index);
    for (const std::uint32_t tweenIndex : m_activeTweens) {
        MaterialTween& tween = m_tweens[tweenIndex];
        if (tween.object == index)
            DeactivateTween(tween);
    }
    if (index < m_objectTweens.size())
        m_objectTweens[index] = 0; // no live tween survives its object
    for (MaterialPromotion& promotion : m_promotions) {
        if (promotion.object == index)
            promotion.promoted = false;
    }
    if (m_dragObject == index) {
        m_dragObject = kNoObjectIndex;
        m_dragObjectId = 0;
        m_dragButton = MouseButton::None;
    }
    // The hover cache was computed with the slot's old identity.
    m_hoverFrame = 0xffffffffU;
}

void EventRuntime::DeleteRuntimeObject(Scene& scene, const std::uint32_t index)
{
    if (!scene.MarkRuntimeSlotDead(index))
        return;
    if (scene.Objects()[index].runtimeSource != kNoObjectIndex && m_runtimeInstances > 0)
        --m_runtimeInstances;
    ReleaseRuntimeSlot(index);
}

void EventRuntime::RunAction(const std::size_t actionIndex, const CompiledAction& action,
                             TickContext& context)
{
    // Created instances redirect this subtree: use the live target.
    const std::uint32_t resolvedObject = context.Resolve(action.object);
    // kNoObjectIndex is out of range, so a missing or stale target is dead.
    const bool objectGone = context.scene->IsRuntimeSlotDead(resolvedObject);
    if (action.opcode == ActionOp::CreateObject) {
        // The source is copied by value first: appending reallocates nothing
        // (reserved at Compile) but the reference would still be invalidated.
        const auto argument = [&](const std::size_t index) {
            return EvaluateValue(action.args + static_cast<std::uint32_t>(index), context);
        };
        const Vec3 position{argument(0), argument(1), argument(2)};
        if (objectGone) {
            // A deleted source cannot be copied.
            ReportSkipped(actionIndex, action, EventLogKind::UnsupportedWrite);
            return;
        }
        const SceneObject source = context.scene->Objects()[resolvedObject];
        if (source.type == ObjectType::DirectionalLight) {
            // Lights are scene places, not instances: never create one.
            ReportSkipped(actionIndex, action, EventLogKind::UnsupportedWrite);
            return;
        }
        if (!FiniteVec3(position)) {
            ReportSkipped(actionIndex, action, EventLogKind::NonFiniteResult);
            return;
        }
        // Same transform limit as every position write.
        if (std::abs(position.x) > kMaximumTransformValue ||
            std::abs(position.y) > kMaximumTransformValue ||
            std::abs(position.z) > kMaximumTransformValue) {
            ReportSkipped(actionIndex, action, EventLogKind::OutOfRange);
            return;
        }
        if (m_runtimeInstances >= kMaxRuntimeInstances) {
            ReportSkipped(actionIndex, action, EventLogKind::OutOfRange);
            return;
        }
        const std::size_t instance = context.scene->AppendRuntimeInstance(source, position,
                                                                          resolvedObject);
        ++m_runtimeInstances;
        if (m_objectTweens.size() < context.scene->Objects().size())
            m_objectTweens.resize(context.scene->Objects().size(), 0);
        // A reused slot starts a new identity: no cached bounds, tweens,
        // promotions, hover or drag may leak from its previous object.
        ReleaseRuntimeSlot(static_cast<std::uint32_t>(instance));
        // Redirect the compiled source index for the rest of this subtree;
        // the last creation wins.
        TickContext::Redirect* slot = nullptr;
        for (std::size_t entry = 0; entry < context.redirectCount; ++entry) {
            if (context.redirects[entry].untilEvent == context.currentSubtreeEnd &&
                context.redirects[entry].sourceIndex == action.object)
                slot = &context.redirects[entry];
        }
        if (slot == nullptr) {
            slot = context.redirectCount < context.redirects.size()
                ? &context.redirects[context.redirectCount++]
                : &context.redirects.back();
        }
        *slot = {action.object, static_cast<std::uint32_t>(instance),
                 context.scene->Objects()[instance].runtimeGeneration,
                 context.currentSubtreeEnd};
        return;
    }
    if (action.opcode == ActionOp::DeleteObject) {
        if (objectGone)
            return; // deleting twice (or a missing object) does nothing
        if (action.mode == 1) {
            // Every live instance created from this source; the source stays.
            for (std::uint32_t index = 0;
                 index < context.scene->Objects().size(); ++index) {
                if (context.scene->Objects()[index].runtimeDead ||
                    context.scene->Objects()[index].runtimeSource != resolvedObject)
                    continue;
                DeleteRuntimeObject(*context.scene, index);
            }
            return;
        }
        DeleteRuntimeObject(*context.scene, resolvedObject);
        return;
    }
    if (action.opcode == ActionOp::PreloadScene) {
        if (m_settings.preloader == nullptr) {
            ReportSkipped(actionIndex, action, EventLogKind::UnsupportedWrite);
            return;
        }
        if (!EvaluateString(action.stringValue, context, m_sceneNameBuffer)) {
            ReportSkipped(actionIndex, action, EventLogKind::InvalidWrite);
            return;
        }
        m_settings.preloader->RequestScene(m_sceneNameBuffer);
        return;
    }
    if (action.opcode == ActionOp::ChangeScene ||
        action.opcode == ActionOp::PauseSceneAndStart ||
        action.opcode == ActionOp::ReturnToPreviousScene) {
        // Record the request only: the scene stack applies it after this
        // tick ends, so the rest of the sheet still runs on this scene.
        // When several switch actions fire in one tick, the last one wins.
        if (action.opcode == ActionOp::ReturnToPreviousScene) {
            m_pendingSwitch = SceneSwitchRequest{SceneSwitchKind::Return, {}};
            return;
        }
        if (!EvaluateString(action.stringValue, context, m_sceneNameBuffer)) {
            ReportSkipped(actionIndex, action, EventLogKind::InvalidWrite);
            return;
        }
        m_pendingSwitch = SceneSwitchRequest{
            action.opcode == ActionOp::ChangeScene ? SceneSwitchKind::Change
                                                   : SceneSwitchKind::PauseAndStart,
            m_sceneNameBuffer, action.opcode == ActionOp::ChangeScene && action.mode == 1};
        return;
    }
    if (action.opcode == ActionOp::SetCursorMode) {
        // The last write of the frame wins; the editor applies it through
        // CursorLockPolicy (Alt, Pause, Stop and focus loss override it).
        m_requestedCursor = static_cast<CursorMode>(action.mode);
        return;
    }
    if (objectGone) {
        // A deleted object: the action is skipped (logged once).
        ReportSkipped(actionIndex, action, EventLogKind::InvalidWrite);
        return;
    }
    if (action.otherObject != kNoObjectIndex &&
        context.scene->IsRuntimeSlotDead(action.otherObject)) {
        // The other object was deleted: same as a missing reference.
        ReportSkipped(actionIndex, action, EventLogKind::InvalidWrite);
        return;
    }
    SceneObject& object = context.scene->Objects()[resolvedObject];
    const auto argument = [&](const std::size_t index) {
        return EvaluateValue(action.args + static_cast<std::uint32_t>(index), context);
    };
    const auto skip = [&](const EventLogKind kind) { ReportSkipped(actionIndex, action, kind); };
    const auto invalidate = [&]() { context.derived->Invalidate(resolvedObject); };

    switch (action.opcode) {
    case ActionOp::PreloadObject:
        if (m_settings.preloader == nullptr) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        m_settings.preloader->RequestObject(object);
        return;
    case ActionOp::SetLightColor: {
        // All-or-nothing: every channel must be finite before any write.
        const float red = argument(0);
        const float green = argument(1);
        const float blue = argument(2);
        if (!std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        const float boundedRed = SafeClamp(red, 0.0F, 1.0F);
        const float boundedGreen = SafeClamp(green, 0.0F, 1.0F);
        const float boundedBlue = SafeClamp(blue, 0.0F, 1.0F);
        if (boundedRed != red || boundedGreen != green || boundedBlue != blue)
            ++m_stats.clampedWrites;
        object.directionalLight.color = {boundedRed, boundedGreen, boundedBlue};
        return; // the light is not part of the object bounds
    }
    case ActionOp::SetLightEnabled:
    case ActionOp::SetLightShadowsEnabled: {
        bool& flag = action.opcode == ActionOp::SetLightEnabled
            ? object.directionalLight.enabled
            : object.directionalLight.shadowsEnabled;
        flag = action.mode == 2 ? !flag : action.mode == 1;
        return;
    }
    case ActionOp::SetLightShadowQuality: {
        const auto quality = static_cast<ShadowQuality>(action.mode);
        if (object.directionalLight.shadowQuality != quality)
            object.directionalLight.shadowQuality = quality;
        return;
    }
    case ActionOp::ObjectNumber: {
        const float value = argument(0);
        if (!std::isfinite(value)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        bool clamped = false;
        if (!WriteObjectProperty(object, action.property, action.modify, value,
                                 context.bounds, &clamped)) {
            if (action.modify == ModifyOp::Divide && !(std::abs(value) >= kDivisionEpsilon))
                skip(EventLogKind::DivideByZero);
            else if (!std::isfinite(value))
                skip(EventLogKind::NonFiniteResult);
            else if (std::abs(value) > kMaximumTransformValue)
                skip(EventLogKind::OutOfRange);
            else if (action.property == ObjectProperty::Width ||
                     action.property == ObjectProperty::Height ||
                     action.property == ObjectProperty::Depth ||
                     action.property == ObjectProperty::Scale ||
                     action.property == ObjectProperty::ScaleX ||
                     action.property == ObjectProperty::ScaleY ||
                     action.property == ObjectProperty::ScaleZ)
                skip(EventLogKind::InvalidWrite);
            else
                skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (clamped)
            ++m_stats.clampedWrites;
        // Light numbers do not move the object: the derived bounds stay valid.
        if (!IsLightProperty(action.property))
            invalidate();
        break;
    }
    case ActionOp::SetPosition: {
        const Vec3 position{argument(0), argument(1), argument(2)};
        if (!FiniteVec3(position)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        if (!CheckedWrite(object.transform.position, position)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::SetCenterPosition: {
        const Vec3 target{argument(0), argument(1), argument(2)};
        if (!FiniteVec3(target)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        const DerivedObject& derived = context.derived->Get(resolvedObject, object,
                                                            context.bounds);
        if (!derived.valid) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const Vec3 newPosition{
            object.transform.position.x + (target.x - derived.center.x),
            object.transform.position.y + (target.y - derived.center.y),
            object.transform.position.z + (target.z - derived.center.z),
        };
        if (!CheckedWrite(object.transform.position, newPosition)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::SetSize: {
        const Vec3 size{argument(0), argument(1), argument(2)};
        if (!FiniteVec3(size)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        // Size writes only touch the scale, so a failed multi-axis write is
        // undone by restoring it - no SceneObject copy (that allocates).
        const Vec3 savedScale = object.transform.scale;
        if (!WriteObjectProperty(object, ObjectProperty::Width, ModifyOp::Set, size.x,
                                 context.bounds) ||
            !WriteObjectProperty(object, ObjectProperty::Height, ModifyOp::Set, size.y,
                                 context.bounds) ||
            !WriteObjectProperty(object, ObjectProperty::Depth, ModifyOp::Set, size.z,
                                 context.bounds)) {
            object.transform.scale = savedScale;
            skip(EventLogKind::InvalidWrite);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::SetScale: {
        const Vec3 scale{argument(0), argument(1), argument(2)};
        if (!FiniteVec3(scale)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        if (std::abs(scale.x) < kMinimumScale || std::abs(scale.y) < kMinimumScale ||
            std::abs(scale.z) < kMinimumScale) {
            skip(EventLogKind::InvalidWrite);
            return;
        }
        if (!CheckedWrite(object.transform.scale, scale)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::PutAroundObject: {
        const float distance = argument(0);
        const float azimuth = argument(1);
        const float elevation = argument(2);
        if (!std::isfinite(distance) || !std::isfinite(azimuth) || !std::isfinite(elevation)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        const SceneObject& other = context.scene->Objects()[action.otherObject];
        const DerivedObject& otherBounds = context.derived->Get(action.otherObject, other,
                                                                context.bounds);
        const DerivedObject& selfBounds = context.derived->Get(resolvedObject, object,
                                                               context.bounds);
        if (!otherBounds.valid || !selfBounds.valid) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const Vec3 direction = DirectionFromAzimuthElevation(azimuth, elevation);
        const Vec3 target{
            otherBounds.center.x + direction.x * distance,
            otherBounds.center.y + direction.y * distance,
            otherBounds.center.z + direction.z * distance,
        };
        const Vec3 newPosition{
            object.transform.position.x + (target.x - selfBounds.center.x),
            object.transform.position.y + (target.y - selfBounds.center.y),
            object.transform.position.z + (target.z - selfBounds.center.z),
        };
        if (!CheckedWrite(object.transform.position, newPosition)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::PutAroundPosition: {
        const Vec3 base{argument(0), argument(1), argument(2)};
        const float distance = argument(3);
        const float azimuth = argument(4);
        const float elevation = argument(5);
        if (!FiniteVec3(base) || !std::isfinite(distance) || !std::isfinite(azimuth) ||
            !std::isfinite(elevation)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        const DerivedObject& selfBounds = context.derived->Get(resolvedObject, object,
                                                               context.bounds);
        if (!selfBounds.valid) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const Vec3 direction = DirectionFromAzimuthElevation(azimuth, elevation);
        const Vec3 target{
            base.x + direction.x * distance,
            base.y + direction.y * distance,
            base.z + direction.z * distance,
        };
        const Vec3 newPosition{
            object.transform.position.x + (target.x - selfBounds.center.x),
            object.transform.position.y + (target.y - selfBounds.center.y),
            object.transform.position.z + (target.z - selfBounds.center.z),
        };
        if (!CheckedWrite(object.transform.position, newPosition)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::SeparateObjects: {
        const SceneObject& other = context.scene->Objects()[action.otherObject];
        const DerivedObject& selfBounds = context.derived->Get(resolvedObject, object,
                                                               context.bounds);
        const DerivedObject& otherBounds = context.derived->Get(action.otherObject, other,
                                                                context.bounds);
        if (!selfBounds.valid || !otherBounds.valid) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const Vec3 overlap{
            selfBounds.halfExtents.x + otherBounds.halfExtents.x -
                std::abs(selfBounds.center.x - otherBounds.center.x),
            selfBounds.halfExtents.y + otherBounds.halfExtents.y -
                std::abs(selfBounds.center.y - otherBounds.center.y),
            selfBounds.halfExtents.z + otherBounds.halfExtents.z -
                std::abs(selfBounds.center.z - otherBounds.center.z),
        };
        if (overlap.x <= 0.0F || overlap.y <= 0.0F || overlap.z <= 0.0F)
            break; // not overlapping: nothing to separate
        float penetration = overlap.x;
        int axis = 0;
        if (overlap.y < penetration) {
            penetration = overlap.y;
            axis = 1;
        }
        if (overlap.z < penetration) {
            penetration = overlap.z;
            axis = 2;
        }
        float direction = 0.0F;
        if (axis == 0)
            direction = selfBounds.center.x < otherBounds.center.x ? -1.0F : 1.0F;
        else if (axis == 1)
            direction = selfBounds.center.y < otherBounds.center.y ? -1.0F : 1.0F;
        else
            direction = selfBounds.center.z < otherBounds.center.z ? -1.0F : 1.0F;
        Vec3 newPosition = object.transform.position;
        if (axis == 0)
            newPosition.x += direction * penetration;
        else if (axis == 1)
            newPosition.y += direction * penetration;
        else
            newPosition.z += direction * penetration;
        if (!CheckedWrite(object.transform.position, newPosition)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::MoveLocal: {
        const float distance = argument(0);
        if (!std::isfinite(distance)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        const DerivedObject& selfBounds = context.derived->Get(resolvedObject, object,
                                                               context.bounds);
        Vec3 axis{1.0F, 0.0F, 0.0F};
        if (action.localAxis == 1) axis = {0.0F, 1.0F, 0.0F};
        else if (action.localAxis == 2) axis = {0.0F, 0.0F, 1.0F};
        const Vec3 worldAxis = RotateVector(selfBounds.rotation, axis);
        const Vec3 newPosition{
            object.transform.position.x + worldAxis.x * distance,
            object.transform.position.y + worldAxis.y * distance,
            object.transform.position.z + worldAxis.z * distance,
        };
        if (!CheckedWrite(object.transform.position, newPosition)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::SetRotation: {
        const Vec3 rotation{WrapDegrees180(argument(0)), WrapDegrees180(argument(1)),
                            WrapDegrees180(argument(2))};
        if (!FiniteVec3(rotation)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        if (!CheckedWrite(object.transform.rotation, rotation)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::RotateLocal:
    case ActionOp::RotateWorld: {
        const float degrees = argument(0);
        if (!std::isfinite(degrees)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        const Mat3 current = RotationMatrix(object.transform.rotation);
        const Mat3 delta = AxisRotation(action.localAxis, degrees);
        const Mat3 combined = action.opcode == ActionOp::RotateLocal
            ? Multiply(delta, current)
            : Multiply(current, delta);
        if (!CheckedWrite(object.transform.rotation, EulerFromMatrix(combined))) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::MatchRotation: {
        const SceneObject& other = context.scene->Objects()[action.otherObject];
        const Vec3 rotation{WrapDegrees180(other.transform.rotation.x),
                            WrapDegrees180(other.transform.rotation.y),
                            WrapDegrees180(other.transform.rotation.z)};
        if (!CheckedWrite(object.transform.rotation, rotation)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::LookAtObject: {
        const SceneObject& other = context.scene->Objects()[action.otherObject];
        const DerivedObject& selfBounds = context.derived->Get(resolvedObject, object,
                                                               context.bounds);
        const DerivedObject& otherBounds = context.derived->Get(action.otherObject, other,
                                                                context.bounds);
        if (!selfBounds.valid || !otherBounds.valid) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const Vec3 direction{otherBounds.center.x - selfBounds.center.x,
                             otherBounds.center.y - selfBounds.center.y,
                             otherBounds.center.z - selfBounds.center.z};
        Vec3 euler{};
        if (!LookAtEuler(direction, object.transform.rotation.y, euler)) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (!CheckedWrite(object.transform.rotation, euler)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::LookAtPosition: {
        const Vec3 target{argument(0), argument(1), argument(2)};
        if (!FiniteVec3(target)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        const DerivedObject& selfBounds = context.derived->Get(resolvedObject, object,
                                                               context.bounds);
        if (!selfBounds.valid) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const Vec3 direction{target.x - selfBounds.center.x, target.y - selfBounds.center.y,
                             target.z - selfBounds.center.z};
        Vec3 euler{};
        if (!LookAtEuler(direction, object.transform.rotation.y, euler)) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (!CheckedWrite(object.transform.rotation, euler)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::RotateTowardAngle: {
        const float target = argument(0);
        const float step = argument(1);
        if (!std::isfinite(target) || !std::isfinite(step)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        float& angle = action.localAxis == 1 ? object.transform.rotation.y
            : action.localAxis == 2         ? object.transform.rotation.z
                                            : object.transform.rotation.x;
        if (!CheckedWrite(angle, MoveTowardAngle(angle, target, step))) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        invalidate();
        break;
    }
    case ActionOp::SetMaterialNumber: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr || property->number == nullptr) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const float value = argument(0);
        if (!std::isfinite(value)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        if (action.modify == ModifyOp::Divide && !(std::abs(value) >= kDivisionEpsilon)) {
            skip(EventLogKind::DivideByZero);
            return;
        }
        const bool separateMapScalar =
            property->id == "roughness" || property->id == "metallic";
        const bool opacity = property->id == "opacity";
        bool wrote = false;
        bool clamped = false;
        bool mapBlocked = false;
        bool nonFinite = false;
        const bool ok = ForEachMaterialSlot(
            object, action.slot, [&](Material& material, const std::uint8_t actualSlot) {
                if (separateMapScalar && (!material.roughnessMap.empty() ||
                                          !material.metallicMap.empty() ||
                                          !material.aoMap.empty())) {
                    mapBlocked = true;
                    return;
                }
                const float current = material.*property->number;
                float result = ApplyModify(current, action.modify, value);
                if (!std::isfinite(result)) {
                    nonFinite = true;
                    return;
                }
                if (result < property->minimum || result > property->maximum) {
                    result = SafeClamp(result, property->minimum, property->maximum);
                    clamped = true;
                }
                // An instant write cancels any tween on the same target.
                CancelTween(resolvedObject, actualSlot, action.materialProperty);
                if (result == current)
                    return; // no-op write
                material.*property->number = result;
                if (opacity)
                    PromoteOpacity(resolvedObject, actualSlot, material);
                wrote = true;
            });
        if (!ok) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (mapBlocked) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (nonFinite) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        if (wrote)
            ++m_stats.materialWrites;
        else
            ++m_stats.skippedWrites;
        if (clamped) {
            ++m_stats.clampedWrites;
            skip(EventLogKind::OutOfRange);
        }
        return;
    }
    case ActionOp::SetMaterialColor: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr || property->color == nullptr) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const Vec3 value{argument(0), argument(1), argument(2)};
        if (!FiniteVec3(value)) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        if (action.modify == ModifyOp::Divide &&
            (!(std::abs(value.x) >= kDivisionEpsilon) ||
             !(std::abs(value.y) >= kDivisionEpsilon) ||
             !(std::abs(value.z) >= kDivisionEpsilon))) {
            skip(EventLogKind::DivideByZero);
            return;
        }
        bool wrote = false;
        bool clamped = false;
        bool nonFinite = false;
        const bool ok = ForEachMaterialSlot(
            object, action.slot, [&](Material& material, const std::uint8_t actualSlot) {
                const Vec3 current = material.*property->color;
                const Vec3 result{ApplyModify(current.x, action.modify, value.x),
                                  ApplyModify(current.y, action.modify, value.y),
                                  ApplyModify(current.z, action.modify, value.z)};
                if (!FiniteVec3(result)) {
                    nonFinite = true;
                    return;
                }
                const Vec3 bounded{SafeClamp(result.x, property->minimum, property->maximum),
                                   SafeClamp(result.y, property->minimum, property->maximum),
                                   SafeClamp(result.z, property->minimum, property->maximum)};
                if (bounded.x != result.x || bounded.y != result.y || bounded.z != result.z)
                    clamped = true;
                CancelTween(resolvedObject, actualSlot, action.materialProperty);
                if (bounded.x == current.x && bounded.y == current.y &&
                    bounded.z == current.z)
                    return;
                material.*property->color = bounded;
                wrote = true;
            });
        if (!ok) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (nonFinite) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        if (wrote)
            ++m_stats.materialWrites;
        else
            ++m_stats.skippedWrites;
        if (clamped) {
            ++m_stats.clampedWrites;
            skip(EventLogKind::OutOfRange);
        }
        return;
    }
    case ActionOp::SetMaterialChoice: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (property->target == MaterialTarget::Object) {
            bool& flag = object.*property->objectBoolean;
            const bool target = action.mode != 0;
            if (flag == target) {
                ++m_stats.skippedWrites;
                return;
            }
            flag = target;
            ++m_stats.materialWrites;
            return;
        }
        // A row from a hand-edited file may hold an impossible mode: never
        // write a material value the serializer would reject.
        if (!MaterialChoiceModeValid(*property, action.mode)) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const int value = MaterialChoiceValue(*property, action.mode);
        bool wrote = false;
        const bool ok = ForEachMaterialSlot(
            object, action.slot, [&](Material& material, const std::uint8_t actualSlot) {
                CancelTween(resolvedObject, actualSlot, action.materialProperty);
                if (property->type == MaterialPropertyType::Bool) {
                    bool& flag = material.*property->boolean;
                    const bool target = value != 0;
                    if (flag == target)
                        return;
                    flag = target;
                } else {
                    if (property->intGetter(material) == value)
                        return;
                    property->intSetter(material, value);
                }
                if (property->id == "surfaceType")
                    ClearPromotion(resolvedObject, actualSlot);
                wrote = true;
            });
        if (!ok) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (wrote)
            ++m_stats.materialWrites;
        else
            ++m_stats.skippedWrites;
        return;
    }
    case ActionOp::ResetMaterialProperty: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (action.materialProperty != 0 && property == nullptr) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        bool changed = false;
        for (std::uint32_t index = action.resetBegin;
             index < action.resetBegin + action.resetCount; ++index) {
            const MaterialResetSnapshot& snapshot = m_resetSnapshots[index];
            if (snapshot.objectLevel) {
                if (property == nullptr || property->id == "castShadow") {
                    if (object.castShadow != snapshot.castShadow) {
                        object.castShadow = snapshot.castShadow;
                        changed = true;
                    }
                }
                if (property == nullptr || property->id == "receiveShadow") {
                    if (object.receiveShadow != snapshot.receiveShadow) {
                        object.receiveShadow = snapshot.receiveShadow;
                        changed = true;
                    }
                }
                continue;
            }
            Material* material = MaterialForSlot(object, snapshot.slot);
            if (material == nullptr)
                continue;
            if (property == nullptr) {
                const std::span<const MaterialPropertyInfo> properties = MaterialProperties();
                for (std::size_t index = 0; index < properties.size(); ++index) {
                    const MaterialPropertyInfo& info = properties[index];
                    if (info.target != MaterialTarget::Material)
                        continue;
                    changed =
                        RestoreMaterialProperty(*material, info, snapshot.material) || changed;
                    if (info.type != MaterialPropertyType::Texture)
                        continue;
                    MaterialTextureState* state = FindTextureState(
                        resolvedObject, snapshot.slot, static_cast<std::uint16_t>(index + 1));
                    if (state == nullptr)
                        continue;
                    const std::string& path = material->*info.texture;
                    state->hash = MaterialTextureHash(path);
                    state->empty = path.empty();
                }
                // Cancel every tween on the restored slot.
                for (const std::uint32_t tweenIndex : m_activeTweens) {
                    MaterialTween& tween = m_tweens[tweenIndex];
                    if (tween.object == resolvedObject && tween.slot == snapshot.slot)
                        DeactivateTween(tween);
                }
                RestorePromotion(resolvedObject, snapshot.slot, *material);
            } else if (property->target == MaterialTarget::Material) {
                changed =
                    RestoreMaterialProperty(*material, *property, snapshot.material) || changed;
                CancelTween(resolvedObject, snapshot.slot, action.materialProperty);
                if (property->id == "opacity" || property->id == "surfaceType")
                    RestorePromotion(resolvedObject, snapshot.slot, *material);
                if (property->type == MaterialPropertyType::Texture) {
                    MaterialTextureState* state = FindTextureState(
                        resolvedObject, snapshot.slot, action.materialProperty);
                    if (state != nullptr) {
                        const std::string& path = material->*property->texture;
                        state->hash = MaterialTextureHash(path);
                        state->empty = path.empty();
                    }
                }
            }
        }
        if (changed)
            ++m_stats.resets;
        else
            ++m_stats.skippedWrites;
        return;
    }
    case ActionOp::TweenMaterialNumber:
    case ActionOp::TweenMaterialColor: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        const bool color = action.opcode == ActionOp::TweenMaterialColor;
        float target[3] = {argument(0), 0.0F, 0.0F};
        if (color) {
            target[1] = argument(1);
            target[2] = argument(2);
        }
        const float duration = argument(color ? 3 : 1);
        bool finite = std::isfinite(target[0]) && std::isfinite(duration);
        if (color)
            finite = finite && std::isfinite(target[1]) && std::isfinite(target[2]);
        if (!finite) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        bool wrote = false;
        bool clamped = false;
        bool nonFinite = false;
        const bool ok = ForEachMaterialSlot(
            object, action.slot, [&](Material& material, const std::uint8_t actualSlot) {
                MaterialTween* tween =
                    FindTween(resolvedObject, actualSlot, action.materialProperty);
                if (tween == nullptr)
                    return;
                float bounded[3] = {};
                const std::size_t channels = color ? 3 : 1;
                for (std::size_t channel = 0; channel < channels; ++channel) {
                    bounded[channel] =
                        SafeClamp(target[channel], property->minimum, property->maximum);
                    if (bounded[channel] != target[channel])
                        clamped = true;
                }
                if (tween->active && tween->target[0] == bounded[0] &&
                    (!color || (tween->target[1] == bounded[1] &&
                                tween->target[2] == bounded[2])))
                    return; // idempotent re-trigger: keep the running tween
                if (property->type == MaterialPropertyType::Number) {
                    tween->start[0] = material.*property->number;
                } else {
                    const Vec3 current = material.*(property->color);
                    tween->start[0] = current.x;
                    tween->start[1] = current.y;
                    tween->start[2] = current.z;
                }
                if (!std::isfinite(tween->start[0]) ||
                    (color && (!std::isfinite(tween->start[1]) ||
                               !std::isfinite(tween->start[2])))) {
                    nonFinite = true;
                    return;
                }
                const bool same = !color
                    ? tween->start[0] == bounded[0]
                    : (tween->start[0] == bounded[0] && tween->start[1] == bounded[1] &&
                       tween->start[2] == bounded[2]);
                if (!tween->active && same)
                    return; // nothing to animate
                for (std::size_t channel = 0; channel < channels; ++channel)
                    tween->target[channel] = bounded[channel];
                tween->elapsed = 0.0F;
                tween->duration = duration;
                tween->easing = action.mode;
                if (duration > 0.0F) {
                    ActivateTween(*tween);
                } else {
                    // A zero or negative duration snaps to the target now.
                    if (property->type == MaterialPropertyType::Number) {
                        material.*property->number = bounded[0];
                        if (property->id == "opacity")
                            PromoteOpacity(resolvedObject, actualSlot, material);
                    } else {
                        Vec3& colorValue = material.*(property->color);
                        colorValue = {bounded[0], bounded[1], bounded[2]};
                    }
                    DeactivateTween(*tween);
                }
                wrote = true;
            });
        if (!ok) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (nonFinite) {
            skip(EventLogKind::NonFiniteResult);
            return;
        }
        if (wrote)
            ++m_stats.materialWrites;
        else
            ++m_stats.skippedWrites;
        if (clamped) {
            ++m_stats.clampedWrites;
            skip(EventLogKind::OutOfRange);
        }
        return;
    }
    case ActionOp::SetMaterialTexture: {
        const MaterialPropertyInfo* property = MaterialPropertyAt(action.materialProperty);
        if (property == nullptr || property->texture == nullptr) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        bool wrote = false;
        const bool ok = ForEachMaterialSlot(
            object, action.slot, [&](Material& material, const std::uint8_t actualSlot) {
                MaterialTextureState* state =
                    FindTextureState(resolvedObject, actualSlot, action.materialProperty);
                if (state == nullptr || state->hash == action.textHash)
                    return; // no-op swap
                // Capacity was reserved at Compile: assign never allocates.
                (material.*property->texture).assign(action.text);
                state->hash = action.textHash;
                state->empty = action.text.empty();
                wrote = true;
            });
        if (!ok) {
            skip(EventLogKind::UnsupportedWrite);
            return;
        }
        if (wrote) {
            ++m_stats.materialWrites;
            ++m_stats.textureSwaps;
        } else {
            ++m_stats.skippedWrites;
        }
        return;
    }
    default: break;
    }
}

void EventRuntime::Tick(Scene& scene, const float fixedDelta, const InputSnapshot& input)
{
    if (!m_running)
        return;
    if (scene.StructureRevision() != m_sheet.sceneRevision)
        Compile(scene);
    m_elapsed += static_cast<double>(fixedDelta);
    ++m_tickCount;
    m_resumedThisTick = m_resumedPending;
    m_resumedPending = false;
    m_sceneResumedThisTick = m_sceneResumedPending;
    m_sceneResumedPending = false;
    // Install a bounded number of finished preload reads before the sheet
    // reads their progress this tick.
    if (m_settings.preloader != nullptr)
        m_settings.preloader->Pump(kPreloadInstallsPerTick);
    if (m_sheet.events.empty())
        return;
    if (m_debugTrace)
        m_firedEvents.clear();
    TickContext context;
    context.scene = &scene;
    context.derived = &m_derived;
    context.bounds = m_settings.bounds;
    context.input = &input;
    context.environment.timeDelta = fixedDelta;
    context.environment.timeElapsed = static_cast<float>(m_elapsed);
    context.environment.tickCount = m_tickCount;
    context.environment.randomState = &m_randomState;
    context.environment.mouse = &input.mouse;
    context.environment.readObject = ReadObjectThunk;
    context.environment.objectContext = &context;
    context.environment.readScene = ReadSceneThunk;
    context.environment.sceneContext = &context;
    context.preloader = m_settings.preloader;
    context.sceneQueryNames = &m_sheet.sceneQueryNames;
    m_meshPairsThisTick = 0;
    if (m_sheet.mouse.objectPick)
        UpdateMouseHover(context);
    if (!m_edgeStates.empty())
        RollEdgeStates(context);
    UpdateMaterialTweens(scene, fixedDelta);
    for (std::size_t eventIndex = 0; eventIndex < m_sheet.events.size();) {
        const CompiledEvent& event = m_sheet.events[eventIndex];
        // A redirect only lasts for the subtree that created it.
        while (context.redirectCount > 0 &&
               context.redirects[context.redirectCount - 1].untilEvent <= eventIndex)
            --context.redirectCount;
        context.currentSubtreeEnd = event.subtreeEnd;
        bool passed = true;
        const std::size_t conditionsEnd = event.conditionBegin + event.conditionCount;
        std::size_t conditionIndex = event.conditionBegin;
        while (conditionIndex < conditionsEnd) {
            // Top-level rows are ANDed one subtree at a time; an event
            // passes only when every root is True (False and Invalid fail).
            const CompiledCondition& root = m_sheet.conditions[conditionIndex];
            if (root.subtreeEnd <= conditionIndex || root.subtreeEnd > conditionsEnd ||
                EvaluateConditionTree(conditionIndex, context) !=
                    ConditionOutcome::True) {
                passed = false;
                break;
            }
            conditionIndex = root.subtreeEnd;
        }
        if (!passed) {
            // The subtree of a failed event never runs.
            eventIndex = (std::max)(static_cast<std::size_t>(event.subtreeEnd),
                                    eventIndex + 1);
            continue;
        }
        if (m_debugTrace)
            m_firedEvents.push_back(event.sourceId);
        for (std::uint16_t index = 0; index < event.actionCount; ++index) {
            const std::size_t actionIndex = event.actionBegin + index;
            RunAction(actionIndex, m_sheet.actions[actionIndex], context);
        }
        ++eventIndex;
    }
}

} // namespace eg
