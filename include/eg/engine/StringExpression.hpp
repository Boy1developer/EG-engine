#pragma once

#include <eg/engine/Expression.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace eg {

// The small string expression language for the string conditions: quoted
// literals (with \" and \\ escapes), '+' concatenation, SceneName(),
// CurrentSceneName(), PreviousSceneName(), SceneNameAt(index) and
// ToString(numericExpression). It is separate from the numeric language
// because the numeric compiler only knows numbers; this one folds constant
// terms at compile time and leaves the dynamic terms (a numeric ToString of
// a non-constant) for the runtime, which evaluates them into buffers
// reserved at Compile with a hard maximum of kMaxStringResultBytes.
inline constexpr std::size_t kMaxStringResultBytes = 4096;

struct StringExpressionError {
    std::string message;
    std::size_t column = 0; // 1-based position in the source text
};

struct CompiledStringExpression {
    struct Term {
        enum class Kind : std::uint8_t { Literal, SceneName, Number, SceneNameAt };
        Kind kind = Kind::Literal;
        std::string literal; // Literal only
        CompiledExpression number; // Number only
    };
    std::vector<Term> terms; // empty when isConstant
    bool isConstant = false;
    std::string constant; // the folded result when isConstant
};

bool CompileStringExpression(std::string_view text, const ExpressionContext& context,
                             std::string_view sceneName, std::string_view previousSceneName,
                             CompiledStringExpression& result,
                             StringExpressionError* error = nullptr);

// Number formatting shared by ToString(...) terms: the shortest form that
// reads back to the same float ("3", "1.5"). Non-finite values format as
// "inf"/"nan" text; callers that treat them as invalid check first.
std::string FormatStringNumber(float value);

} // namespace eg
