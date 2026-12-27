// Math-safety tests for the event system (see .codex/MATH_SAFETY_PLAN.md).
#include <eg/engine/EventAnalysis.hpp>
#include <eg/engine/EventCatalog.hpp>
#include <eg/engine/EventNumeric.hpp>
#include <eg/engine/EventRuntime.hpp>
#include <eg/engine/Expression.hpp>
#include <eg/engine/MathKernel.hpp>
#include <eg/engine/ObjectMetrics.hpp>
#include <eg/engine/Scene.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <limits>
#include <new>
#include <string>
#include <string_view>

namespace {
std::size_t g_allocationCount = 0;
bool g_countAllocations = false;
} // namespace

// Counts heap allocations while the zero-allocation soak runs.
void* operator new(const std::size_t size)
{
    if (g_countAllocations)
        ++g_allocationCount;
    if (void* pointer = std::malloc(size == 0 ? 1 : size))
        return pointer;
    throw std::bad_alloc();
}
void* operator new[](const std::size_t size) { return ::operator new(size); }
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { std::free(pointer); }

namespace {

void Check(const bool condition, const std::string_view message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool NearlyEqual(const float left, const float right, const float tolerance = 1.0e-4F)
{
    return std::abs(left - right) <= tolerance;
}

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kInfinity = std::numeric_limits<float>::infinity();

float EvaluateText(const std::string_view text)
{
    eg::CompiledExpression expression;
    eg::ExpressionError error;
    Check(eg::CompileExpression(text, {}, expression, &error),
          "expression compiles: " + std::string(text) + " - " + error.message);
    return eg::EvaluateExpression(expression, eg::ExpressionEnvironment{});
}

float NaNReader(void*, std::uint64_t, eg::ObjectProperty) { return kNaN; }
float InfinityReader(void*, std::uint64_t, eg::ObjectProperty) { return kInfinity; }

float EvaluateWith(const std::string_view text,
                   float (*reader)(void*, std::uint64_t, eg::ObjectProperty))
{
    eg::CompiledExpression expression;
    eg::ExpressionError error;
    Check(eg::CompileExpression(text, {}, expression, &error),
          "expression compiles: " + std::string(text) + " - " + error.message);
    eg::ExpressionEnvironment environment;
    environment.readObject = reader;
    return eg::EvaluateExpression(expression, environment);
}

void TestExactTrig()
{
    Check(eg::SinDeg(0.0F) == 0.0F && eg::SinDeg(180.0F) == 0.0F &&
              eg::SinDeg(360.0F) == 0.0F && eg::SinDeg(-180.0F) == 0.0F,
          "sin is exactly zero at 0, 180, 360 and -180");
    Check(eg::SinDeg(90.0F) == 1.0F && eg::SinDeg(270.0F) == -1.0F,
          "sin is exactly +/-1 at 90 and 270");
    Check(eg::CosDeg(90.0F) == 0.0F && eg::CosDeg(270.0F) == 0.0F,
          "cos is exactly zero at 90 and 270");
    Check(eg::CosDeg(0.0F) == 1.0F && eg::CosDeg(360.0F) == 1.0F &&
              eg::CosDeg(180.0F) == -1.0F,
          "cos is exact at 0, 360 and 180");
    Check(eg::TanDeg(0.0F) == 0.0F && eg::TanDeg(180.0F) == 0.0F,
          "tan is exactly zero at 0 and 180");
    Check(NearlyEqual(eg::TanDeg(45.0F), 1.0F), "tan(45) is 1");
    const float large = eg::SinDeg(1.0e7F);
    Check(std::isfinite(large) && large >= -1.0F && large <= 1.0F,
          "a huge angle is reduced and stays in range");
    Check(std::isnan(eg::SinDeg(kNaN)), "sin of NaN is NaN");
    Check(!(eg::CosDeg(90.0F) < 0.0F), "cos(90) is never negative");
    Check(eg::CosDeg(90.0F) == 0.0F, "cos(90) equals zero");
    Check(std::isnan(eg::TanDeg(90.0F)) && std::isnan(eg::TanDeg(270.0F)) &&
              std::isnan(eg::TanDeg(-90.0F)),
          "tan is undefined at 90 + 180k");
    Check(EvaluateText("sin(180)") == 0.0F, "the expression sin(180) is exactly zero");
    Check(EvaluateText("cos(90)") == 0.0F, "the expression cos(90) is exactly zero");
}

void TestStrictDomains()
{
    Check(eg::AsinDeg(1.0000005F) == 90.0F, "asin accepts 1 plus rounding slack");
    Check(std::isnan(eg::AsinDeg(1.01F)), "asin rejects 1.01");
    Check(std::isnan(eg::AcosDeg(-1.5F)), "acos rejects -1.5");
    Check(std::isnan(eg::AsinDeg(kInfinity)), "asin rejects infinity");
    Check(std::isnan(eg::AcosDeg(-kInfinity)), "acos rejects -infinity");
    Check(std::isnan(eg::AtanDeg(kInfinity)), "atan rejects infinity");
    Check(std::isnan(eg::Atan2Deg(0.0F, 0.0F)), "atan2(0, 0) is undefined");
    Check(NearlyEqual(eg::Atan2Deg(1.0F, 0.0F), 90.0F), "atan2(1, 0) is 90");

    Check(std::isnan(eg::SqrtStrict(-1.0F)) && std::isnan(eg::SqrtStrict(kInfinity)),
          "sqrt rejects negatives and infinity");
    Check(eg::SqrtStrict(4.0F) == 2.0F, "sqrt(4) is 2");
    Check(std::isnan(eg::LnStrict(0.0F)) && std::isnan(eg::LnStrict(-2.0F)) &&
              std::isnan(eg::LnStrict(kInfinity)),
          "ln rejects zero, negatives and infinity");
    Check(std::isnan(eg::Log10Strict(0.0F)), "log10(0) is undefined");
    Check(std::isnan(eg::ExpStrict(100.0F)), "exp overflow is NaN, not infinity");
    Check(std::isnan(eg::PowStrict(0.0F, -1.0F)), "zero to a negative power is undefined");
    Check(std::isnan(eg::PowStrict(-8.0F, 0.5F)), "a negative base needs an integer exponent");
    Check(eg::PowStrict(-8.0F, 3.0F) == -512.0F, "a negative base with an integer exponent works");
    Check(eg::PowStrict(0.0F, 0.0F) == 1.0F, "pow(0, 0) is 1");
    Check(std::isnan(eg::DivStrict(1.0F, 1.0e-13F)), "a tiny divisor is undefined");
    Check(std::isnan(eg::DivStrict(1.0F, 0.0F)), "division by zero is undefined");
    Check(std::isnan(eg::ModStrict(1.0F, 1.0e-13F)), "modulo by a tiny divisor is undefined");
}

void TestNaNPropagation()
{
    const char* expressions[] = {
        "max(0, obj(1).X)",  "min(obj(1).X, 0)", "min(0, obj(1).X)", "sign(obj(1).X)",
        "clamp(1, 0, obj(1).X)", "abs(obj(1).X)", "floor(obj(1).X)", "lerp(0, obj(1).X, 0.5)",
        "obj(1).X + 1",    "obj(1).X * 0",     "-obj(1).X",
    };
    for (const char* text : expressions) {
        const float result = EvaluateWith(text, NaNReader);
        Check(std::isnan(result), std::string("NaN propagates through ") + text);
    }
    // A finite value is never produced from an infinite one.
    Check(std::isnan(EvaluateWith("1/(obj(1).X)", InfinityReader)),
          "1/infinity is not silently zero");
    Check(std::isnan(EvaluateWith("atan(obj(1).X)", InfinityReader)),
          "atan(infinity) is not silently 90");
    Check(std::isnan(EvaluateWith("min(obj(1).X, 0)", InfinityReader)),
          "min(infinity, 0) does not launder infinity");
    Check(std::isnan(EvaluateWith("mod(1, obj(1).X)", InfinityReader)),
          "mod(1, infinity) does not launder infinity");
}

void TestUndefinedReadSkipsTheAction()
{
    eg::Scene scene;
    const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
    const std::uint64_t lightId = scene.AddDirectionalLight();
    eg::Event* event = scene.Events().AddEvent();
    eg::Action* action = scene.Events().AddAction(event->id);
    action->kind = eg::ActionKind::ObjectNumber;
    action->objectId = cubeId;
    action->property = eg::ObjectProperty::PositionX;
    action->modify = eg::ModifyOp::Set;
    action->args = {"obj(" + std::to_string(lightId) + ").Width + 42"};
    eg::EventRuntime runtime;
    runtime.Start(scene, {});
    runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
    Check(scene.FindObject(cubeId)->transform.position.x == 0.0F,
          "an undefined property read is NaN, so the action is skipped (not 0 + 42)");
}

void TestRuntimeModuloEpsilon()
{
    eg::Scene scene;
    const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
    eg::Event* event = scene.Events().AddEvent();
    eg::Action* action = scene.Events().AddAction(event->id);
    action->kind = eg::ActionKind::ObjectNumber;
    action->objectId = cubeId;
    action->property = eg::ObjectProperty::PositionX;
    action->modify = eg::ModifyOp::Set;
    action->args = {"1 % 1e-13"};
    std::size_t logged = 0;
    eg::EventRuntimeSettings settings;
    settings.logSink = [](void* context, const eg::EventLogEntry&) {
        ++*static_cast<std::size_t*>(context);
    };
    settings.logContext = &logged;
    eg::EventRuntime runtime;
    runtime.Start(scene, settings);
    runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
    Check(scene.FindObject(cubeId)->transform.position.x == 0.0F,
          "a modulo by a tiny divisor does not write a value");
}

// The M0 benchmark from the plan: Release, 1000 events with arithmetic/trig
// expressions over 2000 objects, 600 ticks. Printed, never asserted; the M7
// performance gate compares it with the recorded baseline.
void BenchmarkExpressions()
{
    eg::Scene scene;
    for (int index = 0; index < 2000; ++index)
        scene.AddObject(eg::ObjectType::Cube);
    for (int index = 0; index < 1000; ++index) {
        const std::uint64_t objectId =
            scene.Objects()[static_cast<std::size_t>(index) % 2000].id;
        const std::string id = std::to_string(objectId);
        eg::Event* event = scene.Events().AddEvent();
        eg::Condition* condition = scene.Events().AddCondition(event->id);
        condition->kind = eg::ConditionKind::ObjectNumber;
        condition->objectId = objectId;
        condition->property = eg::ObjectProperty::PositionX;
        condition->compare = eg::CompareOp::Greater;
        condition->value = "sin(obj(" + id + ").Yaw) * 100 - 50";
        eg::Action* action = scene.Events().AddAction(event->id);
        action->kind = eg::ActionKind::ObjectNumber;
        action->objectId = objectId;
        action->property = eg::ObjectProperty::PositionX;
        action->modify = eg::ModifyOp::Add;
        action->args = {"cos(TimeDelta * 90) * 2 + sqrt(abs(obj(" + id + ").Y)) / (1 + obj(" + id +
            ").Width)"};
    }
    eg::EventRuntime runtime;
    runtime.Start(scene, {});
    constexpr int kTicks = 600;
    const auto start = std::chrono::steady_clock::now();
    for (int tick = 0; tick < kTicks; ++tick)
        runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
    const auto end = std::chrono::steady_clock::now();
    const double nanoseconds = std::chrono::duration<double, std::nano>(end - start).count();
    std::cout << "Benchmark: " << nanoseconds / kTicks
              << " ns/tick (1000 events, 2000 objects, 600 ticks)\n";
}

void TestConstantErrors()
{
    const char* invalid[] = {
        "1/0",   "1/(3-3)", "5 % 0",   "mod(3, 0)", "sqrt(-1)", "sqrt(1-2)", "ln(0)",
        "ln(-2)", "log10(0)", "asin(2)", "acos(-1.5)", "tan(90)", "tan(270)",
        "pow(-8, 0.5)", "pow(0, -1)", "exp(100)", "1e30*1e30", "-1e30*1e30",
        "atan2(0, 0)",
    };
    for (const char* text : invalid) {
        eg::CompiledExpression expression;
        eg::ExpressionError error;
        Check(!eg::CompileExpression(text, {}, expression, &error),
              std::string("rejected at compile time: ") + text);
        Check(!error.message.empty() && error.column > 0,
              std::string("the error has a message and a column: ") + text);
        Check(error.message.find("NaN") == std::string::npos &&
                  error.message.find("Infinity") == std::string::npos,
              std::string("the message avoids jargon: ") + error.message);
    }
}

void TestConstantFoldingMatchesEvaluation()
{
    struct Case {
        const char* text;
        float expected;
        bool exact;
    };
    const Case cases[] = {
        {"sqrt(0)", 0.0F, true},      {"sqrt(4)", 2.0F, true},
        {"ln(1)", 0.0F, true},        {"log10(1000)", 3.0F, true},
        {"asin(1)", 90.0F, true},     {"acos(-1)", 180.0F, true},
        {"tan(45)", 1.0F, false},     {"tan(89.999)", 0.0F, false},
        {"pow(-8, 3)", -512.0F, true}, {"pow(2, 0.5)", 0.0F, false},
        {"pow(0, 0)", 1.0F, true},    {"exp(88)", 0.0F, false},
        {"1e30*10", 1.0e31F, true},   {"5 % 3", 2.0F, true},
        {"-7 % 3", -1.0F, true},      {"atan2(0, 1)", 0.0F, true},
        {"atan2(1, 0)", 90.0F, true},
    };
    eg::ExpressionContext noFold;
    noFold.foldConstants = false;
    for (const Case& item : cases) {
        eg::CompiledExpression folded;
        eg::ExpressionError error;
        Check(eg::CompileExpression(item.text, {}, folded, &error),
              std::string("valid expression compiles: ") + item.text + " - " + error.message);
        const float foldedValue = eg::EvaluateExpression(folded, eg::ExpressionEnvironment{});
        Check(std::isfinite(foldedValue),
              std::string("valid expression is finite: ") + item.text);
        if (item.exact)
            Check(NearlyEqual(foldedValue, item.expected),
                  std::string("value: ") + item.text);
        eg::CompiledExpression unfolded;
        Check(eg::CompileExpression(item.text, noFold, unfolded, &error),
              std::string("valid expression compiles unfolded: ") + item.text);
        const float unfoldedValue =
            eg::EvaluateExpression(unfolded, eg::ExpressionEnvironment{});
        Check(foldedValue == unfoldedValue ||
                  (std::isnan(foldedValue) && std::isnan(unfoldedValue)),
              std::string("folded and unfolded agree: ") + item.text);
    }
}

void TestAnalysis()
{
    const auto compileWith = [](const std::string_view text, eg::ExpressionAnalysis& analysis) {
        eg::CompiledExpression expression;
        eg::ExpressionError error;
        return eg::CompileExpression(text, {}, expression, &error, &analysis);
    };

    for (const char* text : {"1/(0*obj(1).X)", "sqrt(-1-abs(obj(1).X))",
                             "ln(-abs(obj(1).X))", "ln(0*obj(1).X)", "asin(2+abs(obj(1).X))",
                             "exp(100+abs(obj(1).X))"}) {
        eg::ExpressionAnalysis analysis;
        Check(!compileWith(text, analysis), std::string("analysis rejects: ") + text);
        Check(analysis.HasError(), std::string("the rejection is an error: ") + text);
    }
    {
        // Without the analysis the same expression still compiles: the
        // run-time path does not pay for ranges.
        eg::CompiledExpression expression;
        eg::ExpressionError error;
        Check(eg::CompileExpression("1/(0*obj(1).X)", {}, expression, &error),
              "without analysis the expression compiles");
    }

    const char* warnings[] = {
        "1/(obj(1).X - 5)", "1/obj(1).Width", "10 % obj(1).Width", "sqrt(obj(1).X)",
        "ln(obj(1).Y)", "log10(obj(1).Z)", "asin(obj(1).X)", "acos(obj(1).X/2)",
        "tan(obj(1).Yaw)", "pow(obj(1).X, 0.5)", "pow(0, obj(1).X)", "exp(obj(1).X)",
        "atan2(obj(1).X, obj(1).Y)",
    };
    for (const char* text : warnings) {
        eg::ExpressionAnalysis analysis;
        Check(compileWith(text, analysis), std::string("warning expression compiles: ") + text);
        Check(analysis.HasWarning() && !analysis.HasError(),
              std::string("expected only a warning: ") + text);
    }

    const char* quiet[] = {
        "1/(1+obj(1).Width)", "1/TimeDelta", "sqrt(abs(obj(1).X))", "sqrt(obj(1).Width)",
        "ln(1+abs(obj(1).X))", "asin(sin(obj(1).X))", "acos(cos(obj(1).X))", "tan(45)",
        "pow(abs(obj(1).X), 0.5)", "pow(2, clamp(obj(1).X, 0, 10))",
        "1/max(obj(1).Width, 0.001)", "1/clamp(obj(1).X, 0.1, 5)",
        "sin(obj(1).X)*cos(obj(1).Y)",
    };
    for (const char* text : quiet) {
        eg::ExpressionAnalysis analysis;
        Check(compileWith(text, analysis), std::string("quiet expression compiles: ") + text);
        Check(!analysis.HasWarning() && !analysis.HasError(),
              std::string("expected no diagnostics: ") + text);
    }

    {
        eg::ExpressionAnalysis analysis;
        Check(compileWith("obj(1).Yaw", analysis), "a rotation range compiles");
        Check(analysis.range.lo == -180.0F && analysis.range.hi == 180.0F,
              "a rotation reads in [-180, 180]");
    }
}

struct ExpressionGenerator {
    std::uint64_t state = 0x2545f4914f6cdd1dULL;

    std::uint32_t Next()
    {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        return static_cast<std::uint32_t>((state * 2685821657736338717ULL) >> 32);
    }
    int Pick(const int count) { return static_cast<int>(Next() % static_cast<std::uint32_t>(count)); }
};

std::string GenerateExpression(ExpressionGenerator& generator, const int depth)
{
    if (depth <= 0 || generator.Pick(3) == 0) {
        switch (generator.Pick(10)) {
        case 0: return "0";
        case 1: return "1";
        case 2: return "-1";
        case 3: return "0.5";
        case 4: return "45";
        case 5: return "90";
        case 6: return "obj(1).X";
        case 7: return "obj(1).Width";
        case 8: return "obj(1).Yaw";
        default: return "TimeDelta";
        }
    }
    if (generator.Pick(2) == 0) {
        static const char* binary[] = {"+", "-", "*", "/", "%", "^"};
        const std::string left = GenerateExpression(generator, depth - 1);
        const std::string right = GenerateExpression(generator, depth - 1);
        return "(" + left + " " + binary[generator.Pick(6)] + " " + right + ")";
    }
    struct Function {
        const char* name;
        int arity;
    };
    static const Function functions[] = {
        {"abs", 1},     {"sign", 1},  {"sqrt", 1},  {"sin", 1},   {"cos", 1},
        {"tan", 1},     {"asin", 1},  {"acos", 1},  {"atan", 1},  {"ln", 1},
        {"log10", 1},   {"exp", 1},   {"floor", 1}, {"frac", 1},  {"pow", 2},
        {"atan2", 2},   {"mod", 2},   {"min", 2},   {"max", 2},   {"clamp", 3},
        {"lerp", 3},    {"wrap180", 1}, {"angleDiff", 2}, {"azimuth", 2}, {"elevation", 3},
    };
    const Function& function =
        functions[generator.Pick(static_cast<int>(std::size(functions)))];
    std::string text = std::string(function.name) + "(";
    for (int index = 0; index < function.arity; ++index) {
        if (index != 0)
            text += ", ";
        text += GenerateExpression(generator, depth - 1);
    }
    return text + ")";
}

// Environment values stay inside the declared property ranges (no NaN, no
// overflow-sized magnitudes), so any NaN result is a domain violation the
// analysis should have flagged.
float RangeReader(void* context, std::uint64_t, eg::ObjectProperty property)
{
    auto& generator = *static_cast<ExpressionGenerator*>(context);
    const eg::ValueRange range = eg::PropertyRange(property);
    float value = 0.5F;
    switch (generator.Pick(8)) {
    case 0: value = 0.0F; break;
    case 1: value = 1.0F; break;
    case 2: value = -1.0F; break;
    case 3: value = 1.0e-13F; break;
    case 4: value = -1.0e-13F; break;
    case 5: value = 1.0e6F; break;
    case 6: value = -1.0e6F; break;
    default: value = 0.5F; break;
    }
    return (std::max)(range.lo, (std::min)(range.hi, value));
}

void TestAnalysisSoundness()
{
    ExpressionGenerator generator;
    int checked = 0;
    for (int sample = 0; sample < 300; ++sample) {
        const std::string text = GenerateExpression(generator, 4);
        eg::CompiledExpression expression;
        eg::ExpressionError error;
        eg::ExpressionAnalysis analysis;
        if (!eg::CompileExpression(text, {}, expression, &error, &analysis))
            continue; // Errors are stricter than soundness requires.
        if (analysis.HasWarning())
            continue;
        ++checked;
        for (int environmentIndex = 0; environmentIndex < 200; ++environmentIndex) {
            eg::ExpressionEnvironment environment;
            environment.timeDelta = 1.0F / 60.0F; // inside the declared (0, 1] range
            environment.readObject = RangeReader;
            environment.objectContext = &generator;
            const float value = eg::EvaluateExpression(expression, environment);
            if (std::isnan(value)) {
                std::cerr << "unsound analysis: no diagnostics but NaN for " << text << '\n';
                Check(false, "the analysis never misses a domain violation");
            }
        }
    }
    Check(checked > 20, "the soundness test checked a meaningful number of expressions");
}

void AddFiringAction(eg::Scene& scene, eg::Event* event, const std::uint64_t objectId)
{
    eg::Action* action = scene.Events().AddAction(event->id);
    action->kind = eg::ActionKind::ObjectNumber;
    action->objectId = objectId;
    action->property = eg::ObjectProperty::PositionX;
    action->modify = eg::ModifyOp::Set;
    action->args = {"1"};
}

struct EventFixture {
    eg::Event* event = nullptr;
    eg::Condition* condition = nullptr;
    eg::Action* action = nullptr;
};

EventFixture AddEventFixture(eg::Scene& scene)
{
    EventFixture fixture;
    fixture.event = scene.Events().AddEvent();
    fixture.condition = scene.Events().AddCondition(fixture.event->id);
    fixture.action = scene.Events().AddAction(fixture.event->id);
    return fixture;
}

void TestInvalidConditionsNeverFire()
{
    const auto nanValueFor = [](const std::uint64_t objectId) {
        return "sqrt(obj(" + std::to_string(objectId) + ").X - 100)";
    };
    for (const bool negate : {false, true}) {
        {
            eg::Scene scene;
            const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
            eg::Event* event = scene.Events().AddEvent();
            eg::Condition* condition = scene.Events().AddCondition(event->id);
            condition->kind = eg::ConditionKind::ObjectNumber;
            condition->objectId = cubeId;
            condition->property = eg::ObjectProperty::PositionX;
            condition->compare = eg::CompareOp::Less;
            condition->value = nanValueFor(cubeId);
            condition->negate = negate;
            AddFiringAction(scene, event, cubeId);
            eg::EventRuntime runtime;
            runtime.Start(scene, {});
            runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
            Check(scene.FindObject(cubeId)->transform.position.x == 0.0F,
                  "an invalid object value never fires, even under NOT");
        }
        {
            eg::Scene scene;
            const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
            const std::uint64_t sphereId = scene.AddObject(eg::ObjectType::Sphere).id;
            eg::Event* event = scene.Events().AddEvent();
            eg::Condition* condition = scene.Events().AddCondition(event->id);
            condition->kind = eg::ConditionKind::ObjectDistance;
            condition->objectId = cubeId;
            condition->otherObjectId = sphereId;
            condition->compare = eg::CompareOp::Greater;
            condition->value = nanValueFor(cubeId);
            condition->negate = negate;
            AddFiringAction(scene, event, cubeId);
            eg::EventRuntime runtime;
            runtime.Start(scene, {});
            runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
            Check(scene.FindObject(cubeId)->transform.position.x == 0.0F,
                  "an invalid distance never fires, even under NOT");
        }
        {
            eg::Scene scene;
            const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
            eg::Event* event = scene.Events().AddEvent();
            eg::Condition* condition = scene.Events().AddCondition(event->id);
            condition->kind = eg::ConditionKind::ObjectAngle;
            condition->objectId = cubeId;
            condition->axis = 1;
            condition->compare = eg::CompareOp::Greater;
            condition->value = nanValueFor(cubeId);
            condition->negate = negate;
            AddFiringAction(scene, event, cubeId);
            eg::EventRuntime runtime;
            runtime.Start(scene, {});
            runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
            Check(scene.FindObject(cubeId)->transform.position.x == 0.0F,
                  "an invalid angle value never fires, even under NOT");
        }
        {
            eg::Scene scene;
            const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
            const std::uint64_t sphereId = scene.AddObject(eg::ObjectType::Sphere).id;
            eg::Event* event = scene.Events().AddEvent();
            eg::Condition* condition = scene.Events().AddCondition(event->id);
            condition->kind = eg::ConditionKind::ObjectFacingObject;
            condition->objectId = cubeId;
            condition->otherObjectId = sphereId;
            condition->axis = 2;
            condition->compare = eg::CompareOp::Less;
            condition->value = "10";
            condition->negate = negate;
            AddFiringAction(scene, event, cubeId);
            eg::EventRuntime runtime;
            runtime.Start(scene, {});
            runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
            Check(scene.FindObject(cubeId)->transform.position.x == 0.0F,
                  "a zero-length facing direction never fires, even under NOT");
        }
        {
            eg::Scene scene;
            const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
            const std::uint64_t sphereId = scene.AddObject(eg::ObjectType::Sphere).id;
            eg::Event* event = scene.Events().AddEvent();
            eg::Condition* condition = scene.Events().AddCondition(event->id);
            condition->kind = eg::ConditionKind::ObjectAngleBetween;
            condition->objectId = cubeId;
            condition->otherObjectId = sphereId;
            condition->compare = eg::CompareOp::Less;
            condition->value = nanValueFor(cubeId);
            condition->negate = negate;
            AddFiringAction(scene, event, cubeId);
            eg::EventRuntime runtime;
            runtime.Start(scene, {});
            runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
            Check(scene.FindObject(cubeId)->transform.position.x == 0.0F,
                  "an invalid rotation difference never fires, even under NOT");
        }
        {
            eg::Scene scene;
            const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
            eg::Event* event = scene.Events().AddEvent();
            eg::Condition* condition = scene.Events().AddCondition(event->id);
            condition->kind = eg::ConditionKind::ObjectNumber;
            condition->objectId = 999; // missing object -> AlwaysFalse
            condition->value = "0";
            condition->negate = negate;
            AddFiringAction(scene, event, cubeId);
            eg::EventRuntime runtime;
            runtime.Start(scene, {});
            runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
            Check(scene.FindObject(cubeId)->transform.position.x == 0.0F,
                  "a missing object never fires, even under NOT");
        }
    }
    {
        // A real condition under NOT still works.
        eg::Scene scene;
        const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
        eg::Event* event = scene.Events().AddEvent();
        eg::Condition* condition = scene.Events().AddCondition(event->id);
        condition->kind = eg::ConditionKind::ObjectNumber;
        condition->objectId = cubeId;
        condition->property = eg::ObjectProperty::PositionX;
        condition->compare = eg::CompareOp::Greater;
        condition->value = "5";
        condition->negate = true;
        AddFiringAction(scene, event, cubeId);
        eg::EventRuntime runtime;
        runtime.Start(scene, {});
        runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
        Check(scene.FindObject(cubeId)->transform.position.x == 1.0F,
              "a valid condition under NOT still fires");
    }
}

void TestInvalidConditionLogsOnce()
{
    eg::Scene scene;
    const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
    const EventFixture fixture = AddEventFixture(scene);
    fixture.condition->kind = eg::ConditionKind::ObjectNumber;
    fixture.condition->objectId = cubeId;
    fixture.condition->property = eg::ObjectProperty::PositionX;
    fixture.condition->compare = eg::CompareOp::Less;
    fixture.condition->value = "sqrt(obj(" + std::to_string(cubeId) + ").X - 100)";
    fixture.action->kind = eg::ActionKind::ObjectNumber;
    fixture.action->objectId = cubeId;
    fixture.action->args = {"1"};
    std::size_t invalidLogged = 0;
    eg::EventRuntimeSettings settings;
    settings.logSink = [](void* context, const eg::EventLogEntry& entry) {
        if (entry.kind == eg::EventLogKind::InvalidCondition)
            ++*static_cast<std::size_t*>(context);
    };
    settings.logContext = &invalidLogged;
    eg::EventRuntime runtime;
    runtime.Start(scene, settings);
    for (int tick = 0; tick < 100; ++tick)
        runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
    Check(invalidLogged == 1, "an invalid condition is logged once per row, not per tick");
}

void TestDroppedRowIsReported()
{
    eg::Scene scene;
    const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
    eg::Event* event = scene.Events().AddEvent();
    eg::Action* action = scene.Events().AddAction(event->id);
    action->kind = eg::ActionKind::ObjectNumber;
    action->objectId = cubeId;
    action->args = {"1 +"}; // invalid expression, bypassing the UI
    const std::uint64_t actionId = action->id;
    std::uint64_t droppedId = 0;
    std::size_t dropped = 0;
    eg::EventRuntimeSettings settings;
    settings.logSink = [](void* context, const eg::EventLogEntry& entry) {
        if (entry.kind != eg::EventLogKind::DroppedRow)
            return;
        auto& target = *static_cast<std::pair<std::uint64_t*, std::size_t*>*>(context);
        *target.first = entry.rowId;
        ++*target.second;
    };
    std::pair<std::uint64_t*, std::size_t*> context{&droppedId, &dropped};
    settings.logContext = &context;
    eg::EventRuntime runtime;
    runtime.Start(scene, settings);
    Check(dropped == 1 && droppedId == actionId,
          "a row that fails to compile is reported at Start");
}

void TestObjectWriteDomains()
{
    eg::SceneObject object;
    object.type = eg::ObjectType::Cube;
    object.transform.scale = {1.0F, 1.0F, 1.0F};
    const eg::Vec3 original = object.transform.scale;
    Check(!eg::WriteObjectProperty(object, eg::ObjectProperty::Width, eg::ModifyOp::Set, -5.0F,
                                   {}),
          "a negative width is refused");
    Check(object.transform.scale == original, "the refused write leaves the scale untouched");
    Check(!eg::WriteObjectProperty(object, eg::ObjectProperty::Width, eg::ModifyOp::Set, 0.0F,
                                   {}),
          "a zero width is refused");
    Check(!eg::WriteObjectProperty(object, eg::ObjectProperty::Width, eg::ModifyOp::Multiply,
                                   -1.0F, {}),
          "multiplying a width by -1 is refused");
    Check(!eg::WriteObjectProperty(object, eg::ObjectProperty::ScaleX, eg::ModifyOp::Set, 0.0F,
                                   {}),
          "a zero scale is refused");
    Check(!eg::WriteObjectProperty(object, eg::ObjectProperty::ScaleX, eg::ModifyOp::Set,
                                   1.0e-9F, {}),
          "a degenerate scale is refused");
    Check(object.transform.scale == original, "every refused write left the scale untouched");
    Check(eg::WriteObjectProperty(object, eg::ObjectProperty::ScaleX, eg::ModifyOp::Set, -2.0F,
                                  {}) &&
              object.transform.scale.x == -2.0F,
          "a negative scale is accepted (it mirrors)");
}

void TestRuntimeWriteDomains()
{
    {
        eg::Scene scene;
        const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
        const EventFixture fixture = AddEventFixture(scene);
        fixture.event->conditions.clear();
        fixture.action->kind = eg::ActionKind::SetSize;
        fixture.action->objectId = cubeId;
        fixture.action->args = {"1", "-1", "1"};
        eg::EventRuntime runtime;
        runtime.Start(scene, {});
        runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
        Check(scene.FindObject(cubeId)->transform.scale == eg::Vec3{1.0F, 1.0F, 1.0F},
              "a set size with a negative axis is refused as a whole");
    }
    {
        eg::Scene scene;
        const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
        const EventFixture fixture = AddEventFixture(scene);
        fixture.event->conditions.clear();
        fixture.action->kind = eg::ActionKind::SetScale;
        fixture.action->objectId = cubeId;
        fixture.action->args = {"1", "0", "1"};
        eg::EventRuntime runtime;
        runtime.Start(scene, {});
        runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
        Check(scene.FindObject(cubeId)->transform.scale == eg::Vec3{1.0F, 1.0F, 1.0F},
              "a zero scale is refused");
    }
    {
        eg::Scene scene;
        const std::uint64_t cubeId = scene.AddObject(eg::ObjectType::Cube).id;
        const EventFixture fixture = AddEventFixture(scene);
        fixture.event->conditions.clear();
        fixture.action->kind = eg::ActionKind::ObjectNumber;
        fixture.action->objectId = cubeId;
        fixture.action->property = eg::ObjectProperty::PositionX;
        fixture.action->modify = eg::ModifyOp::Add;
        fixture.action->args = {"1e8"};
        std::size_t outOfRange = 0;
        eg::EventRuntimeSettings settings;
        settings.logSink = [](void* context, const eg::EventLogEntry& entry) {
            if (entry.kind == eg::EventLogKind::OutOfRange)
                ++*static_cast<std::size_t*>(context);
        };
        settings.logContext = &outOfRange;
        eg::EventRuntime runtime;
        runtime.Start(scene, settings);
        runtime.Tick(scene, 1.0F / 60.0F, eg::InputSnapshot{});
        Check(scene.FindObject(cubeId)->transform.position.x == 0.0F,
              "an out-of-range write is refused");
        Check(outOfRange == 1, "an out-of-range write is logged as such");
    }
}

void TestLightPropertyDomains()
{
    eg::SceneObject light;
    light.type = eg::ObjectType::DirectionalLight;
    eg::DirectionalLight& settings = light.directionalLight;

    // The clamping ranges are the ones the expression analysis sees.
    Check(eg::PropertyRange(eg::ObjectProperty::LightIntensity).lo == 0.0F &&
              eg::PropertyRange(eg::ObjectProperty::LightIntensity).hi == 16.0F,
          "the intensity range is [0, 16]");
    Check(eg::PropertyRange(eg::ObjectProperty::LightShadowBias).hi == 0.1F,
          "the shadow bias range ends at 0.1");

    bool clamped = false;
    Check(eg::WriteObjectProperty(light, eg::ObjectProperty::LightIntensity, eg::ModifyOp::Set,
                                  100.0F, {}, &clamped) && clamped &&
              settings.intensity == 16.0F,
          "an out-of-range intensity is clamped, never written raw");
    settings.shadowBias = 0.05F;
    Check(eg::WriteObjectProperty(light, eg::ObjectProperty::LightShadowBias, eg::ModifyOp::Add,
                                  1.0F, {}, &clamped) && clamped &&
              NearlyEqual(settings.shadowBias, 0.1F),
          "an out-of-range shadow bias add is clamped");

    // A non-finite value or an invalid operation is refused, not clamped.
    const float before = settings.intensity;
    Check(!eg::WriteObjectProperty(light, eg::ObjectProperty::LightIntensity, eg::ModifyOp::Set,
                                   kNaN, {}),
          "NaN light writes are refused");
    Check(!eg::WriteObjectProperty(light, eg::ObjectProperty::LightIntensity,
                                   eg::ModifyOp::Divide, 0.0F, {}),
          "light divides by zero are refused");
    Check(settings.intensity == before, "refused light writes leave the value unchanged");

    // A comparison that the range makes impossible is flagged.
    eg::Scene scene;
    eg::Condition condition;
    condition.kind = eg::ConditionKind::ObjectNumber;
    condition.property = eg::ObjectProperty::LightIntensity;
    condition.compare = eg::CompareOp::Equal;
    condition.value = "20";
    Check(!eg::AnalyzeCondition(scene, condition).empty(),
          "an intensity equal to 20 is flagged");
    condition.value = "8";
    Check(eg::AnalyzeCondition(scene, condition).empty(),
          "a possible intensity is quiet");
}

void TestRowAnalysis()
{
    eg::Scene scene;
    const auto conditionDiagnostics = [&scene](const eg::ConditionKind kind,
                                               const eg::ObjectProperty property,
                                               const eg::CompareOp compare,
                                               const char* value, const bool negate = false) {
        eg::Condition condition;
        condition.kind = kind;
        condition.property = property;
        condition.compare = compare;
        condition.value = value;
        condition.negate = negate;
        return eg::AnalyzeCondition(scene, condition);
    };

    Check(conditionDiagnostics(eg::ConditionKind::ObjectDistance, eg::ObjectProperty::PositionX,
                               eg::CompareOp::Less, "-3").size() == 1,
          "a distance below a negative number is flagged");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectNumber, eg::ObjectProperty::Width,
                               eg::CompareOp::Equal, "-2").size() == 1,
          "a width equal to a negative number is flagged");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectNumber, eg::ObjectProperty::RotationY,
                               eg::CompareOp::Equal, "270").size() == 1,
          "a rotation compared with 270 is flagged");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectFacingObject,
                               eg::ObjectProperty::PositionX, eg::CompareOp::Less,
                               "-1").size() == 1,
          "a facing angle below zero is flagged");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectAngleBetween,
                               eg::ObjectProperty::PositionX, eg::CompareOp::Greater,
                               "200").size() == 1,
          "an orientation difference above 180 is flagged");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectNumber, eg::ObjectProperty::Width,
                               eg::CompareOp::GreaterEqual, "-1").size() == 1,
          "a comparison decided by the value range is flagged");

    Check(conditionDiagnostics(eg::ConditionKind::ObjectDistance, eg::ObjectProperty::PositionX,
                               eg::CompareOp::Less, "3").empty(),
          "a possible distance is quiet");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectNumber, eg::ObjectProperty::Width,
                               eg::CompareOp::Equal, "2").empty(),
          "a possible width is quiet");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectNumber, eg::ObjectProperty::RotationY,
                               eg::CompareOp::Equal, "90").empty(),
          "a possible rotation is quiet");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectFacingObject,
                               eg::ObjectProperty::PositionX, eg::CompareOp::Less,
                               "90").empty(),
          "a possible facing angle is quiet");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectNumber, eg::ObjectProperty::PositionX,
                               eg::CompareOp::Less, "5").empty(),
          "an unbounded property is quiet");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectNumber, eg::ObjectProperty::Opacity,
                               eg::CompareOp::Greater, "1").size() == 1,
          "an opacity above one is flagged");
    Check(conditionDiagnostics(eg::ConditionKind::ObjectNumber, eg::ObjectProperty::Opacity,
                               eg::CompareOp::Less, "1").empty(),
          "a possible opacity comparison is quiet");

    const auto materialConditionDiagnostics = [&scene](const eg::ConditionKind kind,
                                                       const std::string_view property,
                                                       const eg::CompareOp compare,
                                                       const char* value) {
        eg::Condition condition;
        condition.kind = kind;
        condition.materialProperty = eg::MaterialPropertyIndex(property);
        condition.compare = compare;
        condition.value = value;
        return eg::AnalyzeCondition(scene, condition);
    };
    Check(materialConditionDiagnostics(eg::ConditionKind::MaterialNumber, "roughness",
                                       eg::CompareOp::Less, "-1").size() == 1,
          "a roughness below zero is flagged");
    Check(materialConditionDiagnostics(eg::ConditionKind::MaterialNumber, "roughness",
                                       eg::CompareOp::Less, "0.5").empty(),
          "a possible roughness comparison is quiet");
    Check(materialConditionDiagnostics(eg::ConditionKind::MaterialColor, "baseColor",
                                       eg::CompareOp::GreaterEqual, "2").size() == 1,
          "a color channel above one is flagged");
    Check(materialConditionDiagnostics(eg::ConditionKind::MaterialNumber, "albedoMap",
                                       eg::CompareOp::Less, "-1").empty(),
          "a mismatched property type is not analyzed");

    const auto actionDiagnostics = [&scene](const eg::ActionKind kind,
                                            const eg::ObjectProperty property,
                                            const eg::ModifyOp modify,
                                            std::vector<std::string> args) {
        eg::Action action;
        action.kind = kind;
        action.property = property;
        action.modify = modify;
        action.args = std::move(args);
        return eg::AnalyzeAction(scene, action);
    };
    const auto hasError = [](const std::vector<eg::RowDiagnostic>& diagnostics) {
        for (const eg::RowDiagnostic& diagnostic : diagnostics) {
            if (diagnostic.severity == eg::RowDiagnosticSeverity::Error)
                return true;
        }
        return false;
    };

    Check(hasError(actionDiagnostics(eg::ActionKind::ObjectNumber, eg::ObjectProperty::PositionX,
                                    eg::ModifyOp::Divide, {"0"})),
          "dividing by a constant zero is an error");
    Check(hasError(actionDiagnostics(eg::ActionKind::ObjectNumber, eg::ObjectProperty::Width,
                                    eg::ModifyOp::Set, {"-5"})),
          "setting a negative width is an error");
    Check(hasError(actionDiagnostics(eg::ActionKind::ObjectNumber, eg::ObjectProperty::Width,
                                    eg::ModifyOp::Multiply, {"-1"})),
          "multiplying a width by -1 is an error");
    Check(hasError(actionDiagnostics(eg::ActionKind::ObjectNumber, eg::ObjectProperty::ScaleX,
                                    eg::ModifyOp::Set, {"1e-9"})),
          "a degenerate scale is an error");
    Check(hasError(actionDiagnostics(eg::ActionKind::SetSize, eg::ObjectProperty::Width,
                                    eg::ModifyOp::Set, {"1", "-1", "1"})),
          "a set size with a negative axis is an error");
    Check(hasError(actionDiagnostics(eg::ActionKind::SetScale, eg::ObjectProperty::Scale,
                                    eg::ModifyOp::Set, {"1", "0", "1"})),
          "a set scale with a zero axis is an error");
    Check(hasError(actionDiagnostics(eg::ActionKind::ObjectNumber,
                                    eg::ObjectProperty::PositionX, eg::ModifyOp::Add,
                                    {"1e8"})),
          "a position beyond the transform limit is an error");

    const auto materialActionDiagnostics = [&scene](const eg::ActionKind kind,
                                                     const std::string_view property,
                                                     const eg::ModifyOp modify,
                                                     std::vector<std::string> args) {
        eg::Action action;
        action.kind = kind;
        action.materialProperty = eg::MaterialPropertyIndex(property);
        action.modify = modify;
        action.args = std::move(args);
        return eg::AnalyzeAction(scene, action);
    };
    Check(hasError(materialActionDiagnostics(eg::ActionKind::TweenMaterialNumber, "roughness",
                                             eg::ModifyOp::Set, {"0.5", "0"})),
          "a tween with a zero duration is an error");
    Check(materialActionDiagnostics(eg::ActionKind::SetMaterialNumber, "roughness",
                                    eg::ModifyOp::Set, {"0.5"}).empty(),
          "a possible material write is quiet");
    Check(materialActionDiagnostics(eg::ActionKind::SetMaterialNumber, "roughness",
                                    eg::ModifyOp::Set, {"2"}).size() == 1,
          "a material write above the range is clamped");
    Check(hasError(materialActionDiagnostics(eg::ActionKind::SetMaterialNumber, "roughness",
                                             eg::ModifyOp::Divide, {"0"})),
          "dividing a material value by zero is an error");

    Check(actionDiagnostics(eg::ActionKind::ObjectNumber, eg::ObjectProperty::PositionX,
                            eg::ModifyOp::Divide, {"2"}).empty(),
          "a safe division is quiet");
    Check(actionDiagnostics(eg::ActionKind::ObjectNumber, eg::ObjectProperty::Width,
                            eg::ModifyOp::Set, {"2"}).empty(),
          "a positive width is quiet");
    Check(actionDiagnostics(eg::ActionKind::ObjectNumber, eg::ObjectProperty::ScaleX,
                            eg::ModifyOp::Set, {"-2"}).empty(),
          "a mirroring scale is allowed");
    Check(actionDiagnostics(eg::ActionKind::ObjectNumber, eg::ObjectProperty::ScaleX,
                            eg::ModifyOp::Multiply, {"obj(1).X"})
              .size() == 1,
          "multiplying a scale by a value that can be zero warns");

    eg::Condition selfCollision;
    selfCollision.kind = eg::ConditionKind::ObjectCollision;
    selfCollision.objectId = 3;
    selfCollision.otherObjectId = 3;
    Check(!eg::AnalyzeCondition(scene, selfCollision).empty(),
          "an object colliding with itself is flagged");
    eg::Condition pairCollision = selfCollision;
    pairCollision.otherObjectId = 4;
    Check(eg::AnalyzeCondition(scene, pairCollision).empty(),
          "a normal collision pair is quiet");
    eg::Action selfSeparate;
    selfSeparate.kind = eg::ActionKind::SeparateObjects;
    selfSeparate.objectId = 3;
    selfSeparate.otherObjectId = 3;
    Check(!eg::AnalyzeAction(scene, selfSeparate).empty(),
          "separating an object from itself is flagged");
    selfSeparate.otherObjectId = 4;
    Check(eg::AnalyzeAction(scene, selfSeparate).empty(),
          "separating two objects is quiet");
}

