#include <eg/editor/BenchMode.hpp>

#include <eg/editor/EditorCamera.hpp>
#include <eg/editor/FrameTimeProfiler.hpp>
#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/SceneSerializer.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace eg::editor {
namespace {

constexpr float kPi = 3.14159265358979323846F;

// Bench output goes to the Windows debugger when running under one, and to
// stderr on the other platforms so the file stays portable for B1/B4.
void BenchLog(const std::string& message)
{
#ifdef _WIN32
    OutputDebugStringA(message.c_str());
#else
    std::fputs(message.c_str(), stderr);
#endif
}

struct CameraPathSample {
    float time = 0.0F;
    eg::Vec3 position{};
    eg::Vec3 forward{0.0F, 0.0F, 1.0F};
};

eg::Vec3 NormalizeOr(const eg::Vec3& value, const eg::Vec3& fallback)
{
    const float length = std::sqrt(value.x * value.x + value.y * value.y +
                                   value.z * value.z);
    if (!(length > 1.0e-8F) || !std::isfinite(length))
        return fallback;
    return {value.x / length, value.y / length, value.z / length};
}

std::vector<std::wstring> SplitCommandLine(const wchar_t* commandLine)
{
    std::vector<std::wstring> tokens;
    if (commandLine == nullptr)
        return tokens;
    std::wstring current;
    bool inQuotes = false;
    for (const wchar_t* cursor = commandLine; *cursor != L'\0'; ++cursor) {
        const wchar_t character = *cursor;
        if (character == L'"') {
            inQuotes = !inQuotes;
            continue;
        }
        if (!inQuotes && (character == L' ' || character == L'\t')) {
            if (!current.empty()) {
                tokens.push_back(current);
                current.clear();
            }
            continue;
        }
        current.push_back(character);
    }
    if (!current.empty())
        tokens.push_back(current);
    return tokens;
}

std::string Narrow(const std::wstring& value)
{
    std::string result;
    result.reserve(value.size());
    for (const wchar_t character : value) {
        result.push_back(character >= 0 && character < 128
                             ? static_cast<char>(character)
                             : '?');
    }
    return result;
}

bool ParseUnsigned(const std::wstring& text, std::uint32_t& value)
{
    const std::string narrow = Narrow(text);
    const char* begin = narrow.data();
    const char* end = begin + narrow.size();
    const auto result = std::from_chars(begin, end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

// Minimal strict JSON reader for the camera path document:
//   {"samples": [{"time": 0.0, "position": [x, y, z], "forward": [x, y, z]}]}
// "time" and "forward" are optional per sample. Anything else is an error, so
// a typo never silently benches a different path.
class CameraPathText {
public:
    explicit CameraPathText(const std::string_view text) : m_text(text) {}

    const std::string& Error() const { return m_error; }

    bool Parse(std::vector<CameraPathSample>& samples)
    {
        SkipSpace();
        if (!Expect('{'))
            return false;
        SkipSpace();
        std::string key;
        if (!ReadString(key))
            return false;
        if (key != "samples")
            return Fail("expected the \"samples\" key");
        SkipSpace();
        if (!Expect(':') || !SkipSpaceAndExpect('['))
            return false;
        samples.clear();
        SkipSpace();
        if (Peek() == ']') {
            ++m_position;
        } else {
            for (;;) {
                CameraPathSample sample;
                if (!ParseSample(sample))
                    return false;
                samples.push_back(sample);
                SkipSpace();
                if (Peek() == ',') {
                    ++m_position;
                    SkipSpace();
                    continue;
                }
                if (!Expect(']'))
                    return false;
                break;
            }
        }
        SkipSpace();
        if (!Expect('}'))
            return false;
        SkipSpace();
        if (m_position != m_text.size())
            return Fail("unexpected trailing content");
        if (samples.empty())
            return Fail("the path has no samples");
        std::sort(samples.begin(), samples.end(),
                  [](const CameraPathSample& left, const CameraPathSample& right) {
                      return left.time < right.time;
                  });
        return true;
    }

private:
    static constexpr std::string_view kSpaces = " \t\r\n";

    char Peek() const { return m_position < m_text.size() ? m_text[m_position] : '\0'; }

    void SkipSpace()
    {
        while (m_position < m_text.size() &&
               kSpaces.find(m_text[m_position]) != std::string_view::npos)
            ++m_position;
    }

    bool SkipSpaceAndExpect(const char expected)
    {
        SkipSpace();
        return Expect(expected);
    }

    bool Expect(const char expected)
    {
        if (Peek() != expected)
            return Fail(std::string("expected '") + expected + "'");
        ++m_position;
        return true;
    }

    bool Fail(const std::string& message) { m_error = message; return false; }

    bool ReadString(std::string& out)
    {
        if (!Expect('"'))
            return false;
        out.clear();
        while (m_position < m_text.size()) {
            const char character = m_text[m_position++];
            if (character == '"')
                return true;
            if (character == '\\') {
                if (m_position >= m_text.size())
                    break;
                const char escaped = m_text[m_position++];
                if (escaped != '"' && escaped != '\\' && escaped != '/')
                    return Fail("unsupported escape in a string");
                out.push_back(escaped);
                continue;
            }
            out.push_back(character);
        }
        return Fail("unterminated string");
    }

    bool ReadNumber(float& out)
    {
        const char* begin = m_text.data() + m_position;
        const char* end = m_text.data() + m_text.size();
        const char* cursor = begin;
        if (cursor != end && (*cursor == '-' || *cursor == '+'))
            ++cursor;
        while (cursor != end && ((*cursor >= '0' && *cursor <= '9') || *cursor == '.' ||
                                 *cursor == 'e' || *cursor == 'E' || *cursor == '+' ||
                                 *cursor == '-'))
            ++cursor;
        if (cursor == begin)
            return Fail("expected a number");
        const auto result = std::from_chars(begin, cursor, out);
        if (result.ec != std::errc{} || result.ptr != cursor || !std::isfinite(out))
            return Fail("invalid number");
        m_position += static_cast<std::size_t>(cursor - begin);
        return true;
    }

    bool ReadVector(eg::Vec3& out)
    {
        if (!SkipSpaceAndExpect('['))
            return false;
        float values[3]{};
        for (int index = 0; index < 3; ++index) {
            SkipSpace();
            if (!ReadNumber(values[index]))
                return false;
            SkipSpace();
            if (index + 1 < 3) {
                if (!Expect(','))
                    return false;
            } else if (!Expect(']')) {
                return false;
            }
        }
        out = {values[0], values[1], values[2]};
        return true;
    }

    bool ParseSample(CameraPathSample& sample)
    {
        if (!Expect('{'))
            return false;
        SkipSpace();
        if (Peek() == '}')
            return Fail("a sample needs a position");
        for (;;) {
            std::string key;
            if (!ReadString(key))
                return false;
            if (!SkipSpaceAndExpect(':'))
                return false;
            SkipSpace();
            if (key == "time") {
                if (!ReadNumber(sample.time))
                    return false;
            } else if (key == "position") {
                if (!ReadVector(sample.position))
                    return false;
            } else if (key == "forward") {
                if (!ReadVector(sample.forward))
                    return false;
            } else {
                return Fail("unknown sample key \"" + key + "\"");
            }
            SkipSpace();
            if (Peek() == ',') {
                ++m_position;
                SkipSpace();
                continue;
            }
            return Expect('}');
        }
    }

    std::string_view m_text;
    std::size_t m_position = 0;
    std::string m_error;
};

bool LoadCameraPath(const std::filesystem::path& path,
                    std::vector<CameraPathSample>& samples, std::string& error)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = "could not open the camera path file";
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(stream)),
                           std::istreambuf_iterator<char>());
    CameraPathText reader(text);
    if (!reader.Parse(samples)) {
        error = reader.Error();
        return false;
    }
    return true;
}

