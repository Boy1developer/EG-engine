// Loads every reference benchmark project so a broken scene or a scene
// format change fails on Linux CI instead of only on the owner's machine.
#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/SceneSerializer.hpp>

#include <cstdlib>
#include <filesystem>
#include <iostream>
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

} // namespace

int main()
{
    const std::filesystem::path benchDirectory =
        std::filesystem::path(EG_ENGINE_TEST_DATA_DIR) / "bench";
    const struct {
        const char* name;
        std::size_t objects;
    } references[] = {
        {"S1", 0},
        {"S2", 101},
        {"S3", 508},
        {"S4", 21},
        {"S5", 29},
    };
    for (const auto& reference : references) {
        const std::filesystem::path path =
            benchDirectory / (std::string(reference.name) + ".egproj");
        eg::Project project;
        std::string error;
        Check(eg::LoadProject(path, project, &error),
              std::string("bench project loads: ") + reference.name + " - " + error);
        Check(project.scenes.size() == 1,
              std::string("bench project has one scene: ") + reference.name);
        eg::Scene scene;
        Check(eg::DeserializeScene(project.scenes[0].document, scene, &error),
              std::string("bench scene loads: ") + reference.name + " - " + error);
        Check(scene.Objects().size() == reference.objects,
              std::string("bench scene object count: ") + reference.name);
    }
    std::cout << "All benchmark scenes load\n";
    return EXIT_SUCCESS;
}
