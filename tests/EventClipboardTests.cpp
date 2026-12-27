#include <eg/editor/EditorInputGuards.hpp>

#include <eg/engine/EventClipboard.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/EventRowSerialization.hpp>
#include <eg/engine/EventSheet.hpp>
#include <eg/engine/MaterialProperties.hpp>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace eg; // The tests exercise the engine types without prefixes.

void Check(const bool condition, const std::string_view message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

// First non-default enum value whose stable name round trips, so the tests
// exercise real names without hardcoding the catalog. Index 0 is skipped:
// it is the default (None) and some kinds need a real key or button.
template <typename Enum, typename FromString>
Enum RoundTrippingValue(FromString fromString)
{
    for (std::size_t index = 1; index < static_cast<std::size_t>(Enum::Count); ++index) {
        const Enum value = static_cast<Enum>(index);
        if (fromString(eg::ToString(value)) == value)
            return value;
    }
    return static_cast<Enum>(0);
}

Condition MakeCondition(const EventSheet& sheet, const ConditionKind kind)
{
    Condition condition;
    condition.id = sheet.nextId;
    condition.kind = kind;
    condition.negate = true;
    condition.objectId = 11;
    condition.otherObjectId = 12;
    condition.property = RoundTrippingValue<ObjectProperty>(eg::ObjectPropertyFromString);
    condition.key = RoundTrippingValue<KeyCode>(eg::KeyCodeFromString);
    condition.button = RoundTrippingValue<MouseButton>(eg::MouseButtonFromString);
    condition.compare = RoundTrippingValue<CompareOp>(eg::CompareOpFromString);
    condition.axis = 2;
    // mode stays 0: ValidateEventSheet checks the per-kind mode limit on
    // insert, and most kinds do not accept a nonzero mode.
    condition.materialProperty = eg::MaterialPropertyAt(1) != nullptr ? 1 : 0;
    condition.slot = 3;
    condition.text = "textures/row.png";
    condition.value = "position.x + 1";
    return condition;
}

Action MakeAction(const EventSheet& sheet, const ActionKind kind)
{
    Action action;
    action.id = sheet.nextId;
    action.kind = kind;
    action.objectId = 21;
    action.otherObjectId = 22;
    action.property = RoundTrippingValue<ObjectProperty>(eg::ObjectPropertyFromString);
    action.modify = RoundTrippingValue<ModifyOp>(eg::ModifyOpFromString);
    action.localAxis = 1;
    action.mode = 7;
    action.materialProperty = eg::MaterialPropertyAt(1) != nullptr ? 1 : 0;
    action.slot = 2;
    action.text = "textures/action.png";
    action.args = {"mouse.x", "2 * 3"};
    return action;
}

Event MakeEvent(const EventSheet& sheet)
{
    Event event;
    event.id = sheet.nextId;
    event.enabled = false;
    event.conditions.push_back(MakeCondition(sheet, ConditionKind::AnyKeyPressed));
    event.actions.push_back(MakeAction(sheet, ActionKind::ObjectNumber));
    return event;
}

EventSheet SheetWithEvent(std::uint64_t* eventId = nullptr)
{
    EventSheet sheet;
    Event event;
    event.id = sheet.AllocateId();
    if (eventId != nullptr)
        *eventId = event.id;
    sheet.events.push_back(std::move(event));
    return sheet;
}

EventClipboardObjectContext ObjectContext(const std::string& origin,
                                          std::map<std::uint64_t, std::string> objects = {})
{
    EventClipboardObjectContext context;
    context.destinationOrigin = origin;
    context.objects = std::move(objects);
    return context;
}

void TestRowRoundTrips()
{
    EventSheet sheet;
    for (std::size_t index = 0; index < static_cast<std::size_t>(ConditionKind::Count); ++index) {
        Condition source = MakeCondition(sheet, static_cast<ConditionKind>(index));
        source.mode = 2; // the row reader accepts 0..3 and must preserve it
        Condition parsed;
        std::string error;
        Check(DeserializeConditionRow(SerializeConditionRow(source), parsed, &error),
              "every condition kind round trips: " + error + " for " +
                  std::string(eg::ToString(source.kind)));
        Check(parsed == source, "a condition round trip preserves every field");
    }
    for (std::size_t index = 0; index < static_cast<std::size_t>(ActionKind::Count); ++index) {
        const Action source = MakeAction(sheet, static_cast<ActionKind>(index));
        Action parsed;
        std::string error;
        Check(DeserializeActionRow(SerializeActionRow(source), parsed, &error),
              "every action kind round trips: " + error);
        Check(parsed == source, "an action round trip preserves every field");
    }
    const Event source = MakeEvent(sheet);
    Event parsed;
    std::string error;
    Check(DeserializeEventRow(SerializeEventRow(source), parsed, &error),
          "an event with mixed rows round trips: " + error);
    Check(parsed == source, "an event round trip preserves enabled and every row field");
}

void TestClipboardRoundTrip()
{
    EventSheet sheet;
    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Condition;
    payload.origin = "project/scene:main";
    payload.objects = {{11, "Player"}, {12, "Wall"}};
    payload.conditions = {MakeCondition(sheet, ConditionKind::ObjectNumber),
                          MakeCondition(sheet, ConditionKind::MouseWheel)};
    const std::string text = SerializeEventClipboard(payload);
    std::string error;
    const auto parsed = ParseEventClipboard(text, &error);
    Check(parsed.has_value(), "a serialized clipboard parses back: " + error);
    Check(parsed->kind == payload.kind && parsed->origin == payload.origin &&
              parsed->objects == payload.objects && parsed->conditions == payload.conditions,
          "the clipboard round trip preserves kind, origin, objects and rows");

    EventClipboardPayload eventPayload;
    eventPayload.kind = EventClipboardKind::Event;
    eventPayload.events = {MakeEvent(sheet)};
    const auto parsedEvents = ParseEventClipboard(SerializeEventClipboard(eventPayload));
    Check(parsedEvents.has_value() && parsedEvents->events == eventPayload.events,
          "an event clipboard round trips");

    EventClipboardPayload scenePayload;
    scenePayload.kind = EventClipboardKind::Condition;
    scenePayload.origin = "project/scene:main";
    Condition sceneRow = MakeCondition(sheet, ConditionKind::CompareNumbers);
    sceneRow.value = "SceneExists(\"Level\")";
    scenePayload.conditions = {sceneRow};
    const auto parsedScene = ParseEventClipboard(SerializeEventClipboard(scenePayload));
    Check(parsedScene.has_value() && parsedScene->conditions == scenePayload.conditions,
          "the clipboard keeps the quoted scene name of a numeric scene function");
}

void TestFreshIds()
{
    EventSheet sheet = SheetWithEvent();
    Event& event = sheet.events.front();
    Condition existing;
    existing.id = sheet.AllocateId();
    event.conditions.push_back(existing);
    const std::uint64_t payloadId = sheet.AllocateId();
    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Condition;
    payload.conditions.push_back(MakeCondition(sheet, ConditionKind::ObjectNumber));
    payload.conditions.front().id = payloadId;

    const std::uint64_t nextBefore = sheet.nextId;
    const auto result = InsertConditions(sheet, event.id, 0, payload, ObjectContext(""));
    Check(result.ok, "a paste into a valid event succeeds: " + result.error);
    Check(sheet.nextId > nextBefore, "a paste consumes fresh ids");
    for (const std::uint64_t id : result.createdIds) {
        Check(id != payloadId, "a pasted row never reuses the payload id");
        Check(id != existing.id, "a pasted row never reuses an existing id");
    }
    Check(sheet.events.front().conditions.size() == 2, "the pasted row is in the event");
    Check(ValidateEventSheet(sheet), "the sheet stays valid after a paste");

    // A failed paste consumes nothing and leaves the sheet byte-identical.
    EventSheet full = SheetWithEvent();
    for (std::size_t index = 0; index < EventSheet::MaxConditionsPerEvent; ++index) {
        Condition row;
        row.id = full.AllocateId();
        full.events.front().conditions.push_back(row);
    }
    const EventSheet before = full;
    const auto failed = InsertConditions(full, full.events.front().id, 0, payload,
                                         ObjectContext(""));
    Check(!failed.ok, "a paste over the row limit is rejected");
    Check(full == before, "a rejected paste leaves the sheet untouched (ids included)");
}

void TestPastePositions()
{
    EventSheet sheet = SheetWithEvent();
    // Keep the event id by value: every insert may rebuild the sheet.
    const std::uint64_t eventId = sheet.events.front().id;
    for (int index = 0; index < 2; ++index) {
        Condition row;
        row.id = sheet.AllocateId();
        sheet.events.front().conditions.push_back(row);
    }
    const std::uint64_t first = sheet.events.front().conditions[0].id;
    const std::uint64_t second = sheet.events.front().conditions[1].id;

    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Condition;
    payload.conditions = {MakeCondition(sheet, ConditionKind::AnyKeyPressed),
                          MakeCondition(sheet, ConditionKind::AnyMouseButtonPressed)};

    auto appended = InsertConditions(sheet, eventId, 0, payload, ObjectContext(""));
    Check(appended.ok, "appending at the end of the column succeeds");
    Check(sheet.events.front().conditions.back().id == appended.createdIds.back(),
          "an appended row lands at the end");

    auto inserted = InsertConditions(sheet, eventId, first, payload, ObjectContext(""));
    Check(inserted.ok, "inserting after a row succeeds");
    const auto& rows = sheet.events.front().conditions;
    Check(rows[1].id == inserted.createdIds.front() && rows[2].id == inserted.createdIds.back(),
          "pasted rows follow the target row in payload order");
    Check(rows[3].id == second, "the rest of the column keeps its order");

    auto missing = InsertConditions(sheet, eventId, 999999, payload, ObjectContext(""));
    Check(!missing.ok, "pasting after a missing row is rejected");
    auto noEvent = InsertConditions(sheet, 999999, 0, payload, ObjectContext(""));
    Check(!noEvent.ok, "pasting into a missing event is rejected");

    EventClipboardPayload eventPayload;
    eventPayload.kind = EventClipboardKind::Event;
    eventPayload.events = {MakeEvent(sheet), MakeEvent(sheet)};
    const std::uint64_t firstEvent = sheet.events.front().id;
    auto pastedEvents = InsertEvents(sheet, firstEvent, eventPayload, ObjectContext(""));
    Check(pastedEvents.ok, "pasting events after an event succeeds");
    Check(sheet.events[1].id == pastedEvents.createdIds[0] &&
              sheet.events[2].id == pastedEvents.createdIds[1],
          "pasted events follow the target event in payload order");
    Check(ValidateEventSheet(sheet), "the sheet stays valid after pasting events");
    const std::size_t countBefore = sheet.events.size();
    auto endPaste = InsertEvents(sheet, 0, eventPayload, ObjectContext(""));
    Check(endPaste.ok && sheet.events.size() == countBefore + 2 &&
              sheet.events.back().id == endPaste.createdIds.back(),
          "pasting events with no target appends them at the end");
}

void TestDuplicateAndRemove()
{
    EventSheet sheet = SheetWithEvent();
    // Keep the event id by value: the edits below may rebuild the sheet.
    const std::uint64_t eventId = sheet.events.front().id;
    for (int index = 0; index < 3; ++index) {
        Condition row;
        row.id = sheet.AllocateId();
        row.kind = ConditionKind::AnyKeyPressed;
        sheet.events.front().conditions.push_back(row);
    }
    const std::uint64_t first = sheet.events.front().conditions[0].id;
    const std::uint64_t third = sheet.events.front().conditions[2].id;
    auto duplicate = DuplicateConditions(sheet, eventId, {first, third});
    Check(duplicate.ok && duplicate.createdIds.size() == 2,
          "duplicating two rows creates two copies");
    const auto& rows = sheet.events.front().conditions;
    Check(rows.size() == 5 && rows[1].id == duplicate.createdIds[0] &&
              rows[4].id == duplicate.createdIds[1],
          "each duplicate lands right after its source");
    Check(ValidateEventSheet(sheet), "the sheet stays valid after duplicating");

    // Rows spanning several events copy in document order and survive a cut.
    Event second;
    second.id = sheet.AllocateId();
    Condition secondRow;
    secondRow.id = sheet.AllocateId();
    second.conditions.push_back(secondRow);
    sheet.events.push_back(second);
    std::map<std::uint64_t, std::string> names;
    const EventClipboardPayload copied =
        CopyConditions(sheet, {secondRow.id, first}, "origin", names);
    Check(copied.conditions.size() == 2 && copied.conditions[0].id == first &&
              copied.conditions[1].id == secondRow.id,
          "a copy is in document order whatever the selection order");
    const std::size_t removed = RemoveConditions(sheet, eventId, {first, third});
    Check(removed == 2 && sheet.events.front().conditions.size() == 3,
          "removing a selection removes exactly the selected rows");
    Check(copied.conditions.size() == 2,
          "removing rows does not change an existing clipboard payload");

    auto duplicatedEvents = DuplicateEvents(sheet, {sheet.events.front().id});
    Check(duplicatedEvents.ok && duplicatedEvents.createdIds.size() == 1 &&
              sheet.events[1].id == duplicatedEvents.createdIds.front(),
          "a duplicated event lands right after its source");
    Check(ValidateEventSheet(sheet), "the sheet stays valid after duplicating an event");
}

void TestConditionBlocks()
{
    // A container condition and its children copy, duplicate, paste and
    // delete as one block.
    EventSheet sheet = SheetWithEvent();
    const std::uint64_t eventId = sheet.events.front().id;
    const auto add = [&sheet, eventId](const ConditionKind kind, const std::uint8_t depth) {
        Condition row;
        row.id = sheet.AllocateId();
        row.kind = kind;
        row.depth = depth;
        sheet.events.front().conditions.push_back(row);
        return row.id;
    };
    const std::uint64_t andId = add(ConditionKind::And, 0);
    const std::uint64_t keyId = add(ConditionKind::KeyPressed, 1);
    const std::uint64_t orId = add(ConditionKind::Or, 1);
    add(ConditionKind::KeyReleased, 2);
    const std::uint64_t plainId = add(ConditionKind::AnyKeyPressed, 0);
    Check(ValidateEventSheet(sheet), "the block fixture is a valid tree");

    // Duplicating the container (and one of its children) copies the block
    // once, with fresh ids, right after the original block.
    auto duplicate = DuplicateConditions(sheet, eventId, {andId, keyId});
    Check(duplicate.ok && duplicate.createdIds.size() == 4,
          "duplicating a container copies its whole block once");
    const std::vector<Condition>& rows = sheet.events.front().conditions;
    Check(rows.size() == 9 && rows[4].id == duplicate.createdIds[0] &&
              rows[5].depth == 1 && rows[7].depth == 2 && rows[8].id == plainId,
          "the copied block lands after the original with its depths");
    Check(ValidateEventSheet(sheet), "the duplicated block stays valid");
    const std::size_t removedCopies = RemoveConditions(sheet, eventId, duplicate.createdIds);
    Check(removedCopies == 4 && sheet.events.front().conditions.size() == 5,
          "removing the copied block leaves the original tree");

    // Copying the container travels with its children, depths intact, and
    // pastes as one block after the plain row.
    const EventClipboardPayload copied =
        CopyConditions(sheet, {andId}, "origin", {});
    Check(copied.conditions.size() == 4 && copied.conditions[0].depth == 0 &&
              copied.conditions[1].depth == 1 && copied.conditions[3].depth == 2,
          "copying a container includes its children with their depths");
    const std::string text = SerializeEventClipboard(copied);
    std::string error;
    const auto parsed = ParseEventClipboard(text, &error);
    Check(parsed.has_value() && parsed->conditions == copied.conditions,
          "a condition block round trips through the clipboard: " + error);
    auto inserted = InsertConditions(sheet, eventId, plainId, copied, ObjectContext("origin"));
    Check(inserted.ok && inserted.createdIds.size() == 4,
          "pasting a condition block succeeds: " + inserted.error);
    Check(sheet.events.front().conditions.size() == 9 &&
              sheet.events.front().conditions[5].depth == 0 &&
              sheet.events.front().conditions[8].depth == 2 &&
              sheet.events.front().conditions[5].id != andId,
          "the pasted block keeps its shape with fresh ids");
    Check(ValidateEventSheet(sheet), "the pasted block stays valid");

    // A lone child block cannot paste after a plain row (it would become
    // its child); the sheet is left untouched.
    const EventClipboardPayload childCopied =
        CopyConditions(sheet, {orId}, "origin", {});
    Check(childCopied.conditions.size() == 2 && childCopied.conditions[0].depth == 1,
          "copying a child copies its subtree");
    const EventSheet before = sheet;
    auto rejected = InsertConditions(sheet, eventId, plainId, childCopied,
                                     ObjectContext("origin"));
    Check(!rejected.ok, "a lone child block does not paste under a plain row");
    Check(sheet == before, "the rejected paste leaves the sheet untouched");

    // Removing the original container takes its children with it.
    const std::size_t removed = RemoveConditions(sheet, eventId, {andId});
    Check(removed == 4 && sheet.events.front().conditions.size() == 5,
          "removing a container removes its whole block");
    Check(ValidateEventSheet(sheet), "the sheet stays valid after the block removal");
}

void TestLimits()
{
    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Condition;
    payload.conditions = {MakeCondition(EventSheet{}, ConditionKind::AnyKeyPressed),
                          MakeCondition(EventSheet{}, ConditionKind::AnyKeyPressed)};

    EventSheet sheet = SheetWithEvent();
    for (std::size_t index = 0; index < EventSheet::MaxConditionsPerEvent - 1; ++index) {
        Condition row;
        row.id = sheet.AllocateId();
        sheet.events.front().conditions.push_back(row);
    }
    const EventSheet before = sheet;
    auto result = InsertConditions(sheet, sheet.events.front().id, 0, payload, ObjectContext(""));
    Check(!result.ok, "exceeding the conditions limit is rejected");
    Check(sheet == before, "the conditions limit leaves the sheet untouched");

    EventClipboardPayload longPayload;
    longPayload.kind = EventClipboardKind::Condition;
    Condition longRow = MakeCondition(EventSheet{}, ConditionKind::AnyKeyPressed);
    longRow.value = std::string(EventSheet::MaxExpressionLength + 1, 'x');
    longPayload.conditions.push_back(std::move(longRow));
    const std::string longText = SerializeEventClipboard(longPayload);
    std::string error;
    Check(!ParseEventClipboard(longText, &error).has_value(),
          "an expression over the length limit is rejected when parsing");
    EventSheet small = SheetWithEvent();
    const EventSheet smallBefore = small;
    result = InsertConditions(small, small.events.front().id, 0, longPayload,
                              ObjectContext(""));
    Check(!result.ok, "an expression over the length limit is rejected on insert");
    Check(small == smallBefore, "the expression limit leaves the sheet untouched");

    EventClipboardPayload eventPayload;
    eventPayload.kind = EventClipboardKind::Event;
    eventPayload.events = {MakeEvent(EventSheet{}), MakeEvent(EventSheet{})};
    EventSheet manyEvents;
    for (std::size_t index = 0; index < EventSheet::MaxEvents - 1; ++index) {
        Event event;
        event.id = manyEvents.AllocateId();
        manyEvents.events.push_back(std::move(event));
    }
    const EventSheet manyBefore = manyEvents;
    auto eventsResult = InsertEvents(manyEvents, 0, eventPayload, ObjectContext(""));
    Check(!eventsResult.ok, "exceeding the events limit is rejected");
    Check(manyEvents == manyBefore, "the events limit leaves the sheet untouched");
}

void TestObjectResolution()
{
    const auto pasteCondition = [](const EventClipboardPayload& payload,
                                   const EventClipboardObjectContext& context) {
        EventSheet sheet = SheetWithEvent();
        const auto result = InsertConditions(sheet, sheet.events.front().id, 0, payload,
                                             context);
        return std::pair<EventClipboardEditResult, std::uint64_t>{
            result, sheet.events.front().conditions.empty()
                ? 0 : sheet.events.front().conditions.front().objectId};
    };
    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Condition;
    payload.origin = "scene-a";
    payload.objects = {{5, "Player"}};
    Condition row = MakeCondition(EventSheet{}, ConditionKind::ObjectNumber);
    row.objectId = 5;
    row.otherObjectId = 0;
    payload.conditions.push_back(row);

    auto same = pasteCondition(payload, ObjectContext("scene-a", {{5, "Renamed"}}));
    Check(same.first.ok && same.second == 5,
          "the same scene trusts the id even after a rename");

    auto idAndName = pasteCondition(payload, ObjectContext("scene-b", {{5, "Player"}}));
    Check(idAndName.first.ok && idAndName.second == 5 &&
              idAndName.first.remappedObjects == 0,
          "another scene keeps the id when id and name match");

    auto uniqueName = pasteCondition(payload, ObjectContext("scene-b", {{9, "Player"}}));
    Check(uniqueName.first.ok && uniqueName.second == 9 &&
              uniqueName.first.remappedObjects == 1,
          "another scene remaps to the one object with the copied name");

    auto ambiguous = pasteCondition(payload,
                                    ObjectContext("scene-b", {{8, "Player"}, {9, "Player"}}));
    Check(ambiguous.first.ok && ambiguous.second == 0 &&
              ambiguous.first.clearedObjects == 1,
          "an ambiguous name clears the reference");

    auto missing = pasteCondition(payload, ObjectContext("scene-b", {{9, "Other"}}));
    Check(missing.first.ok && missing.second == 0 && missing.first.clearedObjects == 1,
          "a missing object clears the reference");
}

void TestHostileInput()
{
    EventSheet sheet;
    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Condition;
    payload.conditions = {MakeCondition(sheet, ConditionKind::ObjectNumber)};
    const std::string valid = SerializeEventClipboard(payload);

    const std::vector<std::string> hostile = {
        "",
        "plain text",
        valid.substr(0, valid.size() / 2),
        "{}",
        "{\"eg\": \"something-else\", \"version\": 1}",
        std::string(1024U * 1024U + 1, 'x'),
        "{\"eg\": \"event-clipboard\", \"version\": 2, \"kind\": \"condition\", \"rows\": []}",
        "{\"eg\": \"event-clipboard\", \"version\": 1, \"kind\": \"nope\", \"rows\": []}",
        "{\"eg\": \"event-clipboard\", \"version\": 1, \"kind\": \"condition\", \"rows\": {}}",
        "{\"eg\": \"event-clipboard\", \"version\": 1, \"kind\": \"condition\", \"rows\": []}",
        "{\"eg\": \"event-clipboard\", \"version\": 1, \"kind\": \"condition\", \"rows\": [{\"id\": 1, \"type\": \"NoSuchKind\"}]}",
        "{\"eg\": \"event-clipboard\", \"version\": 1, \"kind\": \"condition\", \"objects\": {\"x\": \"y\"}, \"rows\": []}",
        std::string("{\"eg\": \"event-clipboard\", \"version\": 1, \"kind\": \"condition\", \"rows\": ") +
            std::string(100000, '[') + std::string(100000, ']') + "}",
    };
    for (const std::string& text : hostile) {
        std::string error;
        Check(!ParseEventClipboard(text, &error).has_value(),
              "hostile clipboard text is rejected: " + text.substr(0, 40));
    }

    // Random mutations of a valid clipboard: never crash, and a rejected
    // insert never leaves a partial edit behind.
    std::mt19937 engine(1234);
    std::uniform_int_distribution<std::size_t> position(0, valid.size() - 1);
    std::uniform_int_distribution<int> byte(0, 255);
    std::uniform_int_distribution<int> mutations(1, 4);
    EventSheet target = SheetWithEvent();
    const std::uint64_t eventId = target.events.front().id;
    for (int iteration = 0; iteration < 2000; ++iteration) {
        std::string mutated = valid;
        const int count = mutations(engine);
        for (int index = 0; index < count; ++index)
            mutated[position(engine)] = static_cast<char>(byte(engine));
        const auto parsed = ParseEventClipboard(mutated);
        if (!parsed || parsed->kind != EventClipboardKind::Condition)
            continue;
        EventSheet candidate = target;
        const auto result = InsertConditions(candidate, eventId, 0, *parsed,
                                             ObjectContext("origin"));
        if (!result.ok)
            Check(candidate == target, "a rejected fuzz paste leaves the sheet untouched");
        else
            Check(ValidateEventSheet(candidate), "a fuzz paste that succeeds is valid");
    }
}

void TestEventHierarchyClipboard()
{
    EventSheet sheet;
    const std::uint64_t parent = sheet.AddEvent()->id;
    const std::uint64_t child = sheet.AddChildEvent(parent)->id;
    sheet.AddChildEvent(child);
    const std::uint64_t other = sheet.AddEvent()->id;

    // Copying a parent copies the whole subtree with relative depths.
    const EventClipboardPayload copied = CopyEvents(sheet, {parent}, "origin", {});
    Check(copied.events.size() == 3, "a copied event carries its sub-events");
    Check(copied.events[0].depth == 0 && copied.events[1].depth == 1 &&
              copied.events[2].depth == 2,
          "copied depths are relative to the root");

    // Copying a child alone normalizes its depth.
    const EventClipboardPayload childCopy = CopyEvents(sheet, {child}, "origin", {});
    Check(childCopy.events.size() == 2 && childCopy.events[0].depth == 0 &&
              childCopy.events[1].depth == 1,
          "a copied child is rebased to depth 0");

    // A selected child travels once, with its selected parent.
    const EventClipboardPayload both = CopyEvents(sheet, {child, parent}, "origin", {});
    Check(both.events.size() == 3, "a selected child is not copied twice");

    // Pasting after a nested event inserts at that event's depth.
    EventClipboardPayload payload;
    payload.kind = EventClipboardKind::Event;
    payload.events = childCopy.events; // child + its child, relative depths
    const auto result = InsertEvents(sheet, child, payload, ObjectContext(""));
    Check(result.ok, "pasting a nested block succeeds: " + result.error);
    const std::size_t childIndex = sheet.IndexOf(child);
    Check(sheet.events[sheet.SubtreeEnd(childIndex)].depth == sheet.events[childIndex].depth,
          "the pasted block becomes a sibling at the target depth");
    Check(ValidateEventSheet(sheet), "the sheet is valid after a nested paste");
    const auto atEnd = InsertEvents(sheet, 0, payload, ObjectContext(""));
    Check(atEnd.ok && sheet.events[sheet.IndexOf(atEnd.createdIds.front())].depth == 0,
          "pasting at the end rebases the block to the top level");

    // Removing a parent removes its subtree.
    const std::size_t sizeBefore = sheet.events.size();
    const std::size_t removed = RemoveEvents(sheet, {parent});
    Check(removed == sizeBefore - 3, "removing a parent removes its subtree");
    Check(sheet.events.size() == 3 && sheet.events.front().id == other,
          "the unrelated events are left");

    // Duplicating an event duplicates its subtree.
    EventSheet second;
    const std::uint64_t root = second.AddEvent()->id;
    second.AddChildEvent(root);
    const auto duplicated = DuplicateEvents(second, {root});
    Check(duplicated.ok && second.events.size() == 4,
          "duplicating an event duplicates its subtree");
    Check(ValidateEventSheet(second), "the sheet is valid after duplicating a subtree");

    // A clipboard whose event depths jump is rejected.
    EventClipboardPayload jumping;
    jumping.kind = EventClipboardKind::Event;
    Event first;
    first.id = 1;
    Event jumped;
    jumped.id = 2;
    jumped.depth = 2;
    jumping.events = {first, jumped};
    std::string error;
    Check(!ParseEventClipboard(SerializeEventClipboard(jumping), &error).has_value(),
          "a clipboard that skips an event level is rejected");
}

void TestShortcutGuard()
{
    for (const bool focused : {false, true}) {
        for (const bool textInput : {false, true}) {
            for (const bool popup : {false, true}) {
                for (const bool readOnly : {false, true}) {
                    const bool expected = focused && !textInput && !popup;
                    Check(eg::editor::AllowEventSheetShortcuts(focused, textInput, popup,
                                                               readOnly) == expected,
                          "the event sheet shortcut guard follows its truth table");
                }
            }
        }
    }
}

} // namespace

int main()
{
    TestRowRoundTrips();
    TestClipboardRoundTrip();
    TestFreshIds();
    TestPastePositions();
    TestDuplicateAndRemove();
    TestConditionBlocks();
    TestLimits();
    TestObjectResolution();
    TestEventHierarchyClipboard();
    TestHostileInput();
    TestShortcutGuard();
    std::cout << "event clipboard tests passed\n";
    return EXIT_SUCCESS;
}
