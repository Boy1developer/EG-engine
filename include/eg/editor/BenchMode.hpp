#pragma once

#include <eg/render/IRenderer.hpp>
#include <eg/render/IUiBackend.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <string_view>

namespace eg::editor {

// Options of the scripted benchmark mode (--bench <project> ...).
struct BenchOptions {
    std::filesystem::path projectPath;
    std::filesystem::path cameraPath; // optional camera path JSON
    std::filesystem::path outputPath; // measurement JSON
    std::uint32_t frames = 1800;
    std::uint32_t warmupFrames = 60;
    bool vsync = false;
};

enum class BenchParseResult {
    Absent,  // no --bench on the command line: the editor runs normally
    Valid,   // --bench present and every option parsed
    Invalid, // --bench present but malformed; error holds the reason
};

// Parses --bench <project.egproj> [--path <camera.json>] [--frames N]
// [--warmup N] [--vsync 0|1] [--out <file.json>]. Quoted values are
// supported so paths may contain spaces.
BenchParseResult ParseBenchOptions(std::string_view commandLine, BenchOptions& options,
                                   std::string& error);

// Runs the benchmark: loads the project's active scene, moves the camera
// along the path (or a default orbit), renders `warmupFrames + frames`
// frames and writes the measurement JSON. ui (optional) keeps the ImGui
// frame protocol valid while the renderer presents. Returns the process
// exit code.
int RunBench(const BenchOptions& options, eg::render::IRenderer& renderer,
             eg::render::IUiBackend* ui, std::uint32_t width, std::uint32_t height);

} // namespace eg::editor
