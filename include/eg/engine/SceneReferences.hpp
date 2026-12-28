#pragma once

#include <eg/engine/EventSheet.hpp>

#include <cstddef>
#include <string_view>

namespace eg {

// Rewrites every scene-name reference to oldName in the sheet to newName and
// returns the number of fields changed. Name fields (the six scene rows)
// match only when the whole trimmed field is one quoted literal; numeric
// fields match the literal argument of the five named numeric scene
// functions (including inside ToString(...) in string fields). Text inside
// other string literals is never touched, and a field whose result would
// exceed EventSheet::MaxExpressionLength is left unchanged.
std::size_t RenameSceneReferences(EventSheet& sheet, std::string_view oldName,
                                  std::string_view newName);

} // namespace eg
