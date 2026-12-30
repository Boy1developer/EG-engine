// Robustness tests: asset copying must never overwrite existing files.
#include <eg/editor/EditorHistory.hpp>
#include <eg/editor/ModelCache.hpp>
#include <eg/engine/AssetCopy.hpp>
#include <eg/engine/AtomicFile.hpp>
#include <eg/engine/DirtyCheckPolicy.hpp>
#include <eg/engine/Interpolation.hpp>
#include <eg/engine/Recovery.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/SceneSerializer.hpp>
#include <eg/render/NullRenderer.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_set>

namespace {

void Check(const bool condition, const std::string_view message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

// A fresh temporary folder per test, removed when the scope ends.
struct TempDir {
    std::filesystem::path path;

    explicit TempDir(const std::string_view name)
    {
        static int counter = 0;
        std::error_code error;
        path = std::filesystem::temp_directory_path(error) /
               ("eg_engine_robustness_" + std::to_string(counter++) + "_" + std::string(name));
        Check(!error, "test setup: no temporary directory");
        std::filesystem::remove_all(path, error);
        std::filesystem::create_directories(path, error);
        Check(!error, "test setup: could not create the temporary directory");
    }

    ~TempDir()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

void WriteFile(const std::filesystem::path& path, const std::string& contents)
{
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    Check(static_cast<bool>(output), "test setup: could not create a file");
    output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    Check(static_cast<bool>(output), "test setup: could not write a file");
}

std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    Check(static_cast<bool>(input), "test: could not read a file back");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::size_t CountEntries(const std::filesystem::path& directory)
{
    std::size_t count = 0;
    for (std::filesystem::directory_iterator it(directory);
         it != std::filesystem::directory_iterator(); ++it)
        ++count;
    return count;
}

void TestTwoDifferentSourcesKeepBoth()
{
    TempDir root("two-sources");
    const std::filesystem::path destination = root.path / "dest";
    WriteFile(root.path / "one" / "texture.png", "first-bytes!");
    WriteFile(root.path / "two" / "texture.png", "second-bytes-longer");

    std::string error;
    const auto first = eg::CopyAssetKeepExisting(root.path / "one" / "texture.png", destination, &error);
    Check(first.has_value(), "the first import copies");
    Check(first->filename() == eg::Utf8Path("texture.png"), "the first import keeps the plain name");
    Check(ReadFile(*first) == "first-bytes!", "the first import has its own bytes");

    const auto second = eg::CopyAssetKeepExisting(root.path / "two" / "texture.png", destination, &error);
    Check(second.has_value(), "the second import copies");
    Check(second->filename() == eg::Utf8Path("texture 2.png"),
          "the second import takes the numbered name");
    Check(ReadFile(*second) == "second-bytes-longer", "the second import has its own bytes");
    Check(ReadFile(*first) == "first-bytes!", "the first file is unchanged by the second import");
}

void TestIdenticalBytesAreReused()
{
    TempDir root("identical");
    const std::filesystem::path destination = root.path / "dest";
    WriteFile(root.path / "src" / "data.bin", "same-bytes");

    std::string error;
    const auto first = eg::CopyAssetKeepExisting(root.path / "src" / "data.bin", destination, &error);
    const auto second = eg::CopyAssetKeepExisting(root.path / "src" / "data.bin", destination, &error);
    Check(first.has_value() && second.has_value(), "identical imports copy");
    Check(*first == *second, "identical bytes reuse the same file");
    Check(CountEntries(destination) == 1, "identical bytes create only one file");

    WriteFile(destination / "clash.bin", "different");
    WriteFile(destination / "clash 2.bin", "wanted");
    WriteFile(root.path / "src2" / "clash.bin", "wanted");
    const auto clash = eg::CopyAssetKeepExisting(root.path / "src2" / "clash.bin", destination, &error);
    Check(clash.has_value(), "the clash import copies");
    Check(clash->filename() == eg::Utf8Path("clash 2.bin"),
          "an identical numbered file is reused");
}

void TestSourceAlreadyAtDestination()
{
    TempDir root("at-destination");
    const std::filesystem::path destination = root.path / "dest";
    const std::filesystem::path placed = destination / "texture.png";
    WriteFile(placed, "already here");

    std::string error;
    const auto result = eg::CopyAssetKeepExisting(placed, destination, &error);
    Check(result.has_value(), "copying onto itself succeeds");
    Check(*result == placed, "copying onto itself returns the same path");
    Check(ReadFile(placed) == "already here", "the placed file is unchanged");
    Check(CountEntries(destination) == 1, "no extra file is created");
}

void TestMissingSourceFails()
{
    TempDir root("missing");
    std::string error;
    const auto result =
        eg::CopyAssetKeepExisting(root.path / "nope.png", root.path / "dest", &error);
    Check(!result.has_value(), "a missing source returns no path");
    Check(!error.empty(), "a missing source reports an error");
}

void TestNonAsciiName()
{
    TempDir root("non-ascii");
    const std::filesystem::path destination = root.path / "dest";
    // "t\xC3\xA9xture-\xD8\xB5\xD9\x88\xD8\xB1\xD8\xA9.png" in UTF-8 bytes.
    const std::string name = "t\xC3\xA9xture-\xD8\xB5\xD9\x88\xD8\xB1\xD8\xA9.png";
    WriteFile(root.path / "a" / eg::Utf8Path(name), "alpha");
    WriteFile(root.path / "b" / eg::Utf8Path(name), "beta");

    std::string error;
    const auto first = eg::CopyAssetKeepExisting(root.path / "a" / eg::Utf8Path(name), destination, &error);
    Check(first.has_value(), "the non-ASCII import copies");
    Check(eg::PathToUtf8(first->filename()) == name, "the non-ASCII name survives the copy");

    const auto second = eg::CopyAssetKeepExisting(root.path / "b" / eg::Utf8Path(name), destination, &error);
    Check(second.has_value(), "the second non-ASCII import copies");
    const std::string numbered = name.substr(0, name.size() - 4) + " 2.png";
    Check(eg::PathToUtf8(second->filename()) == numbered,
          "the numbered non-ASCII name is built correctly");
    Check(ReadFile(*first) == "alpha", "the first non-ASCII file is unchanged");
    Check(ReadFile(*second) == "beta", "the second non-ASCII file has its own bytes");
}

void TestWriteKeepExisting()
{
    TempDir root("write");
    const std::filesystem::path destination = root.path / "dest";
    const std::string first = "embedded-bytes";
    const std::string other = "other-bytes!!";

    std::string error;
    const auto written = eg::WriteAssetKeepExisting(first.data(), first.size(), destination,
                                                    eg::Utf8Path("embedded.png"), &error);
    Check(written.has_value(), "the embedded write succeeds");
    Check(ReadFile(*written) == first, "the embedded write has its bytes");

    const auto rewritten = eg::WriteAssetKeepExisting(first.data(), first.size(), destination,
                                                      eg::Utf8Path("embedded.png"), &error);
    Check(rewritten.has_value() && *rewritten == *written, "identical bytes reuse the written file");

    const auto numbered = eg::WriteAssetKeepExisting(other.data(), other.size(), destination,
                                                     eg::Utf8Path("embedded.png"), &error);
    Check(numbered.has_value(), "different bytes write a second file");
    Check(numbered->filename() == eg::Utf8Path("embedded 2.png"), "the second write is numbered");
    Check(ReadFile(*written) == first, "the first written file is unchanged");

    const std::filesystem::path clashDest = root.path / "clash";
    WriteFile(clashDest / "n.bin", "old");
    WriteFile(clashDest / "n 2.bin", "wanted-bytes");
    const std::string wanted = "wanted-bytes";
    const auto clash = eg::WriteAssetKeepExisting(wanted.data(), wanted.size(), clashDest,
                                                  eg::Utf8Path("n.bin"), &error);
    Check(clash.has_value(), "the clash write succeeds");
    Check(clash->filename() == eg::Utf8Path("n 2.bin"), "an identical numbered write is reused");
}

void TestDurableWriteKeepsBackup()
{
    TempDir root("durable");
    const std::filesystem::path target = root.path / "nested" / "deep" / "project.egproj";
    std::filesystem::path backup = target;
    backup += ".bak";
    std::filesystem::path temporary = target;
    temporary += ".tmp";
    std::filesystem::path backupTemporary = target;
    backupTemporary += ".bak.tmp";

    std::string error;
    Check(eg::WriteFileDurably(target, "first-document", true, &error),
          "the first durable write succeeds: " + error);
    Check(ReadFile(target) == "first-document", "the first durable write lands");
    Check(!std::filesystem::exists(backup), "the first write creates no backup");
    Check(!std::filesystem::exists(temporary) && !std::filesystem::exists(backupTemporary),
          "no temporary files remain after the first write");

    Check(eg::WriteFileDurably(target, "second-document", true, &error),
          "the second durable write succeeds: " + error);
    Check(ReadFile(target) == "second-document", "the second durable write replaces the target");
    Check(std::filesystem::exists(backup), "the second write creates the backup");
    Check(ReadFile(backup) == "first-document", "the backup holds the first document");
    Check(!std::filesystem::exists(temporary) && !std::filesystem::exists(backupTemporary),
          "no temporary files remain after the second write");

    WriteFile(target, "corrupt{{{");
    Check(eg::WriteFileDurably(target, "third-document", false, &error),
          "writing over a corrupt file succeeds: " + error);
    Check(ReadFile(target) == "third-document", "the corrupt file was replaced");
    Check(ReadFile(backup) == "first-document",
          "a write without backup leaves the good .bak unchanged");
    Check(!std::filesystem::exists(temporary) && !std::filesystem::exists(backupTemporary),
          "no temporary files remain after the third write");

    const std::filesystem::path fresh = root.path / "fresh.txt";
    std::filesystem::path freshBackup = fresh;
    freshBackup += ".bak";
    Check(eg::WriteFileDurably(fresh, "fresh", false, &error),
          "a fresh write without backup succeeds");
    Check(!std::filesystem::exists(freshBackup), "keepBackup=false never creates a backup");
}

eg::Project MakeSavedProject(const std::filesystem::path& manifestPath, const std::string& modified)
{
    std::string sceneDocument;
    Check(eg::SerializeScene(eg::Scene{}, sceneDocument, nullptr),
          "test setup: an empty scene serializes");
    eg::Project project;
    project.manifestPath = manifestPath;
    project.name = "Recovery Test";
    project.engineVersion = "0.1.0";
    project.created = "2026-12-28T00:00:00Z";
    project.modified = modified;
    project.activeScene = 0;
    project.scenes = {{"Scene 1", sceneDocument, {}}};
    return project;
}

// Saves the project twice so "<manifest>.bak" holds the first document.
std::filesystem::path SaveProjectTwice(const std::filesystem::path& root)
{
    const std::filesystem::path manifestPath = root / "project.egproj";
    std::string error;
    Check(eg::SaveProject(MakeSavedProject(manifestPath, "2026-12-28T01:00:00Z"), &error),
          "test setup: the first save: " + error);
    Check(eg::SaveProject(MakeSavedProject(manifestPath, "2026-12-28T02:00:00Z"), &error),
          "test setup: the second save: " + error);
    return manifestPath;
}

void TestProjectRecovery()
{
    {
        TempDir root("valid-manifest");
        const std::filesystem::path manifestPath = SaveProjectTwice(root.path);
        eg::Project loaded;
        bool usedBackup = true;
        std::string error;
        Check(eg::LoadProjectWithRecovery(manifestPath, loaded, usedBackup, &error),
              "a valid manifest loads: " + error);
        Check(!usedBackup, "a valid manifest does not use the backup");
        Check(loaded.modified == "2026-12-28T02:00:00Z", "the valid manifest content loads");
    }
    {
        TempDir root("missing-manifest");
        const std::filesystem::path manifestPath = SaveProjectTwice(root.path);
        std::filesystem::remove(manifestPath);
        eg::Project loaded;
        bool usedBackup = false;
        std::string error;
        Check(eg::LoadProjectWithRecovery(manifestPath, loaded, usedBackup, &error),
              "a missing manifest recovers: " + error);
        Check(usedBackup, "a missing manifest uses the backup");
        Check(loaded.modified == "2026-12-28T01:00:00Z", "the backup content loads");
        Check(loaded.manifestPath == manifestPath,
              "the recovered project keeps the original manifest path");
    }
    {
        TempDir root("empty-manifest");
        const std::filesystem::path manifestPath = SaveProjectTwice(root.path);
        WriteFile(manifestPath, "");
        eg::Project loaded;
        bool usedBackup = false;
        std::string error;
        Check(eg::LoadProjectWithRecovery(manifestPath, loaded, usedBackup, &error),
              "an empty manifest recovers: " + error);
        Check(usedBackup, "an empty manifest uses the backup");
        Check(loaded.modified == "2026-12-28T01:00:00Z", "the backup content loads");
    }
    {
        TempDir root("truncated-manifest");
        const std::filesystem::path manifestPath = SaveProjectTwice(root.path);
        WriteFile(manifestPath, "{\"format\": \"eg-proj\", \"formatVer");
        eg::Project loaded;
        bool usedBackup = false;
        std::string error;
        Check(eg::LoadProjectWithRecovery(manifestPath, loaded, usedBackup, &error),
              "a truncated manifest recovers: " + error);
        Check(usedBackup, "a truncated manifest uses the backup");
        Check(loaded.modified == "2026-12-28T01:00:00Z", "the backup content loads");
    }
    {
        TempDir root("newer-version");
        const std::filesystem::path manifestPath = SaveProjectTwice(root.path);
        std::string text = ReadFile(manifestPath);
        const std::size_t key = text.find("formatVersion");
        Check(key != std::string::npos, "test setup: the manifest carries a format version");
        const std::size_t digits = text.find_first_of("0123456789", key);
        const std::size_t digitsEnd = text.find_first_not_of("0123456789", digits);
        text.replace(digits, digitsEnd - digits, "999");
        WriteFile(manifestPath, text);
        eg::Project loaded;
        bool usedBackup = true;
        std::string error;
        Check(!eg::LoadProjectWithRecovery(manifestPath, loaded, usedBackup, &error),
              "a newer-version manifest still fails");
        Check(!usedBackup, "a newer-version manifest does not fall back to the backup");
    }
    {
        TempDir root("both-damaged");
        const std::filesystem::path manifestPath = SaveProjectTwice(root.path);
        WriteFile(manifestPath, "not json at all");
        std::filesystem::path backup = manifestPath;
        backup += ".bak";
        WriteFile(backup, "also not json");
        eg::Project loaded;
        bool usedBackup = true;
        std::string error;
        Check(!eg::LoadProjectWithRecovery(manifestPath, loaded, usedBackup, &error),
              "two damaged files fail to load");
        Check(!usedBackup, "a failed recovery does not claim the backup");
    }
    {
        TempDir root("nothing-there");
        eg::Project loaded;
        bool usedBackup = true;
        std::string error;
        Check(!eg::LoadProjectWithRecovery(root.path / "absent.egproj", loaded, usedBackup, &error),
              "a missing project without a backup fails");
        Check(!usedBackup, "no backup was used");
    }
}

void TestRecoveryFiles()
{
    TempDir root("recovery");
    const std::filesystem::path projectRoot = root.path / "project";
    const std::filesystem::path userDir = root.path / "user";

    const std::filesystem::path projectRecovery =
        eg::RecoveryPath(projectRoot, "Main Scene", userDir);
    Check(projectRecovery.parent_path().filename() == "settings",
          "a project recovery lives in the settings folder");
    const std::string fileName = eg::PathToUtf8(projectRecovery.filename());
    Check(fileName.rfind("recovery-", 0) == 0 && fileName.ends_with(".egscene"),
          "a project recovery file name carries the scene hash");
    Check(eg::RecoveryPath(projectRoot, "Main Scene", userDir) == projectRecovery,
          "the recovery path is deterministic for a scene name");
    Check(eg::RecoveryPath(projectRoot, "Other Scene", userDir) != projectRecovery,
          "different scene names hash to different recovery files");
    Check(eg::RecoveryPath({}, "Ignored", userDir) == userDir / "recovery" / "untitled.egscene",
          "without a project the recovery lives under the user config folder");

    const std::filesystem::path manifest = root.path / "project.egproj";
    WriteFile(manifest, "saved-manifest");
    // Backdate the manifest so the comparison does not depend on the file
    // system timestamp granularity between two rapid writes.
    std::filesystem::last_write_time(
        manifest, std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));

    eg::Scene scene;
    scene.AddObject(eg::ObjectType::Cube);
    std::string error;
    Check(eg::WriteRecovery(scene, projectRecovery, &error),
          "the recovery write succeeds: " + error);
    Check(std::filesystem::exists(projectRecovery), "the recovery file exists");
    eg::Scene restored;
    Check(eg::LoadScene(projectRecovery, restored, &error), "the recovery loads back: " + error);
    Check(restored.Objects().size() == scene.Objects().size(),
          "the recovery round-trips the scene");

    Check(eg::HasNewerRecovery(projectRecovery, manifest),
          "a fresh recovery counts as newer than the manifest");
    Check(eg::HasNewerRecovery(projectRecovery, root.path / "absent.egproj"),
          "a recovery without a manifest counts as newer");
    const std::filesystem::path emptyManifest = root.path / "empty.egproj";
    WriteFile(emptyManifest, "");
    Check(eg::HasNewerRecovery(projectRecovery, emptyManifest),
          "a recovery counts as newer than an empty manifest");
    Check(!eg::HasNewerRecovery(root.path / "nope.egscene", manifest),
          "a missing recovery is never newer");

    const auto now = std::filesystem::file_time_type::clock::now();
    std::filesystem::last_write_time(projectRecovery, now - std::chrono::hours(1));
    std::filesystem::last_write_time(manifest, now);
    Check(!eg::HasNewerRecovery(projectRecovery, manifest),
          "an older recovery is ignored");
    std::filesystem::last_write_time(projectRecovery, now + std::chrono::hours(1));
    Check(eg::HasNewerRecovery(projectRecovery, manifest),
          "a newer recovery counts again");

    eg::DiscardRecovery(projectRecovery);
    Check(!std::filesystem::exists(projectRecovery), "discard removes the recovery file");
    eg::DiscardRecovery(projectRecovery);

    // A non-ASCII scene name (Arabic) hashes and round-trips like any other.
    const std::string arabicName = "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85";
    const std::filesystem::path arabicRecovery =
        eg::RecoveryPath(projectRoot, arabicName, userDir);
    Check(arabicRecovery != projectRecovery,
          "a non-ASCII scene name hashes to its own recovery file");
    Check(eg::WriteRecovery(scene, arabicRecovery, &error),
          "the non-ASCII recovery writes: " + error);
    eg::Scene restoredArabic;
    Check(eg::LoadScene(arabicRecovery, restoredArabic, &error),
          "the non-ASCII recovery loads: " + error);
    Check(restoredArabic.Objects().size() == scene.Objects().size(),
          "the non-ASCII recovery round-trips the scene");
}

void TestDirtyCheckPolicy()
{
    eg::DirtyCheckPolicy policy;
    // Movement only (no input event, no state change): never checks.
    for (int attempt = 0; attempt < 5; ++attempt)
        Check(!policy.Update(false, false, true),
              "movement alone never triggers a dirty check");
    // An input event schedules exactly one check on the next call.
    Check(!policy.Update(true, false, true), "an input event defers its check by one frame");
    Check(policy.Update(false, false, true), "the deferred check runs on the next call");
    Check(!policy.Update(false, false, true), "the deferred check runs exactly once");
    // State changes and an invalid cache check immediately.
    Check(policy.Update(false, true, true), "a state change checks immediately");
    Check(policy.Update(false, false, false), "an invalid cache checks immediately");
}

// NullRenderer always reports upload failure, so the cache test derives a
// renderer whose uploads succeed (and are remembered by key).
class UploadingRenderer final : public eg::render::NullRenderer {
public:
    eg::render::MeshHandle UploadMesh(std::string_view key,
                                      const eg::ModelData&) override
    {
        m_keys.insert(std::string(key));
        return ++m_next;
    }

    bool HasMesh(std::string_view key) const override
    {
        return m_keys.contains(std::string(key));
    }

private:
    eg::render::MeshHandle m_next = 0;
    std::unordered_set<std::string> m_keys;
};

void TestFailedModelLoadRemembered()
{
    TempDir root("model-failure");
    const std::filesystem::path modelPath = root.path / "broken.fbx";
    WriteFile(modelPath, "this is not an fbx file");
    // Backdate the broken file so the retry checks below do not depend on
    // the file system timestamp granularity between two rapid writes.
    std::error_code timeError;
    std::filesystem::last_write_time(
        modelPath, std::filesystem::file_time_type::clock::now() - std::chrono::hours(1),
        timeError);
    Check(!timeError, "test setup: could not backdate the broken model");

    eg::SceneObject object;
    object.type = eg::ObjectType::Model;
    object.modelPath = "broken.fbx";
    object.modelHash = 12345;

    UploadingRenderer renderer;
    eg::editor::ModelCache cache;
    std::string error;
    Check(cache.EnsureUploaded(object, modelPath, renderer, true, &error) ==
              eg::editor::ModelLoadState::Failed,
          "a broken model must not upload");
    Check(!error.empty(), "a broken model must report an error");
    const std::string firstError = error;
    Check(cache.EnsureUploaded(object, modelPath, renderer, true, &error) ==
              eg::editor::ModelLoadState::Failed,
          "an unchanged broken model must stay unloaded");
    Check(error == firstError, "the stored error is reported without reimporting");
    Check(cache.ImportAttempts() == 1, "an unchanged broken model is imported only once");

    // Rewriting the file with valid bytes and a newer write time is a retry.
    WriteFile(modelPath,
              ReadFile(std::filesystem::path(EG_ENGINE_TEST_DATA_DIR) / "data" / "cube.fbx"));
    std::filesystem::last_write_time(
        modelPath, std::filesystem::file_time_type::clock::now() + std::chrono::hours(1),
        timeError);
    Check(!timeError, "test setup: could not future-date the rewritten model");
    Check(cache.EnsureUploaded(object, modelPath, renderer, true, &error) ==
              eg::editor::ModelLoadState::Ready,
          "the rewritten model uploads: " + error);
    Check(cache.ImportAttempts() == 2, "a changed model file is imported again");
    Check(cache.Find(object) != nullptr, "the imported model is cached");
}

void TestModelLoadsInBackground()
{
    const std::filesystem::path cubePath =
        std::filesystem::path(EG_ENGINE_TEST_DATA_DIR) / "data" / "cube.fbx";

    eg::SceneObject object;
    object.type = eg::ObjectType::Model;
    object.modelPath = "cube.fbx";
    object.modelHash = 777;

    UploadingRenderer renderer;
    eg::editor::ModelCache cache;
    std::string error;
    // The import runs on a worker: the first non-blocking call only starts it.
    Check(cache.EnsureUploaded(object, cubePath, renderer, false, &error) ==
              eg::editor::ModelLoadState::Loading,
          "a non-blocking call starts the import without waiting");
    Check(cache.HasPending(), "the started import is pending");

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    eg::editor::ModelLoadState state = eg::editor::ModelLoadState::Loading;
    while (state == eg::editor::ModelLoadState::Loading &&
           std::chrono::steady_clock::now() < deadline) {
        state = cache.EnsureUploaded(object, cubePath, renderer, false, &error);
    }
    Check(state == eg::editor::ModelLoadState::Ready,
          "polling eventually reports the model ready: " + error);
    Check(!cache.HasPending(), "nothing remains pending once ready");
    Check(cache.ImportAttempts() == 1, "the model was imported exactly once");
    Check(cache.Find(object) != nullptr, "the imported model is cached");
}

void TestClearWhileModelLoading()
{
    const std::filesystem::path cubePath =
        std::filesystem::path(EG_ENGINE_TEST_DATA_DIR) / "data" / "cube.fbx";

    eg::SceneObject object;
    object.type = eg::ObjectType::Model;
    object.modelPath = "cube.fbx";
    object.modelHash = 888;

    UploadingRenderer renderer;
    eg::editor::ModelCache cache;
    std::string error;
    Check(cache.EnsureUploaded(object, cubePath, renderer, false, &error) ==
              eg::editor::ModelLoadState::Loading,
          "setup: the import started");
    // Clearing must retire the in-flight import without blocking or crashing.
    cache.Clear(renderer);
    Check(cache.Size() == 0, "clear drops cached entries while loading");
    Check(cache.EnsureUploaded(object, cubePath, renderer, true, &error) ==
              eg::editor::ModelLoadState::Ready,
          "the model loads again after a clear during loading: " + error);
    Check(cache.Find(object) != nullptr, "the model is cached after reloading");
}

void TestTransformInterpolation()
{
    eg::Transform previous;
    previous.position = {0.0F, 0.0F, 0.0F};
    previous.rotation = {0.0F, 350.0F, 0.0F};
    previous.scale = {1.0F, 2.0F, 3.0F};
    eg::Transform current;
    current.position = {1.0F, 2.0F, 2.0F};
    current.rotation = {0.0F, 10.0F, 30.0F};
    current.scale = {3.0F, 4.0F, 5.0F};

    const eg::Transform atStart = eg::InterpolateTransform(previous, current, 0.0F);
    Check(atStart.position.x == 0.0F && atStart.position.y == 0.0F &&
              atStart.position.z == 0.0F,
          "alpha 0 keeps the previous position");
    Check(atStart.scale.x == 1.0F && atStart.scale.y == 2.0F && atStart.scale.z == 3.0F,
          "alpha 0 keeps the previous scale");

    const eg::Transform middle = eg::InterpolateTransform(previous, current, 0.5F);
    Check(middle.position.x == 0.5F && middle.position.y == 1.0F && middle.position.z == 1.0F,
          "alpha 0.5 halves the position");
    Check(middle.scale.x == 2.0F && middle.scale.y == 3.0F && middle.scale.z == 4.0F,
          "alpha 0.5 halves the scale");
    // 350 -> 10 takes the short way through 0/360, never backwards through 180.
    Check(eg::WrapDegrees360(middle.rotation.y) == 0.0F,
          "rotation wraps through 0 along the shortest arc");
    Check(middle.rotation.z == 15.0F, "rotation lerps along the shortest arc");

    const eg::Transform atEnd = eg::InterpolateTransform(previous, current, 1.0F);
    Check(atEnd.position.x == 1.0F && atEnd.position.y == 2.0F && atEnd.position.z == 2.0F,
          "alpha 1 reaches the current position");

    eg::Transform teleported = current;
    teleported.position = {100.0F, 0.0F, 0.0F};
    const eg::Transform snapped = eg::InterpolateTransform(previous, teleported, 0.5F);
    Check(snapped.position.x == 100.0F, "a teleport snaps to the current transform");

    // Capture/Apply/Restore around a simulated tick.
    eg::Scene scene;
    eg::SceneObject& movingRef = scene.AddObject(eg::ObjectType::Cube);
    movingRef.transform = previous;
    const std::uint64_t movingId = movingRef.id;
    eg::SceneObject& deadRef = scene.AddObject(eg::ObjectType::Cube);
    deadRef.transform = previous;
    const std::uint64_t deadId = deadRef.id;

    eg::TransformInterpolator interpolator;
    interpolator.Capture(scene);
    eg::SceneObject& ticked = *scene.FindObject(movingId);
    ticked.transform = current;
    eg::SceneObject& died = *scene.FindObject(deadId);
    died.transform.position = {7.0F, 7.0F, 7.0F};
    died.runtimeDead = true;

    // An object created after the capture (mid-tick) is left alone.
    eg::SceneObject& createdRef = scene.AddObject(eg::ObjectType::Cube);
    const std::uint64_t createdId = createdRef.id;
    createdRef.transform.position = {9.0F, 9.0F, 9.0F};

    // Applying to a different scene is a no-op.
    eg::Scene other;
    eg::SceneObject& outsider = other.AddObject(eg::ObjectType::Cube);
    outsider.transform.position = {5.0F, 5.0F, 5.0F};
    interpolator.Apply(other, 0.5F);
    Check(outsider.transform.position.x == 5.0F,
          "apply ignores a scene other than the captured one");

    interpolator.Apply(scene, 0.5F);
    const eg::SceneObject& movingNow = *scene.FindObject(movingId);
    Check(movingNow.transform.position.x == 0.5F && movingNow.transform.position.y == 1.0F,
          "apply renders between ticks");
    const eg::SceneObject& createdNow = *scene.FindObject(createdId);
    Check(createdNow.transform.position.x == 9.0F,
          "objects created after capture keep their transform");
    // FindObject never returns runtimeDead objects, so scan Objects() here.
    const eg::SceneObject* deadNow = nullptr;
    for (const eg::SceneObject& object : scene.Objects()) {
        if (object.id == deadId)
            deadNow = &object;
    }
    Check(deadNow != nullptr && deadNow->transform.position.x == 7.0F,
          "runtimeDead objects are never interpolated");

    interpolator.Restore(scene);
    const eg::SceneObject& restored = *scene.FindObject(movingId);
    Check(restored.transform.position.x == 1.0F && restored.transform.position.y == 2.0F &&
              restored.transform.position.z == 2.0F,
          "restore returns the exact ticked values");
    Check(eg::WrapDegrees360(restored.transform.rotation.y) == 10.0F,
          "restore returns the exact ticked rotation");

    interpolator.Clear();
    interpolator.Apply(scene, 0.5F);
    Check(scene.FindObject(movingId)->transform.position.x == 1.0F,
          "apply after clear does nothing");
}

void TestFindObjectCache()
{
    eg::Scene scene;
    eg::SceneObject& firstRef = scene.AddObject(eg::ObjectType::Cube);
    firstRef.name = "first";
    const std::uint64_t firstId = firstRef.id;
    eg::SceneObject& secondRef = scene.AddObject(eg::ObjectType::Cube);
    secondRef.name = "second";
    const std::uint64_t secondId = secondRef.id;
    eg::SceneObject& thirdRef = scene.AddObject(eg::ObjectType::Cube);
    thirdRef.name = "third";
    const std::uint64_t thirdId = thirdRef.id;

    // Prime the cache, then remove an earlier object: indices shift.
    Check(scene.FindObject(secondId) != nullptr, "setup: second object found");
    Check(scene.RemoveObject(firstId), "setup: first object removed");
    const eg::SceneObject* second = scene.FindObject(secondId);
    Check(second != nullptr && second->name == "second",
          "lookup stays correct after an earlier removal shifts indices");
    Check(scene.FindObject(firstId) == nullptr, "a removed object is not found");

    // Reorder through Objects() directly (the cache is not invalidated).
    std::swap(scene.Objects().front(), scene.Objects().back());
    Check(scene.FindObject(secondId)->name == "second",
          "lookup stays correct after reordering Objects()");
    Check(scene.FindObject(thirdId)->name == "third",
          "lookup stays correct after reordering Objects() (third)");

    // A runtimeDead object is never returned, even when the cache knows it.
    scene.FindObject(secondId)->runtimeDead = true;
    Check(scene.FindObject(secondId) == nullptr,
          "a runtimeDead object is never returned, even if cached");

    // ReplaceObjects swaps the whole list under the cache.
    std::vector<eg::SceneObject> replacements;
    replacements.push_back(eg::SceneObject{});
    replacements.back().id = 4242;
    replacements.back().name = "replacement";
    Check(scene.ReplaceObjects(replacements), "setup: objects replaced");
    Check(scene.FindObject(thirdId) == nullptr, "replaced-away objects are not found");
    const eg::SceneObject* replacement = scene.FindObject(4242);
    Check(replacement != nullptr && replacement->name == "replacement",
          "lookup finds objects added by ReplaceObjects");
}

void TestUndoByteBudget()
{
    eg::Scene scene;
    eg::SceneObject& objectRef = scene.AddObject(eg::ObjectType::Cube);
    objectRef.name = "a";
    const std::uint64_t objectId = objectRef.id;
    const eg::SceneObject beforeFirst = objectRef;
    eg::SceneObject afterFirst = beforeFirst;
    afterFirst.name = "b";
    eg::SceneObject afterSecond = afterFirst;
    afterSecond.name = "c";

    // A one-byte budget can never hold two commands: only the newest stays,
    // and undoing it still works.
    eg::editor::EditorHistory tiny(128, 1);
    tiny.PushObjectEdit(beforeFirst, afterFirst);
    tiny.PushObjectEdit(afterFirst, afterSecond);
    Check(tiny.Size() == 1, "a tiny byte budget keeps only the newest command");

    *scene.FindObject(objectId) = afterSecond;
    Check(tiny.Undo(scene), "undo works with only the newest command kept");
    Check(scene.FindObject(objectId)->name == "b",
          "undo restores the newest command's before state");

    // The default byte budget is generous, so the 128-entry count rules.
    eg::editor::EditorHistory history;
    for (int step = 0; step < 200; ++step) {
        eg::Transform beforeTransform;
        eg::Transform afterTransform;
        afterTransform.position.x = static_cast<float>(step + 1);
        history.Push({{objectId, beforeTransform}}, {{objectId, afterTransform}});
    }
    Check(history.Size() == 128, "the default history keeps 128 entries");
}

} // namespace

int main()
{
    TestTwoDifferentSourcesKeepBoth();
    TestIdenticalBytesAreReused();
    TestSourceAlreadyAtDestination();
    TestMissingSourceFails();
    TestNonAsciiName();
    TestWriteKeepExisting();
    TestDurableWriteKeepsBackup();
    TestProjectRecovery();
    TestRecoveryFiles();
    TestDirtyCheckPolicy();
    TestFailedModelLoadRemembered();
    TestModelLoadsInBackground();
    TestClearWhileModelLoading();
    TestTransformInterpolation();
    TestFindObjectCache();
    TestUndoByteBudget();
    std::cout << "Robustness tests passed\n";
    return EXIT_SUCCESS;
}
