#pragma once

#include <eg/engine/EventSheet.hpp>
#include <eg/engine/ValueRange.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace eg {

class Scene;

// Hand-written expression language for event sheet fields: plain numbers and
// math with context values, functions and object properties. Compiled to a
// flat bytecode array so evaluation never allocates or does string work.
// Trigonometry is in degrees for consistency with the editor's rotation
// fields; deg()/rad() convert between degrees and radians.

enum class ExprOpCode : std::uint8_t {
    PushConstant,
    PushTimeDelta,
    PushTimeElapsed,
    PushTickCount,
    PushObject, // object id + property
    Add,
    Subtract,
    Multiply,
    Divide,
    Modulo,
    Power,
    Negate,
    Call,      // function + argument count
    Random,    // two arguments
    RandomInt, // two arguments
    PushMouse, // mouse channel in function (MouseChannel)
    PushScene, // scene query in function (SceneQuery), argument index in object
    Count,
};

// Pure math functions. random/randomInt are opcodes because they are never
// constant-folded and need the runtime's random state.
enum class ExprFunction : std::uint8_t {
    Abs,
    Sign,
    Sqrt,
    Pow,
    Exp,
    Ln,
    Log10,
    Sin,
    Cos,
    Tan,
    Asin,
    Acos,
    Atan,
    Atan2,
    Floor,
    Ceil,
    Round,
    Trunc,
    Frac,
    Min,
    Max,
    Clamp,
    Lerp,
    Mod,
    Deg,
    Rad,
    Wrap180,
    Wrap360,
    AngleDiff,
    AngleLerp,
    Azimuth,
    Elevation,
    Count,
};

// Mouse values read by a PushMouse op (stored in ExprOp::function).
enum class MouseChannel : std::uint8_t {
    X,
    Y,
    NX,
    NY,
    DX,
    DY,
    Wheel,
    GroundX,
    GroundZ,
    Count,
};

// Scene queries behind the numeric scene functions. PushScene ops carry the
// query in ExprOp::function and an index into CompiledExpression::sceneArguments
// (rewritten by the runtime into CompiledSheet::sceneQueryNames for the two
// dynamic queries). The constant queries are folded by the runtime at Compile.
enum class SceneQuery : std::uint8_t {
    LoadingProgress,
    Preloaded,
    Exists,
    Paused,
    Index,
    Count,
    StackDepth
};

struct SceneArgument {
    enum class Source : std::uint8_t { Literal, Current, Previous };
    SceneQuery query{}; // unused default; the parser always sets it
    Source source = Source::Literal;
    std::string literal; // Literal source only
};

struct ExprOp {
    ExprOpCode opcode = ExprOpCode::PushConstant;
    std::uint8_t function = 0;      // ExprFunction for Call, MouseChannel for PushMouse
    std::uint8_t operandCount = 0;  // argument count for Call/Random/RandomInt
    ObjectProperty property = ObjectProperty::PositionX;
    float constant = 0.0F;
    // Object id at parse time (obj(<id>).Prop). The runtime may rewrite it to
    // a dense object index when it compiles the sheet.
    std::uint64_t object = 0;
};

struct CompiledExpression {
    std::vector<ExprOp> code;
    std::vector<SceneArgument> sceneArguments; // PushScene argument table
    float constantValue = 0.0F;
    bool isConstant = false;
};

struct ExpressionError {
    std::string message;
    std::size_t column = 0; // 1-based position in the source text
};

enum class DiagnosticSeverity : std::uint8_t { Warning, Error };

// A non-blocking (warning) or blocking (error) finding from the range
// analysis. Plain English, one sentence.
struct ExpressionDiagnostic {
    DiagnosticSeverity severity = DiagnosticSeverity::Warning;
    std::string message;
    std::size_t column = 0;
};

struct ExpressionAnalysis {
    std::vector<ExpressionDiagnostic> diagnostics;
    ValueRange range{};
    bool HasError() const;
    bool HasWarning() const;
};

// Resolves an object name while parsing ("Cube 1".X or Cube1.X). Optional:
// when null, named object references are rejected; obj(<id>).X always works.
struct ExpressionContext {
    std::uint64_t (*resolveObject)(void* context, std::string_view name) = nullptr;
    void* objectContext = nullptr;
    // Test-only: skips constant folding so tests can compare the folded and
    // unfolded evaluation of the same expression. Never exposed in the UI.
    bool foldConstants = true;
};

// Values available while evaluating. randomState is the runtime's xorshift
// state (persists between ticks); when null, random uses a fixed seed.
struct ExpressionEnvironment {
    float timeDelta = 0.0F;
    float timeElapsed = 0.0F;
    std::uint64_t tickCount = 0;
    std::uint64_t* randomState = nullptr;
    // Current mouse snapshot; null means every mouse value reads 0.
    const MouseSnapshot* mouse = nullptr;
    float (*readObject)(void* context, std::uint64_t object, ObjectProperty property) = nullptr;
    void* objectContext = nullptr;
    // Scene query reader for PushScene ops; the index is into the caller's
    // own argument table (the runtime rewrites it to its shared name table).
    // Null means every scene query reads NaN (invalid), never a silent 0.
    float (*readScene)(void* context, SceneQuery query, std::uint64_t index) = nullptr;
    void* sceneContext = nullptr;
};

inline constexpr std::size_t kMaxExpressionNodes = 512;
inline constexpr std::size_t kMaxExpressionStackDepth = 64;

bool CompileExpression(std::string_view text, const ExpressionContext& context,
                       CompiledExpression& result, ExpressionError* error = nullptr,
                       ExpressionAnalysis* analysis = nullptr);
float EvaluateExpression(const CompiledExpression& expression,
                         const ExpressionEnvironment& environment);
// Evaluates a slice of already-compiled bytecode (the runtime shares one
// flat bytecode array between all expressions in a sheet).
float EvaluateExpression(const ExprOp* code, std::size_t length,
                         const ExpressionEnvironment& environment);

// Function list for the editor's expression palette.
struct ExpressionFunctionInfo {
    std::string_view name;
    std::uint8_t argumentCount = 0;
};
std::span<const ExpressionFunctionInfo> ExpressionFunctions();

// Converts between the stored form (object ids: obj(12).Y) and the displayed
// form (current names: "Cube 1".Y). Display conversion never fails; storage
// conversion reports unknown or ambiguous names.
std::string ToDisplayForm(std::string_view text, const Scene& scene);
bool ToStorageForm(std::string_view text, const Scene& scene, std::string& result,
                   std::string* error = nullptr);

} // namespace eg
