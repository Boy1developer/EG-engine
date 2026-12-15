#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/EventSheet.hpp>
#include <eg/engine/Scene.hpp>

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

void Check(const bool condition, const std::string_view message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void TestEnumNames()
{
    for (std::size_t index = 0; index < static_cast<std::size_t>(eg::CompareOp::Count); ++index) {
        const auto value = static_cast<eg::CompareOp>(index);
        Check(eg::CompareOpFromString(eg::ToString(value)) == value,
              "every compare op round trips through its stable name");
    }
    for (std::size_t index = 0; index < static_cast<std::size_t>(eg::ModifyOp::Count); ++index) {
        const auto value = static_cast<eg::ModifyOp>(index);
        Check(eg::ModifyOpFromString(eg::ToString(value)) == value,
              "every modify op round trips through its stable name");
    }
    for (std::size_t index = 0; index < static_cast<std::size_t>(eg::ObjectProperty::Count);
         ++index) {
        const auto value = static_cast<eg::ObjectProperty>(index);
        Check(eg::ObjectPropertyFromString(eg::ToString(value)) == value,
              "every object property round trips through its stable name");
    }
    for (std::size_t index = 0; index < static_cast<std::size_t>(eg::ConditionKind::Count);
         ++index) {
        const auto value = static_cast<eg::ConditionKind>(index);
        Check(eg::ConditionKindFromString(eg::ToString(value)) == value,
              "every condition kind round trips through its stable name");
    }
    for (std::size_t index = 0; index < static_cast<std::size_t>(eg::ActionKind::Count);
         ++index) {
        const auto value = static_cast<eg::ActionKind>(index);
        Check(eg::ActionKindFromString(eg::ToString(value)) == value,
              "every action kind round trips through its stable name");
    }

    Check(eg::ToString(eg::CompareOp::LessEqual) == "<=", "compare ops use their symbol form");
    Check(eg::ToString(eg::ModifyOp::Multiply) == "*", "modify ops use their symbol form");
    Check(eg::ToString(eg::ObjectProperty::PositionY) == "position_y",
          "object properties use lowercase snake names");
    Check(!eg::ConditionKindFromString("not_a_kind").has_value(),
          "unknown condition kinds are rejected");
    Check(!eg::ObjectPropertyFromString("PositionY").has_value(),
          "enum names are case-sensitive in the file format");
}

void TestIdsAreUniqueAndNeverReused()
{
    eg::EventSheet sheet;
    Check(sheet.events.empty() && sheet.nextId == 1, "a new sheet is empty and ids start at 1");

    eg::Event* first = sheet.AddEvent();
    Check(first != nullptr, "the first event is added");
    const std::uint64_t firstEventId = first->id;
    eg::Event* second = sheet.AddEvent();
    Check(second != nullptr, "the second event is added");
    Check(firstEventId != second->id, "event ids are unique");
    const std::uint64_t secondEventId = second->id;

    eg::Condition* condition = sheet.AddCondition(firstEventId);
    eg::Action* action = sheet.AddAction(firstEventId);
    Check(condition != nullptr && action != nullptr, "conditions and actions are added");
    const std::uint64_t conditionId = condition->id;
    const std::uint64_t actionId = action->id;
    Check(conditionId != actionId && conditionId != firstEventId,
          "row ids share one unique sequence with event ids");

    Check(sheet.RemoveEvent(firstEventId), "removing an event succeeds");
    Check(!sheet.RemoveEvent(firstEventId), "removing it twice fails");

    eg::Event* third = sheet.AddEvent();
    Check(third != nullptr, "a new event can be added after removals");
    Check(third->id != firstEventId && third->id != secondEventId && third->id != conditionId &&
              third->id != actionId,
          "ids are never reused after removal");
}

void TestRowsAndDuplicates()
{
    eg::EventSheet sheet;
    eg::Event* source = sheet.AddEvent();
    Check(source != nullptr, "source event is added");
    const std::uint64_t sourceId = source->id;

    eg::Condition* condition = sheet.AddCondition(sourceId);
    condition->kind = eg::ConditionKind::KeyPressed;
    condition->key = eg::KeyCode::W;
    condition->value = "5";
    const std::uint64_t conditionId = condition->id;
    eg::Action* action = sheet.AddAction(sourceId);
    action->kind = eg::ActionKind::SetPosition;
    action->args = {"1", "2", "3"};
    const std::uint64_t actionId = action->id;

    eg::Event* duplicate = sheet.DuplicateEvent(sourceId);
    Check(duplicate != nullptr, "duplicating an event succeeds");
    Check(duplicate->id != sourceId, "the duplicated event gets a fresh id");
    Check(duplicate->conditions.size() == 1 && duplicate->actions.size() == 1,
          "the duplicated event keeps its rows");
    Check(duplicate->conditions[0].id != conditionId,
          "duplicated conditions get fresh ids");
    Check(duplicate->actions[0].id != actionId, "duplicated actions get fresh ids");
    Check(duplicate->conditions[0].kind == eg::ConditionKind::KeyPressed &&
              duplicate->conditions[0].key == eg::KeyCode::W &&
              duplicate->conditions[0].value == "5",
          "the duplicated condition keeps its content");
    Check(duplicate->actions[0].kind == eg::ActionKind::SetPosition &&
              duplicate->actions[0].args == std::vector<std::string>{"1", "2", "3"},
          "the duplicated action keeps its content");

    eg::Condition* duplicateCondition = sheet.DuplicateCondition(sourceId, conditionId);
    Check(duplicateCondition != nullptr && duplicateCondition->id != conditionId,
          "duplicating a condition gives it a fresh id");
    eg::Action* duplicateAction = sheet.DuplicateAction(sourceId, actionId);
    Check(duplicateAction != nullptr && duplicateAction->id != actionId,
          "duplicating an action gives it a fresh id");
    Check(sheet.FindEvent(sourceId)->conditions.size() == 2,
          "duplicated rows stay inside their event");

    Check(sheet.RemoveCondition(sourceId, conditionId), "removing a condition succeeds");
    Check(!sheet.RemoveCondition(sourceId, conditionId), "removing it twice fails");
    Check(sheet.RemoveAction(sourceId, actionId), "removing an action succeeds");
}

void TestRowOrder()
{
    eg::EventSheet sheet;
    eg::Event* first = sheet.AddEvent();
    const std::uint64_t firstId = first->id;
    eg::Event* second = sheet.AddEvent();
    const std::uint64_t secondId = second->id;

    Check(sheet.MoveEvent(secondId, -1), "an event moves up");
    Check(sheet.events[0].id == secondId && sheet.events[1].id == firstId,
          "moving up swaps the order");
    Check(!sheet.MoveEvent(secondId, -1), "moving past the top fails");
    Check(sheet.MoveEvent(secondId, 1), "an event moves down");
    Check(sheet.events[0].id == firstId && sheet.events[1].id == secondId,
          "moving down restores the order");

    const std::uint64_t conditionA = sheet.AddCondition(firstId)->id;
    const std::uint64_t conditionB = sheet.AddCondition(firstId)->id;
    Check(sheet.MoveCondition(firstId, conditionB, -1), "a condition moves up");
    Check(sheet.FindEvent(firstId)->conditions[0].id == conditionB,
          "conditions keep the requested order");
    Check(sheet.FindEvent(firstId)->conditions[1].id == conditionA,
          "the other condition shifts down");
}

void TestSceneOwnsSheet()
{
    eg::Scene scene;
    Check(scene.Events().events.empty(), "a new scene has an empty event sheet");

    scene.AddObject(eg::ObjectType::Cube);
    eg::Event* event = scene.Events().AddEvent();
    Check(event != nullptr, "the scene's sheet accepts events");
    const std::uint64_t eventId = event->id;
    scene.Events().AddCondition(eventId)->kind = eg::ConditionKind::KeyJustPressed;

    eg::Scene copy = scene;
    Check(copy.Events() == scene.Events(), "copying a scene copies its event sheet");

    copy.Events().AddEvent();
    Check(scene.Events().events.size() == 1,
          "editing the copy leaves the original sheet untouched");
    Check(copy.Events().events.size() == 2, "the copy's sheet grew");
    Check(copy.Events().events[0].conditions[0].kind == eg::ConditionKind::KeyJustPressed,
          "the copied sheet keeps the row content");

    eg::EventSheet replacement;
    replacement.AddEvent();
    scene.SetEventSheet(replacement);
    Check(scene.Events() == replacement, "the scene sheet can be replaced wholesale");
}

void TestStructureRevision()
{
    eg::Scene scene;
    const std::uint64_t initial = scene.StructureRevision();
    const std::uint64_t cube = scene.AddObject(eg::ObjectType::Cube).id;
    Check(scene.StructureRevision() > initial, "adding an object bumps the structure revision");

    std::uint64_t revision = scene.StructureRevision();
    Check(scene.FindObject(cube) != nullptr && scene.StructureRevision() == revision,
          "lookups do not bump the revision");

    const std::uint64_t sphere = scene.AddObject(eg::ObjectType::Sphere).id;
    revision = scene.StructureRevision();
    Check(scene.SetParent(sphere, cube) && scene.StructureRevision() > revision,
          "reparenting bumps the revision");
    revision = scene.StructureRevision();
    Check(scene.DuplicateObject(cube) != 0 && scene.StructureRevision() > revision,
          "duplicating bumps the revision");
    revision = scene.StructureRevision();
    Check(scene.RemoveObject(cube) && scene.StructureRevision() > revision,
          "removing bumps the revision");

    revision = scene.StructureRevision();
    std::vector<eg::SceneObject> objects = scene.Objects();
    Check(scene.ReplaceObjects(std::move(objects)) && scene.StructureRevision() > revision,
          "replacing the object list bumps the revision");
    revision = scene.StructureRevision();
    Check(scene.AddDirectionalLight() != 0 && scene.StructureRevision() > revision,
          "adding a light bumps the revision");

    const std::uint64_t templateId = scene.FindOrCreateTemplate(eg::ObjectType::Cube);
    revision = scene.StructureRevision();
    Check(scene.Instantiate(templateId) != 0 && scene.StructureRevision() > revision,
          "instantiating a template bumps the revision");
}

void TestLimits()
{
    eg::EventSheet sheet;
    eg::Event* event = sheet.AddEvent();
    Check(event != nullptr, "the limit event exists");
    const std::uint64_t eventId = event->id;

    for (std::size_t index = 0; index < eg::EventSheet::MaxConditionsPerEvent; ++index)
        Check(sheet.AddCondition(eventId) != nullptr, "conditions below the limit are accepted");
    Check(sheet.AddCondition(eventId) == nullptr, "the condition limit is enforced");

    for (std::size_t index = 0; index < eg::EventSheet::MaxActionsPerEvent; ++index)
        Check(sheet.AddAction(eventId) != nullptr, "actions below the limit are accepted");
    Check(sheet.AddAction(eventId) == nullptr, "the action limit is enforced");
    Check(sheet.DuplicateCondition(eventId,
                                   sheet.FindEvent(eventId)->conditions.front().id) == nullptr,
          "duplicating a condition fails at the limit");

    eg::EventSheet many;
    for (std::size_t index = 0; index < eg::EventSheet::MaxEvents; ++index)
        Check(many.AddEvent() != nullptr, "events below the limit are accepted");
    Check(many.AddEvent() == nullptr, "the event limit is enforced");
    Check(many.DuplicateEvent(many.events.front().id) == nullptr,
          "duplicating an event fails at the limit");
}

} // namespace

int main()
{
    TestEnumNames();
    TestIdsAreUniqueAndNeverReused();
    TestRowsAndDuplicates();
    TestRowOrder();
    TestSceneOwnsSheet();
    TestStructureRevision();
    TestLimits();

    std::cout << "All event sheet checks passed\n";
    return EXIT_SUCCESS;
}