// ---------------------------------------------------------------------------
// M7: fuzzing, soak, fast-math guard.
// ---------------------------------------------------------------------------

#ifndef NDEBUG
constexpr int kFuzzExpressions = 20000;
constexpr int kSoakTicks = 1000;
#else
constexpr int kFuzzExpressions = 200000;
constexpr int kSoakTicks = 100000;
#endif

struct RecordingReaderState {
    ExpressionGenerator* generator = nullptr;
    std::vector<float>* recorded = nullptr;
};

float RecordingRangeReader(void* context, std::uint64_t, eg::ObjectProperty property)
{
    auto& state = *static_cast<RecordingReaderState*>(context);
    const eg::ValueRange range = eg::PropertyRange(property);
    float value = 0.5F;
    switch (state.generator->Pick(8)) {
    case 0: value = 0.0F; break;
    case 1: value = 1.0F; break;
    case 2: value = -1.0F; break;
    case 3: value = 1.0e-13F; break;
    case 4: value = -1.0e-13F; break;
    case 5: value = 1.0e6F; break;
    case 6: value = -1.0e6F; break;
    default: value = 0.5F; break;
    }
    value = (std::max)(range.lo, (std::min)(range.hi, value));
    if (state.recorded != nullptr)
        state.recorded->push_back(value);
    return value;
}

