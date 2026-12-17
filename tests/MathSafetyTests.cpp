// Math-safety tests for the event system (see .codex/MATH_SAFETY_PLAN.md).
#include <eg/engine/EventRuntime.hpp>
#include <eg/engine/Expression.hpp>
#include <eg/engine/MathKernel.hpp>
#include <eg/engine/ObjectMetrics.hpp>
#include <eg/engine/Scene.hpp>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>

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

} // namespace

int main()
{
    TestExactTrig();
    TestStrictDomains();
    TestNaNPropagation();
    TestConstantErrors();
    TestConstantFoldingMatchesEvaluation();
    TestUndefinedReadSkipsTheAction();
    TestRuntimeModuloEpsilon();
    BenchmarkExpressions();
    std::cout << "All math safety checks passed\n";
    return EXIT_SUCCESS;
}