void ApplyCameraPath(const std::vector<CameraPathSample>& samples, const float progress,
                     EditorCamera& camera)
{
    const float clamped = std::clamp(progress, 0.0F, 1.0F);
    const float time = clamped * samples.back().time;
    std::size_t index = 0;
    while (index + 1 < samples.size() && samples[index + 1].time <= time)
        ++index;
    const CameraPathSample& first = samples[index];
    const CameraPathSample& second = samples[(std::min)(index + 1, samples.size() - 1)];
    const float span = second.time - first.time;
    const float t = span > 1.0e-6F ? std::clamp((time - first.time) / span, 0.0F, 1.0F)
                                  : 0.0F;
    const eg::Vec3 position{
        first.position.x + (second.position.x - first.position.x) * t,
        first.position.y + (second.position.y - first.position.y) * t,
        first.position.z + (second.position.z - first.position.z) * t};
    const eg::Vec3 forward = NormalizeOr(
        {first.forward.x + (second.forward.x - first.forward.x) * t,
         first.forward.y + (second.forward.y - first.forward.y) * t,
         first.forward.z + (second.forward.z - first.forward.z) * t},
        {0.0F, 0.0F, 1.0F});
    camera.SetPose(position, forward);
}

void ApplyDefaultOrbit(const float progress, EditorCamera& camera)
{
    const float angle = progress * 2.0F * kPi;
    const eg::Vec3 position{std::cos(angle) * 8.0F, 4.0F, std::sin(angle) * 8.0F};
    camera.SetPose(position,
                   NormalizeOr({-position.x, -position.y + 1.0F, -position.z},
                               {0.0F, 0.0F, 1.0F}));
}