struct ReplayReaderState {
    const std::vector<float>* values = nullptr;
    std::size_t index = 0;
    float scale = 1.0F;
};

float ReplayReader(void* context, std::uint64_t, eg::ObjectProperty)
{
    auto& state = *static_cast<ReplayReaderState*>(context);
    const float value =
        state.index < state.values->size() ? (*state.values)[state.index] : 0.0F;
    ++state.index;
    return value * state.scale;
}

void TestSceneExpressions()
{
    // Standalone plumbing: the parser stores one SceneArgument per PushScene
    // and the evaluator asks readScene with that index (the runtime rewrites
    // the index to its own name table and folds the constant queries).
    struct ReaderContext {
        const eg::CompiledExpression* expression = nullptr;
    };
    const auto readScene = [](void* context, const eg::SceneQuery query,
                              const std::uint64_t index) -> float {
        auto& self = *static_cast<ReaderContext*>(context);
        if (self.expression == nullptr || index >= self.expression->sceneArguments.size())
            return kNaN;
        const eg::SceneArgument& argument =
            self.expression->sceneArguments[static_cast<std::size_t>(index)];
        const std::string name = argument.source == eg::SceneArgument::Source::Literal
            ? argument.literal
            : argument.source == eg::SceneArgument::Source::Current ? "Main"
                                                                     : "Below";
        switch (query) {
        case eg::SceneQuery::Exists:
            return (name == "Main" || name == "Level") ? 1.0F : 0.0F;
        case eg::SceneQuery::Paused: return name == "Below" ? 1.0F : 0.0F;
        case eg::SceneQuery::Preloaded: return name == "Level" ? 1.0F : 0.0F;
        case eg::SceneQuery::Index:
            return name == "Main" ? 0.0F : name == "Level" ? 1.0F : kNaN;
        case eg::SceneQuery::Count: return 2.0F;
        case eg::SceneQuery::StackDepth: return 2.0F;
        case eg::SceneQuery::LoadingProgress: return name == "Level" ? 0.5F : kNaN;
        }
        return kNaN;
    };
    const auto evaluateScene = [&](const std::string_view text) {
        eg::CompiledExpression expression;
        eg::ExpressionError error;
        Check(eg::CompileExpression(text, {}, expression, &error),
              "scene expression compiles: " + std::string(text) + " - " + error.message);
        ReaderContext reader{&expression};
        eg::ExpressionEnvironment environment;
        environment.readScene = readScene;
        environment.sceneContext = &reader;
        return std::pair{eg::EvaluateExpression(expression, environment), expression};
    };
    {
        const auto [value, expression] = evaluateScene(
            "SceneExists(\"Level\") + ScenePreloaded(SceneName()) + "
            "SceneIndex(\"Level\") + SceneCount() + SceneStackDepth() + "
            "IsScenePaused(PreviousSceneName()) + SceneLoadingProgress(\"Level\")");
        // 1 + 0 + 1 + 2 + 2 + 1 + 0.5
        Check(NearlyEqual(value, 7.5F), "every numeric scene function evaluates");
        Check(expression.sceneArguments.size() == 7,
              "each scene call stores one argument");
        Check(expression.sceneArguments[1].source == eg::SceneArgument::Source::Current &&
                  expression.sceneArguments[1].query == eg::SceneQuery::Preloaded,
              "SceneName() resolves as the current scene argument");
        Check(expression.sceneArguments[5].source == eg::SceneArgument::Source::Previous,
              "PreviousSceneName() resolves as the previous scene argument");
        bool anyPushScene = false;
        for (const eg::ExprOp& op : expression.code)
            anyPushScene = anyPushScene || op.opcode == eg::ExprOpCode::PushScene;
        Check(anyPushScene, "scene calls stay PushScene ops (never folded by the parser)");
    }
    Check(NearlyEqual(evaluateScene("sceneexists(\"Level\")").first, 1.0F),
          "scene function names are case-insensitive");
    Check(NearlyEqual(evaluateScene("SCENEINDEX(\"Main\")").first, 0.0F),
          "upper-case scene function names work");
    Check(std::isnan(EvaluateText("SceneCount()")),
          "without a scene reader every scene query is NaN, never 0");
    {
        const auto [value, expression] = evaluateScene("SceneExists(\"A\\\"B\")");
        Check(expression.sceneArguments.size() == 1 &&
                  expression.sceneArguments[0].literal == "A\"B",
              "quoted scene argument keeps the escaped quote");
        (void)value;
    }
    for (const char* bad : {"SceneExists(1)", "SceneExists(\"A\" + \"B\")", "SceneExists()",
                            "SceneCount(1)", "SceneIndex(Foo())", "SceneExists(\"A\", \"B\")",
                            "SceneExists(\"unterminated)", "SceneStackDepth(2)"}) {
        eg::CompiledExpression expression;
        eg::ExpressionError error;
        Check(!eg::CompileExpression(bad, {}, expression, &error),
              std::string("a bad scene argument is rejected: ") + bad);
    }
}

