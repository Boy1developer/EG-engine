#include <eg/engine/EventSheet.hpp>

#include <cstdint>
#include <cstdlib>
#include <iostream>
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
        const std::vector<std::uint8_t> relativeBefore = [&] {
            std::vector<std::uint8_t> depths;
            const std::uint8_t root = sample.sheet.events[sourceIndex].depth;
            for (std::size_t index = sourceIndex; index < sourceEnd; ++index)
                depths.push_back(
                    static_cast<std::uint8_t>(sample.sheet.events[index].depth - root));
            return depths;
        }();
        for (std::size_t insertIndex = 0; insertIndex <= sample.sheet.events.size();
             ++insertIndex) {
            for (std::uint8_t depth = 0; depth <= EventSheet::MaxEventDepth; ++depth) {
                EventSheet sheet = sample.sheet;
                const std::size_t result = sheet.MoveSubtree(source, insertIndex, depth);
                const bool inside = insertIndex >= sourceIndex && insertIndex < sourceEnd;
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
                for (std::size_t index = result; index < sheet.SubtreeEnd(result); ++index)
                    relativeAfter.push_back(static_cast<std::uint8_t>(
                        sheet.events[index].depth - sheet.events[result].depth));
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
    std::cout << "event hierarchy tests passed\n";
    return EXIT_SUCCESS;
}