std::string EscapeJson(const std::string_view text)
{
    std::string escaped;
    escaped.reserve(text.size());
    for (const char character : text) {
        switch (character) {
        case '"': escaped += "\\\""; break;
        case '\\': escaped += "\\\\"; break;
        case '\n': escaped += "\\n"; break;
        case '\r': escaped += "\\r"; break;
        case '\t': escaped += "\\t"; break;
        default: escaped.push_back(character); break;
        }
    }
    return escaped;
}

std::string FormatNumber(const double value, const int decimals)
{
    char buffer[64]{};
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
    return buffer;
}

} // namespace

BenchParseResult ParseBenchOptions(const wchar_t* commandLine, BenchOptions& options,
                                   std::string& error)
{
    error.clear();
    const std::vector<std::wstring> tokens = SplitCommandLine(commandLine);
    std::size_t index = 0;
    for (; index < tokens.size(); ++index) {
        if (tokens[index] == L"--bench")
            break;
    }
    if (index == tokens.size())
        return BenchParseResult::Absent;
    ++index;
    bool haveProject = false;
    for (; index < tokens.size(); ++index) {
        const std::wstring& token = tokens[index];
        const auto takeValue = [&tokens, &index, &error](const char* name,
                                                        std::wstring& value) {
            if (index + 1 >= tokens.size()) {
                error = std::string("missing value for ") + name;
                return false;
            }
            value = tokens[++index];
            return true;
        };
        std::wstring value;
        if (token == L"--path") {
            if (!takeValue("--path", value)) return BenchParseResult::Invalid;
            options.cameraPath = std::filesystem::path(value);
        } else if (token == L"--out") {
            if (!takeValue("--out", value)) return BenchParseResult::Invalid;
            options.outputPath = std::filesystem::path(value);
        } else if (token == L"--frames") {
            if (!takeValue("--frames", value)) return BenchParseResult::Invalid;
            if (!ParseUnsigned(value, options.frames)) {
                error = "--frames needs a non-negative integer";
                return BenchParseResult::Invalid;
            }
        } else if (token == L"--warmup") {
            if (!takeValue("--warmup", value)) return BenchParseResult::Invalid;
            if (!ParseUnsigned(value, options.warmupFrames)) {
                error = "--warmup needs a non-negative integer";
                return BenchParseResult::Invalid;
            }
        } else if (token == L"--vsync") {
            if (!takeValue("--vsync", value)) return BenchParseResult::Invalid;
            std::uint32_t enabled = 0;
            if (!ParseUnsigned(value, enabled) || enabled > 1) {
                error = "--vsync needs 0 or 1";
                return BenchParseResult::Invalid;
            }
            options.vsync = enabled == 1;
        } else if (token == L"--bench") {
            error = "--bench was given twice";
            return BenchParseResult::Invalid;
        } else if (token.rfind(L"--", 0) == 0) {
            // Other editor flags (--renderer=, --backend=) are not ours.
            continue;
        } else if (!haveProject) {
            options.projectPath = std::filesystem::path(token);
            haveProject = true;
        } else {
            error = "unexpected extra argument '" + Narrow(token) + "'";
            return BenchParseResult::Invalid;
        }
    }
    if (!haveProject) {
        error = "--bench needs a project path";
        return BenchParseResult::Invalid;
    }
    if (options.frames == 0) {
        error = "--frames must be positive";
        return BenchParseResult::Invalid;
    }
    return BenchParseResult::Valid;
}

