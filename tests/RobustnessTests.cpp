// Robustness tests: asset copying must never overwrite existing files.
#include <eg/engine/AssetCopy.hpp>
#include <eg/engine/AtomicFile.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/Scene.hpp>
#include <eg/engine/SceneSerializer.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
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
    std::cout << "Robustness tests passed\n";
    return EXIT_SUCCESS;
}
