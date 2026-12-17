#pragma once

#include <eg/engine/EventSheet.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace eg {

class Scene;

// Row-level diagnostics: checks that need more than one expression (a
// comparison that can never succeed, a write that is provably impossible).
// Pure and cheap to cache; never called from the tick path.

enum class RowDiagnosticSeverity : std::uint8_t { Warning, Error };

struct RowDiagnostic {
    RowDiagnosticSeverity severity = RowDiagnosticSeverity::Warning;
    std::string message;
};

std::vector<RowDiagnostic> AnalyzeCondition(const Scene& scene, const Condition& condition);
std::vector<RowDiagnostic> AnalyzeAction(const Scene& scene, const Action& action);

} // namespace eg