int RunBench(const BenchOptions& options, eg::render::IRenderer& renderer,
             const std::uint32_t width, const std::uint32_t height)
{
    eg::Project project;
    std::string error;
    if (!eg::LoadProject(options.projectPath, project, &error)) {
        BenchLog("bench: could not load the project: " + error + "\n");
        return 1;
    }
    if (project.scenes.empty()) {
        BenchLog("bench: the project has no scenes\n");
        return 1;
    }
    const std::size_t activeScene =
        project.activeScene < project.scenes.size() ? project.activeScene : 0;
    eg::Scene scene;
    if (!eg::DeserializeScene(project.scenes[activeScene].document, scene, &error)) {
        BenchLog("bench: could not load the scene: " + error + "\n");
        return 1;
    }

    std::vector<CameraPathSample> path;
    if (!options.cameraPath.empty() && !LoadCameraPath(options.cameraPath, path, error)) {
        BenchLog("bench: camera path: " + error + "\n");
        return 1;
    }

    renderer.ResizeViewport(width, height);
    renderer.SetVSync(options.vsync);

    EditorCamera camera;
    FrameTimeProfiler profiler(options.frames);
    const std::uint32_t totalFrames = options.warmupFrames + options.frames;
    double drawCalls = 0.0;
    for (std::uint32_t frame = 0; frame < totalFrames; ++frame) {
        const float progress = totalFrames > 1
            ? static_cast<float>(frame) / static_cast<float>(totalFrames - 1)
            : 0.0F;
        if (path.empty())
            ApplyDefaultOrbit(progress, camera);
        else
            ApplyCameraPath(path, progress, camera);
        const auto start = std::chrono::steady_clock::now();
        renderer.BeginFrame();
        renderer.BeginUiFrame();
        renderer.RenderScene(scene, camera);
        renderer.EndFrame();
        const auto end = std::chrono::steady_clock::now();
        if (frame >= options.warmupFrames) {
            profiler.AddSample(std::chrono::duration<double>(end - start).count());
            drawCalls += static_cast<double>(renderer.Stats().drawCalls);
        }
    }
    const FrameTimeSummary summary = profiler.Summary();
    if (summary.sampleCount == 0) {
        BenchLog("bench: no frame was measured\n");
        return 1;
    }
    drawCalls /= static_cast<double>(summary.sampleCount);

    std::string output;
    output += "{\n";
    output += "  \"scene\": \"" + EscapeJson(project.scenes[activeScene].name) + "\",\n";
    output += "  \"backend\": \"" + EscapeJson(renderer.ActiveBackend()) + "\",\n";
    output += std::string("  \"vsync\": ") + (options.vsync ? "true" : "false") + ",\n";
    output += "  \"frames\": " + std::to_string(options.frames) + ",\n";
    output += "  \"warmupFrames\": " + std::to_string(options.warmupFrames) + ",\n";
    output += "  \"frameTimeMs\": {\"p50\": " + FormatNumber(summary.p50Milliseconds, 3) +
        ", \"p95\": " + FormatNumber(summary.p95Milliseconds, 3) + ", \"p99\": " +
        FormatNumber(summary.p99Milliseconds, 3) + ", \"max\": " +
        FormatNumber(summary.maxMilliseconds, 3) + "},\n";
    output += "  \"framesOverDoubleMedian\": " +
        std::to_string(summary.framesOverDoubleMedian) + ",\n";
    output += "  \"drawCalls\": " + FormatNumber(drawCalls, 2) + "\n";
    output += "}\n";

    if (options.outputPath.empty()) {
        BenchLog(output);
        return 0;
    }
    std::ofstream stream(options.outputPath, std::ios::binary | std::ios::trunc);
    if (!stream) {
        BenchLog("bench: could not open the output file\n");
        return 1;
    }
    stream << output;
    if (!stream) {
        BenchLog("bench: could not write the output file\n");
        return 1;
    }
    return 0;
}

} // namespace eg::editor
