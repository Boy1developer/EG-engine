#include <eg/engine/EventDropMath.hpp>
#include <eg/engine/EventSheet.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/SceneSerializer.hpp>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace eg;

void Check(const bool condition, const std::string_view message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

std::vector<std::uint8_t> Depths(const EventSheet& sheet)
{
    std::vector<std::uint8_t> depths;
    for (const Event& event : sheet.events)
        depths.push_back(event.depth);
    return depths;
}

std::vector<std::uint64_t> Ids(const EventSheet& sheet)
{
    std::vector<std::uint64_t> ids;
    for (const Event& event : sheet.events)
        ids.push_back(event.id);
    return ids;
}

// a (0)
// b (0)
//   b1 (1)
//     b1x (2)
//   b2 (1)
// c (0)
struct Sample {
    EventSheet sheet;
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::uint64_t b1 = 0;
    std::uint64_t b1x = 0;
    std::uint64_t b2 = 0;
    std::uint64_t c = 0;
};

Sample MakeSample()
{
    Sample sample;
    EventSheet& sheet = sample.sheet;
    sample.a = sheet.AddEvent()->id;
    sample.b = sheet.AddEvent()->id;
    sample.b1 = sheet.AddChildEvent(sample.b)->id;
    sample.b1x = sheet.AddChildEvent(sample.b1)->id;
    sample.b2 = sheet.AddChildEvent(sample.b)->id;
    sample.c = sheet.AddEvent()->id;
    return sample;
}

void TestQueries()
{
    Sample sample = MakeSample();
    const EventSheet& sheet = sample.sheet;
    Check(ValidateEventSheet(sheet), "the sample sheet is valid");
    Check(Depths(sheet) == std::vector<std::uint8_t>({0, 0, 1, 2, 1, 0}),
          "the sample depths are pre-order");
    Check(sheet.IndexOf(sample.b1) == 2, "IndexOf finds the event");
    Check(sheet.IndexOf(999999) == EventSheet::npos, "IndexOf reports missing events");
    Check(sheet.SubtreeEnd(1) == 5, "the subtree of b ends before c");
    Check(sheet.SubtreeEnd(0) == 1, "a leaf subtree ends after itself");
    Check(sheet.SubtreeEnd(sheet.events.size()) == sheet.events.size(),
          "an invalid index ends at the sheet end");
    Check(sheet.ParentIndex(2) == 1 && sheet.ParentIndex(3) == 2,
          "ParentIndex walks to the one-level-shallower event");
    Check(sheet.ParentIndex(0) == EventSheet::npos, "a top-level event has no parent");
    Check(sheet.ChildCount(1) == 2, "b has two direct children");
    Check(sheet.ChildCount(2) == 1, "b1 has one direct child");
    Check(sheet.SubtreeSize(sample.b) == 4, "the subtree size counts descendants");
    Check(sheet.SubtreeSize(999999) == 0, "a missing event has an empty subtree");
}

void TestValidation()
{
    EventSheet sheet = MakeSample().sheet;
    Check(ValidateEventSheet(sheet), "a valid nested sheet passes");
    EventSheet bad = sheet;
    bad.events[0].depth = 1;
    std::string error;
    Check(!ValidateEventSheet(bad, &error),
          "a first event below the top level is rejected");
    bad = sheet;
    bad.events[4].depth = 4; // b2 after depth 2: skips a level
    Check(!ValidateEventSheet(bad), "a depth jump is rejected");
    bad = sheet;
    bad.events[3].depth = static_cast<std::uint8_t>(EventSheet::MaxEventDepth + 1);
    Check(!ValidateEventSheet(bad), "a depth beyond the maximum is rejected");
}

void TestInsertAfterUsesTheSubtree()
{
    Sample sample = MakeSample();
    EventSheet& sheet = sample.sheet;
    Event* inserted = sheet.InsertEventAfter(sample.b);
    Check(inserted != nullptr, "inserting after b succeeds");
    Check(sheet.events[5].id == inserted->id && inserted->depth == 0,
          "the new sibling goes after b's whole subtree, at b's depth");
    const Event* child = sheet.AddChildEvent(sample.c);
    Check(child != nullptr && child->depth == 1, "AddChildEvent nests one level");
}

void TestMaxDepth()
{
    EventSheet sheet;
    std::uint64_t parent = sheet.AddEvent()->id;
    for (std::uint8_t depth = 1; depth <= EventSheet::MaxEventDepth; ++depth) {
        Event* child = sheet.AddChildEvent(parent);
        Check(child != nullptr && child->depth == depth, "a child is added at the next depth");
        parent = child->id;
    }
    Check(sheet.AddChildEvent(parent) == nullptr, "the depth limit is enforced");
    Check(ValidateEventSheet(sheet), "the deepest sheet is valid");
    Event* event = sheet.FindEvent(parent);
    Check(event != nullptr && !sheet.Indent(parent),
          "indenting at the depth limit fails");
}

void TestRemoveCascades()
{
    Sample sample = MakeSample();
    EventSheet& sheet = sample.sheet;
    const std::size_t sizeBefore = sheet.events.size();
    Check(sheet.RemoveEvent(sample.b1), "removing b1 succeeds");
    Check(sheet.events.size() == sizeBefore - 2, "removing b1 also removes b1x");
    Check(sheet.FindEvent(sample.b1x) == nullptr, "the descendant is gone");
    Check(ValidateEventSheet(sheet), "the sheet is valid after a cascade remove");
    Check(!sheet.RemoveEvent(999999), "removing a missing event fails");
}

void TestMoveAmongSiblings()
{
    Sample sample = MakeSample();
    EventSheet& sheet = sample.sheet;
    Check(sheet.MoveEvent(sample.c, -1), "moving c up succeeds");
    Check(Ids(sheet) == std::vector<std::uint64_t>({sample.a, sample.c, sample.b, sample.b1,
                                                   sample.b1x, sample.b2}),
          "the moved event swaps with its previous sibling");
    Check(ValidateEventSheet(sheet), "the sheet is valid after a sibling move");
    Check(sheet.MoveEvent(sample.b1, 1), "moving b1 down swaps it with b2");
    Check(sheet.ParentIndex(sheet.IndexOf(sample.b1)) == sheet.IndexOf(sample.b),
          "the moved child keeps its parent");
    Check(!sheet.MoveEvent(sample.a, -1), "the first sibling cannot move up");
}

void TestDuplicateSubtree()
{
    Sample sample = MakeSample();
    EventSheet& sheet = sample.sheet;
    const std::vector<std::uint64_t> beforeIds = Ids(sheet);
    Event* copy = sheet.DuplicateEvent(sample.b);
    Check(copy != nullptr, "duplicating b succeeds");
    Check(sheet.events.size() == 10 && copy->depth == 0,
          "the whole subtree is duplicated after the original");
    Check(ValidateEventSheet(sheet), "the sheet is valid after duplicating a subtree");
    for (const std::uint64_t id : beforeIds)
        Check(sheet.FindEvent(id) != nullptr, "the original ids are kept");
    // The copy's children keep the relative structure.
    const std::size_t copyIndex = sheet.IndexOf(copy->id);
    Check(sheet.events[copyIndex + 1].depth == 1 && sheet.events[copyIndex + 2].depth == 2 &&
              sheet.events[copyIndex + 3].depth == 1,
          "the copied children keep their relative depths");
    // Fresh ids everywhere.
    std::vector<std::uint64_t> ids = Ids(sheet);
    for (std::size_t index = 0; index < ids.size(); ++index)
        for (std::size_t other = index + 1; other < ids.size(); ++other)
            Check(ids[index] != ids[other], "duplicated ids are unique");
}

void TestIndentOutdent()
{
    Sample sample = MakeSample();
    EventSheet& sheet = sample.sheet;
    Check(sheet.Indent(sample.c), "c can indent under b");
    Check(sheet.FindEvent(sample.c)->depth == 1 &&
              sheet.ParentIndex(sheet.IndexOf(sample.c)) == sheet.IndexOf(sample.b),
          "c becomes the last child of b");
    Check(ValidateEventSheet(sheet), "the sheet is valid after indent");
    Check(sheet.Outdent(sample.c), "the last child can outdent");
    Check(sheet.FindEvent(sample.c)->depth == 0, "c is a top-level sibling again");
    Check(!sheet.Outdent(sample.b1), "a non-last child cannot outdent");
    Check(!sheet.Indent(sample.a), "the first event cannot indent");
    Check(ValidateEventSheet(sheet), "the sheet is valid after outdent");

    EventSheet noSiblings;
    noSiblings.AddEvent();
    Check(!noSiblings.Indent(noSiblings.events.front().id),
          "a lone event cannot indent");
}

void TestMoveSubtreeExhaustive()
{
    Sample sample = MakeSample();
    for (const std::uint64_t source : {sample.a, sample.b, sample.b1, sample.c}) {
        const std::size_t sourceIndex = sample.sheet.IndexOf(source);
        const std::size_t sourceEnd = sample.sheet.SubtreeEnd(sourceIndex);
        std::vector<std::uint64_t> movedIds;
        std::vector<std::uint8_t> relativeBefore;
        const std::uint8_t root = sample.sheet.events[sourceIndex].depth;
        for (std::size_t index = sourceIndex; index < sourceEnd; ++index) {
            movedIds.push_back(sample.sheet.events[index].id);
            relativeBefore.push_back(
                static_cast<std::uint8_t>(sample.sheet.events[index].depth - root));
        }
        for (std::size_t insertIndex = 0; insertIndex <= sample.sheet.events.size();
             ++insertIndex) {
            for (std::uint8_t depth = 0; depth <= EventSheet::MaxEventDepth; ++depth) {
                EventSheet sheet = sample.sheet;
                const std::size_t result = sheet.MoveSubtree(source, insertIndex, depth);
                // The boundary gaps (== sourceIndex and == sourceEnd) are
                // in-place moves, only the strict interior is inside.
                const bool inside = insertIndex > sourceIndex && insertIndex < sourceEnd;
                if (inside) {
                    Check(result == EventSheet::npos && sheet == sample.sheet,
                          "a drop inside the moved subtree is rejected and changes nothing");
                    continue;
                }
                if (result == EventSheet::npos) {
                    Check(sheet == sample.sheet,
                          "a rejected move leaves the sheet byte-identical");
                    continue;
                }
                Check(ValidateEventSheet(sheet), "every accepted move keeps the sheet valid");
                Check(sheet.events[result].id == source, "the subtree root lands at the result");
                Check(sheet.events[result].depth == depth, "the subtree root gets the new depth");
                std::vector<std::uint8_t> relativeAfter;
                for (std::size_t offset = 0; offset < movedIds.size(); ++offset) {
                    Check(result + offset < sheet.events.size() &&
                              sheet.events[result + offset].id == movedIds[offset],
                          "the moved events stay contiguous and in order");
                    relativeAfter.push_back(static_cast<std::uint8_t>(
                        sheet.events[result + offset].depth -
                        sheet.events[result].depth));
                }
                Check(relativeAfter == relativeBefore,
                      "a move preserves the relative subtree depths");
            }
        }
    }
    // A concrete drop: move c before b at depth 1 -> c becomes b's first child.
    EventSheet sheet = sample.sheet;
    const std::size_t bIndex = sheet.IndexOf(sample.b);
    const std::size_t result = sheet.MoveSubtree(sample.c, bIndex + 1, 1);
    Check(result != EventSheet::npos, "c can be dropped into b as a child");
    Check(sheet.ParentIndex(result) == sheet.IndexOf(sample.b),
          "the dropped event's parent is b");
    Check(ValidateEventSheet(sheet), "the sheet is valid after the drop");
}

void TestCopyAndInsertSubtree()
{
    Sample sample = MakeSample();
    EventSheet& sheet = sample.sheet;
    const std::vector<Event> copy = sheet.CopySubtree(sample.b);
    Check(copy.size() == 4, "the copy has the whole subtree");
    Check(copy.front().depth == 0 && copy[1].depth == 1 && copy[2].depth == 2,
          "the copied depths are relative to the root");
    const std::vector<std::uint64_t> idsBefore = Ids(sheet);
    Event* inserted = sheet.InsertSubtree(sheet.events.size(), 0, copy);
    Check(inserted != nullptr, "inserting the copy at the end succeeds");
    Check(ValidateEventSheet(sheet), "the sheet is valid after inserting a subtree");
    Check(sheet.events.size() == idsBefore.size() + 4, "all copied events are inserted");
    for (const std::uint64_t id : idsBefore)
        Check(sheet.FindEvent(id) != nullptr, "inserting a copy keeps the original ids");
    Check(inserted->depth == 0, "the inserted root is at the requested depth");
    std::vector<Event> bad = copy;
    bad.front().depth = 1;
    const EventSheet before = sheet;
    Check(sheet.InsertSubtree(0, 0, bad) == nullptr,
          "a subtree whose root is not depth 0 is rejected");
    Check(sheet == before, "a rejected insert changes nothing");
    Check(sheet.InsertSubtree(0, 1, copy) == nullptr,
          "inserting a non-top-level event at the top is rejected");
    Check(sheet == before, "the rejected top insert changes nothing");
}

void TestEventLimits()
{
    EventSheet sheet;
    while (sheet.events.size() < EventSheet::MaxEvents)
        sheet.AddEvent();
    Check(sheet.AddEvent() == nullptr, "the event limit is enforced");
    Check(sheet.AddChildEvent(sheet.events.front().id) == nullptr,
          "the event limit also blocks children");
    const EventSheet before = sheet;
    Sample sample = MakeSample();
    const std::vector<Event> subtree = sample.sheet.CopySubtree(sample.b);
    Check(sheet.InsertSubtree(0, 0, subtree) == nullptr,
          "the event limit blocks inserted subtrees");
    Check(sheet == before, "the limit leaves the sheet untouched");
}

// Removes every written depth field (and its comma) from a scene document.
std::string StripDepths(std::string text)
{
    std::size_t at = text.find("\"depth\": ");
    while (at != std::string::npos) {
        const std::size_t comma = text.rfind(',', at);
        std::size_t end = at + 9;
        while (end < text.size() && text[end] >= '0' && text[end] <= '9')
            ++end;
        text.erase(comma, end - comma);
        at = text.find("\"depth\": ");
    }
    return text;
}

void TestSceneSerialization()
{
    Scene scene;
    EventSheet& sheet = scene.Events();
    sheet.AddEvent();
    const std::uint64_t parent = sheet.AddEvent()->id;
    sheet.AddChildEvent(parent);
    sheet.AddChildEvent(sheet.events.back().id);
    sheet.AddEvent();
    std::string document;
    std::string error;
    Check(SerializeScene(scene, document, &error), "a nested sheet serializes: " + error);
    Check(document.find("\"depth\": 1") != std::string::npos &&
              document.find("\"depth\": 2") != std::string::npos,
          "the document writes the non-zero depths");
    Scene loaded;
    Check(DeserializeScene(document, loaded, &error), "a nested sheet loads: " + error);
    Check(loaded.Events() == scene.Events(), "the nesting round trips");
    Check(ValidateEventSheet(loaded.Events()), "the loaded sheet is valid");

    // A v11 document (no depth fields) loads as a flat sheet.
    std::string oldDocument = StripDepths(document);
    const std::size_t versionAt = oldDocument.find("\"version\": 21");
    Check(versionAt != std::string::npos, "the document carries the new version");
    oldDocument.replace(versionAt, std::string("\"version\": 21").size(), "\"version\": 11");
    Scene oldLoaded;
    Check(DeserializeScene(oldDocument, oldLoaded, &error),
          "an old document without depths loads: " + error);
    Check(oldLoaded.Events().events.size() == loaded.Events().events.size(),
          "no event is lost when loading an old document");
    for (const Event& event : oldLoaded.Events().events)
        Check(event.depth == 0, "old documents load as a flat sheet");

    // Invariant violations are rejected, not clamped.
    Scene rejected;
    std::string bad = document;
    const std::size_t jump = bad.find("\"depth\": 2");
    Check(jump != std::string::npos, "the deep event is in the document");
    bad.replace(jump, std::string("\"depth\": 2").size(), "\"depth\": 3");
    Check(!DeserializeScene(bad, rejected), "a depth jump is rejected by the loader");
    bad = document;
    const std::size_t fractional = bad.find("\"depth\": 1");
    bad.replace(fractional, std::string("\"depth\": 1").size(), "\"depth\": 1.5");
    Check(!DeserializeScene(bad, rejected), "a fractional depth is rejected by the loader");
    bad = document;
    const std::size_t tooDeep = bad.find("\"depth\": 2");
    bad.replace(tooDeep, std::string("\"depth\": 2").size(), "\"depth\": 9");
    Check(!DeserializeScene(bad, rejected), "a depth beyond the maximum is rejected");

    // A large nested sheet still loads in bounded time.
    Scene large;
    EventSheet& largeSheet = large.Events();
    largeSheet.AddEvent();
    std::uint64_t chain = largeSheet.events.front().id;
    for (std::uint8_t depth = 1; depth <= EventSheet::MaxEventDepth; ++depth)
        chain = largeSheet.AddChildEvent(chain)->id;
    while (largeSheet.events.size() < EventSheet::MaxEvents) {
        if (largeSheet.events.back().depth == EventSheet::MaxEventDepth)
            largeSheet.AddEvent();
        else
            largeSheet.AddChildEvent(largeSheet.events.back().id);
    }
    Check(ValidateEventSheet(largeSheet), "the large nested sheet is valid");
    std::string largeDocument;
    Check(SerializeScene(large, largeDocument, &error), "the large sheet serializes");
    Scene largeLoaded;
    Check(DeserializeScene(largeDocument, largeLoaded, &error),
          "the large sheet loads: " + error);
    Check(largeLoaded.Events() == large.Events(), "the large sheet round trips");
}

void TestEventDropMath()
{
    const Sample sample = MakeSample();
    const EventSheet& sheet = sample.sheet;
    const auto target = [&sheet](const EventDropInput& input) {
        return ComputeEventDropTarget(sheet, input);
    };
    EventDropInput input;
    input.sourceId = sample.c;

    // Top of the table: only depth 0, whatever the horizontal position.
    input.hoveredIndex = 0;
    input.verticalFraction = 0.2F;
    input.horizontalDepth = 5.0F;
    EventDropTarget drop = target(input);
    Check(drop.valid && drop.insertIndex == 0 && drop.depth == 0,
          "the top gap only takes a top-level event");

    // Between b and b1: depth 0..1, chosen by the horizontal position.
    input.hoveredIndex = sheet.IndexOf(sample.b1);
    input.verticalFraction = 0.2F;
    input.horizontalDepth = 0.0F;
    drop = target(input);
    Check(drop.valid && drop.insertIndex == sheet.IndexOf(sample.b1) && drop.depth == 0,
          "the gap before a child accepts its parent's depth");
    input.horizontalDepth = 1.2F;
    drop = target(input);
    Check(drop.valid && drop.depth == 1, "the horizontal position picks the depth");
    input.horizontalDepth = 50.0F;
    drop = target(input);
    Check(drop.valid && drop.depth == 1, "the depth is clamped to the gap range");

    // After b2: up to one level below b2 (the source must not sit at the gap).
    input.sourceId = sample.a;
    input.hoveredIndex = sheet.IndexOf(sample.b2);
    input.verticalFraction = 0.8F;
    input.horizontalDepth = 2.0F;
    drop = target(input);
    Check(drop.valid && drop.insertIndex == sheet.IndexOf(sample.c) && drop.depth == 2,
          "a gap inside a subtree accepts deeper depths");

    // Below the last event.
    input.hoveredIndex = EventSheet::npos;
    input.horizontalDepth = 0.0F;
    drop = target(input);
    Check(drop.valid && drop.insertIndex == sheet.events.size() && drop.depth == 0,
          "the end of the sheet accepts a top-level event");

    // A drop never lands inside the dragged subtree...
    input.sourceId = sample.b;
    input.hoveredIndex = sheet.IndexOf(sample.b1);
    input.verticalFraction = 0.2F;
    input.horizontalDepth = 1.0F;
    drop = target(input);
    Check(!drop.valid && !drop.reason.empty(), "a drop inside the dragged subtree is rejected");
    // ...but a copy may go there.
    input.copy = true;
    drop = target(input);
    Check(drop.valid, "a copied event may be dropped inside the source subtree");
    input.copy = false;

    // The boundary gaps are not inside the subtree: dropping the last event
    // right below the one above it (insertIndex == sourceIndex) only changes
    // its depth, in one drag.
    input.sourceId = sample.c;
    input.hoveredIndex = sheet.IndexOf(sample.b2);
    input.verticalFraction = 0.8F;
    input.horizontalDepth = 2.0F;
    drop = target(input);
    Check(drop.valid && drop.insertIndex == sheet.IndexOf(sample.c) && drop.depth == 2,
          "the gap right before the dragged event accepts a deeper drop");
    {
        EventSheet boundarySheet = sample.sheet;
        Check(boundarySheet.MoveSubtree(sample.c, drop.insertIndex, drop.depth) !=
                  EventSheet::npos &&
                  Depths(boundarySheet) == std::vector<std::uint8_t>({0, 0, 1, 2, 1, 2}) &&
                  ValidateEventSheet(boundarySheet),
              "the in-place deeper drop applies as a sub-event of the event above");
    }
    // Same at the other boundary: the gap right after the dragged subtree
    // (insertIndex == sourceEnd) is an in-place drop too.
    input.sourceId = sample.b;
    input.hoveredIndex = sheet.IndexOf(sample.b2);
    input.verticalFraction = 0.8F;
    input.horizontalDepth = 0.0F;
    drop = target(input);
    Check(drop.valid && drop.insertIndex == sheet.IndexOf(sample.c) && drop.depth == 0,
          "the gap right after the dragged subtree is accepted");
    {
        EventSheet boundarySheet = sample.sheet;
        Check(boundarySheet.MoveSubtree(sample.b, drop.insertIndex, drop.depth) !=
                  EventSheet::npos &&
                  Ids(boundarySheet) == Ids(sample.sheet) &&
                  ValidateEventSheet(boundarySheet),
              "an in-place drop at the subtree end keeps the order");
    }

    // Hidden events (a collapsed parent) are skipped by the gap search.
    std::vector<bool> hidden(sheet.events.size(), false);
    hidden[sheet.IndexOf(sample.b1)] = true;
    hidden[sheet.IndexOf(sample.b1x)] = true;
    hidden[sheet.IndexOf(sample.b2)] = true;
    input.sourceId = sample.a;
    input.hoveredIndex = sheet.IndexOf(sample.b);
    input.verticalFraction = 0.8F;
    input.horizontalDepth = 0.0F;
    input.hidden = &hidden;
    drop = target(input);
    Check(drop.valid && drop.insertIndex == sheet.IndexOf(sample.c),
          "the gap after a collapsed event is after its whole subtree");

    // The depth limit is enforced for the whole dragged subtree.
    EventSheet deep;
    const std::uint64_t nested = deep.AddEvent()->id;
    deep.AddChildEvent(nested); // relative deepest = 1
    std::uint64_t chain = deep.AddEvent()->id;
    for (std::uint8_t depth = 1; depth <= EventSheet::MaxEventDepth; ++depth)
        chain = deep.AddChildEvent(chain)->id;
    EventDropInput deepInput;
    deepInput.sourceId = nested;
    deepInput.hoveredIndex = deep.IndexOf(chain);
    deepInput.verticalFraction = 0.8F; // below the deepest event
    deepInput.horizontalDepth = static_cast<float>(EventSheet::MaxEventDepth);
    EventDropTarget deepDrop = ComputeEventDropTarget(deep, deepInput);
    Check(!deepDrop.valid, "a drop that would exceed the depth limit is rejected");
    deepInput.horizontalDepth = static_cast<float>(EventSheet::MaxEventDepth - 1);
    deepDrop = ComputeEventDropTarget(deep, deepInput);
    Check(deepDrop.valid, "the deepest legal drop is accepted");

    // A missing source is reported, not crashed.
    EventDropInput missingSource;
    missingSource.sourceId = 999999;
    Check(!ComputeEventDropTarget(sheet, missingSource).valid,
          "a missing dragged event is rejected");

    // A few accepted targets really apply.
    EventSheet applied = sample.sheet;
    EventDropInput applyInput;
    applyInput.sourceId = sample.c;
    applyInput.hoveredIndex = applied.IndexOf(sample.b1);
    applyInput.verticalFraction = 0.2F;
    applyInput.horizontalDepth = 1.0F;
    const EventDropTarget applyTarget = ComputeEventDropTarget(applied, applyInput);
    Check(applyTarget.valid, "the applied target is valid");
    Check(applied.MoveSubtree(applyInput.sourceId, applyTarget.insertIndex,
                              applyTarget.depth) != EventSheet::npos,
          "an accepted drop applies through MoveSubtree");
    Check(ValidateEventSheet(applied), "the sheet is valid after the applied drop");
}

} // namespace

int main()
{
    TestQueries();
    TestValidation();
    TestInsertAfterUsesTheSubtree();
    TestMaxDepth();
    TestRemoveCascades();
    TestMoveAmongSiblings();
    TestDuplicateSubtree();
    TestIndentOutdent();
    TestMoveSubtreeExhaustive();
    TestCopyAndInsertSubtree();
    TestEventLimits();
    TestSceneSerialization();
    TestEventDropMath();
    std::cout << "event hierarchy tests passed\n";
    return EXIT_SUCCESS;
}