void TestFuzz()
{
    ExpressionGenerator generator;
    int checked = 0;
    for (int sample = 0; sample < kFuzzExpressions; ++sample) {
        const std::string text = GenerateExpression(generator, 4);
        eg::CompiledExpression expression;
        eg::ExpressionError error;
        eg::ExpressionAnalysis analysis;
        if (!eg::CompileExpression(text, {}, expression, &error, &analysis))
            continue;
        for (const eg::ExprOp& op : expression.code) {
            if (op.opcode == eg::ExprOpCode::PushConstant)
                Check(std::isfinite(op.constant), "every compiled constant is finite: " + text);
        }
        eg::ExpressionContext noFold;
        noFold.foldConstants = false;
        eg::CompiledExpression unfolded;
        if (!eg::CompileExpression(text, noFold, unfolded, &error))
            continue;
        ++checked;
        for (int environmentIndex = 0; environmentIndex < 20; ++environmentIndex) {
            std::vector<float> recorded;
            RecordingReaderState reader{&generator, &recorded};
            eg::ExpressionEnvironment environment;
            environment.timeDelta = 1.0F / 60.0F;
            environment.readObject = RecordingRangeReader;
            environment.objectContext = &reader;
            const float value = eg::EvaluateExpression(expression, environment);
            Check(!std::isinf(value), "evaluation never yields infinity: " + text);

            ReplayReaderState replay{&recorded, 0, 1.0F};
            environment.readObject = ReplayReader;
            environment.objectContext = &replay;
            const float unfoldedValue = eg::EvaluateExpression(unfolded, environment);
            Check(value == unfoldedValue || (std::isnan(value) && std::isnan(unfoldedValue)),
                  "folded and unfolded evaluation agree: " + text);

            if (std::isnan(value) && !analysis.HasWarning()) {
                // A NaN that disappears when the operands shrink was an
                // overflow, not a domain violation.
                ReplayReaderState scaled{&recorded, 0, 1.0e-3F};
                environment.objectContext = &scaled;
                const float scaledValue = eg::EvaluateExpression(expression, environment);
                if (std::isnan(scaledValue)) {
                    std::cerr << "unsound analysis: no diagnostics but NaN for " << text
                              << '\n';
                    Check(false, "the analysis never misses a domain violation");
                }
            }
        }
    }
    Check(checked > 100, "the fuzz test checked a meaningful number of expressions");
}

std::string RandomCompilingExpression(ExpressionGenerator& generator, const int attempts)
{
    for (int attempt = 0; attempt < attempts; ++attempt) {
        const std::string text = GenerateExpression(generator, 3);
        eg::CompiledExpression expression;
        eg::ExpressionError error;
        if (eg::CompileExpression(text, {}, expression, &error))
            return text;
    }
    return "1";
}

void TestSoak()
{
    ExpressionGenerator generator;
    eg::Scene scene;
    for (int index = 0; index < 50; ++index) {
        scene.AddObject(index % 17 == 0 ? eg::ObjectType::Plane : eg::ObjectType::Cube);
    }
    scene.AddDirectionalLight();
    std::vector<std::uint64_t> objectIds;
    for (const eg::SceneObject& object : scene.Objects())
        objectIds.push_back(object.id);
    const auto pickObject = [&]() {
        return objectIds[static_cast<std::size_t>(
            generator.Pick(static_cast<int>(objectIds.size())))];
    };

    for (int eventIndex = 0; eventIndex < 500; ++eventIndex) {
        eg::Event* event = scene.Events().AddEvent();
        const int conditionCount = 1 + generator.Pick(2);
        for (int index = 0; index < conditionCount; ++index) {
            eg::Condition* condition = scene.Events().AddCondition(event->id);
            condition->kind = static_cast<eg::ConditionKind>(
                generator.Pick(static_cast<int>(eg::ConditionKind::Count)));
            condition->objectId = pickObject();
            switch (condition->kind) {
            case eg::ConditionKind::MaterialNumber:
                condition->materialProperty = eg::MaterialPropertyIndex("roughness");
                break;
            case eg::ConditionKind::MaterialColor:
                condition->materialProperty = eg::MaterialPropertyIndex("baseColor");
                break;
            case eg::ConditionKind::MaterialChoice:
                condition->materialProperty = eg::MaterialPropertyIndex("surfaceType");
                condition->mode = 1;
                break;
            case eg::ConditionKind::MaterialTexture:
                condition->materialProperty = eg::MaterialPropertyIndex("albedoMap");
                condition->text = "textures/test.png";
                break;
            case eg::ConditionKind::MaterialTweening:
                condition->materialProperty = eg::MaterialPropertyIndex("opacity");
                break;
            default: break;
            }
            if (condition->kind == eg::ConditionKind::ObjectDistance ||
                condition->kind == eg::ConditionKind::ObjectFacingObject ||
                condition->kind == eg::ConditionKind::ObjectAngleBetween)
                condition->otherObjectId = pickObject();
            condition->axis = static_cast<std::uint8_t>(generator.Pick(3));
            condition->compare =
                static_cast<eg::CompareOp>(generator.Pick(static_cast<int>(eg::CompareOp::Count)));
            condition->negate = generator.Pick(2) == 0;
            if (condition->kind == eg::ConditionKind::KeyJustPressed ||
                condition->kind == eg::ConditionKind::KeyPressed ||
                condition->kind == eg::ConditionKind::KeyReleased)
                condition->key = static_cast<eg::KeyCode>(
                    1 + generator.Pick(static_cast<int>(eg::KeyCode::Count) - 1));
            condition->value = RandomCompilingExpression(generator, 20);
        }
        const int actionCount = 1 + generator.Pick(2);
        for (int index = 0; index < actionCount; ++index) {
            eg::Action* action = scene.Events().AddAction(event->id);
            action->kind = static_cast<eg::ActionKind>(
                generator.Pick(static_cast<int>(eg::ActionKind::Count)));
            action->objectId = pickObject();
            switch (action->kind) {
            case eg::ActionKind::SetMaterialNumber:
                action->materialProperty = eg::MaterialPropertyIndex("roughness");
                break;
            case eg::ActionKind::SetMaterialColor:
                action->materialProperty = eg::MaterialPropertyIndex("baseColor");
                break;
            case eg::ActionKind::SetMaterialChoice:
                action->materialProperty = eg::MaterialPropertyIndex("surfaceType");
                action->mode = 1;
                break;
            case eg::ActionKind::SetMaterialTexture:
                action->materialProperty = eg::MaterialPropertyIndex("albedoMap");
                break;
            case eg::ActionKind::TweenMaterialNumber:
                action->materialProperty = eg::MaterialPropertyIndex("roughness");
                break;
            case eg::ActionKind::TweenMaterialColor:
                action->materialProperty = eg::MaterialPropertyIndex("baseColor");
                break;
            case eg::ActionKind::ResetMaterialProperty:
                action->materialProperty = eg::MaterialPropertyIndex("opacity");
                break;
            default: break;
            }
            if (eg::ActionNeedsOtherObject(action->kind))
                action->otherObjectId = pickObject();
            action->localAxis = static_cast<std::uint8_t>(generator.Pick(3));
            action->property = static_cast<eg::ObjectProperty>(
                generator.Pick(static_cast<int>(eg::ObjectProperty::Count)));
            action->modify = static_cast<eg::ModifyOp>(
                generator.Pick(static_cast<int>(eg::ModifyOp::Count)));
            const std::size_t argumentCount = eg::ActionArgumentCount(action->kind);
            for (std::size_t argument = 0; argument < argumentCount; ++argument)
                action->args.push_back(RandomCompilingExpression(generator, 20));
        }
    }

    eg::EventRuntime runtime;
    runtime.Start(scene, {});
    eg::InputSnapshot input;
    input.down.set(static_cast<std::size_t>(eg::KeyCode::W));
    input.anyDown = true;
    g_allocationCount = 0;
    g_countAllocations = true;
    for (int tick = 0; tick < kSoakTicks; ++tick) {
        // Live instances, not list size: reusing a dead slot keeps the size
        // but still creates (and may allocate for) a new instance.
        const auto liveCount = [&scene]() {
            std::size_t count = 0;
            for (const eg::SceneObject& object : scene.Objects())
                count += object.runtimeDead ? 0 : 1;
            return count;
        };
        const std::size_t objectCount = liveCount();
        g_allocationCount = 0;
        runtime.Tick(scene, 1.0F / 60.0F, input);
        // A tick that creates an object may allocate (the append is reserved
        // and bounded); every other tick must not.
        if (liveCount() == objectCount)
            Check(g_allocationCount == 0, "the soak allocates nothing per tick");
        for (const eg::SceneObject& object : scene.Objects()) {
            const eg::Vec3& position = object.transform.position;
            const eg::Vec3& scale = object.transform.scale;
            const eg::Vec3& rotation = object.transform.rotation;
            Check(std::isfinite(position.x) && std::isfinite(position.y) &&
                      std::isfinite(position.z),
                  "the soak keeps positions finite");
            Check(std::abs(position.x) <= eg::kMaximumTransformValue &&
                      std::abs(position.y) <= eg::kMaximumTransformValue &&
                      std::abs(position.z) <= eg::kMaximumTransformValue,
                  "the soak keeps positions bounded");
            Check(std::abs(scale.x) >= eg::kMinimumScale &&
                      std::abs(scale.y) >= eg::kMinimumScale &&
                      std::abs(scale.z) >= eg::kMinimumScale,
                  "the soak keeps scales non-degenerate");
            Check(std::isfinite(rotation.x) && std::isfinite(rotation.y) &&
                      std::isfinite(rotation.z),
                  "the soak keeps rotations finite");
        }
    }
    g_countAllocations = false;
}

void TestNoFastMath()
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    volatile float factor = 2.0F;
    volatile float huge = 1.0e38F;
    Check(nan != nan, "NaN never equals itself: the build is not fast-math");
    Check(!std::isfinite(huge * factor * huge),
          "overflow is not finite: the build is not fast-math");
}

} // namespace

int main()
{
    TestExactTrig();
    TestStrictDomains();
    TestNaNPropagation();
    TestConstantErrors();
    TestConstantFoldingMatchesEvaluation();
    TestAnalysis();
    TestSceneExpressions();
    TestAnalysisSoundness();
    TestRowAnalysis();
    TestUndefinedReadSkipsTheAction();
    TestRuntimeModuloEpsilon();
    TestInvalidConditionsNeverFire();
    TestInvalidConditionLogsOnce();
    TestDroppedRowIsReported();
    TestObjectWriteDomains();
    TestRuntimeWriteDomains();
    TestLightPropertyDomains();
    TestNoFastMath();
    TestFuzz();
    TestSoak();
    BenchmarkExpressions();
    std::cout << "All math safety checks passed\n";
    return EXIT_SUCCESS;
}
