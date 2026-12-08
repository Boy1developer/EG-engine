#include <eg/engine/SceneSerializer.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace eg {
namespace {

using Json = nlohmann::json;

// Version 2 added physics properties. Version 1 files still load, without collision.
constexpr int kFormatVersion = 2;
constexpr std::uint64_t kMaximumId = std::uint64_t{1} << 53;

Json ToJson(const Vec3& value)
{
    if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z))
        throw std::runtime_error("a transform contains an invalid number");
    return Json::array({value.x, value.y, value.z});
}

Vec3 ToVec3(const Json& value)
{
    if (!value.is_array() || value.size() != 3)
        throw std::runtime_error("a transform value must have three numbers");
    const Vec3 result{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
    if (!std::isfinite(result.x) || !std::isfinite(result.y) || !std::isfinite(result.z))
        throw std::runtime_error("a transform contains an invalid number");
    return result;
}

const char* BodyName(const BodyType body)
{
    switch (body) {
    case BodyType::None: return "none";
    case BodyType::Static: return "static";
    case BodyType::Dynamic: return "dynamic";
    }
    return "none";
}

BodyType ToBodyType(const std::string& name)
{
    if (name == "none") return BodyType::None;
    if (name == "static") return BodyType::Static;
    if (name == "dynamic") return BodyType::Dynamic;
    throw std::runtime_error("unknown body type: " + name);
}

float FiniteNumber(const float value)
{
    if (!std::isfinite(value))
        throw std::runtime_error("a physics value is an invalid number");
    return value;
}

} // namespace

bool SaveScene(const Scene& scene, const std::filesystem::path& path, std::string& error)
{
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    try {
        Json objects = Json::array();
        for (const SceneObject& object : scene.Objects()) {
            objects.push_back({
                {"id", object.id},
                {"type", object.type == ObjectType::Cube ? "cube" : "capsule"},
                {"name", object.name},
                {"position", ToJson(object.transform.position)},
                {"rotation", ToJson(object.transform.rotation)},
                {"scale", ToJson(object.transform.scale)},
                {"body", BodyName(object.physics.body)},
                {"mass", FiniteNumber(object.physics.mass)},
                {"friction", FiniteNumber(object.physics.friction)},
                {"restitution", FiniteNumber(object.physics.restitution)},
            });
        }
        const Json document{
            {"version", kFormatVersion},
            {"nextId", scene.NextId()},
            {"cubeCount", scene.CubeCount()},
            {"capsuleCount", scene.CapsuleCount()},
            {"objects", std::move(objects)},
        };

        // Write beside the target and rename, so a failed save keeps the old file.
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            if (!file)
                throw std::runtime_error("could not open the file for writing");
            file << document.dump(2, ' ', false, Json::error_handler_t::replace) << '\n';
            file.close();
            if (!file)
                throw std::runtime_error("could not write the file");
        }
        std::filesystem::rename(temporary, path);
        return true;
    } catch (const std::exception& exception) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        error = exception.what();
        return false;
    }
}

bool LoadScene(Scene& scene, const std::filesystem::path& path, std::string& error)
{
    try {
        std::ifstream file(path, std::ios::binary);
        if (!file)
            throw std::runtime_error("could not open the file");
        const Json document = Json::parse(file);
        const int version = document.at("version").get<int>();
        if (version < 1 || version > kFormatVersion)
            throw std::runtime_error("unsupported scene format version");

        std::vector<SceneObject> objects;
        std::set<std::uint64_t> ids;
        const Json& entries = document.at("objects");
        if (!entries.is_array())
            throw std::runtime_error("\"objects\" must be a list");
        for (const Json& entry : entries) {
            SceneObject object;
            object.id = entry.at("id").get<std::uint64_t>();
            if (object.id == 0 || object.id >= kMaximumId || !ids.insert(object.id).second)
                throw std::runtime_error("object IDs must be unique positive numbers");
            const std::string type = entry.at("type").get<std::string>();
            if (type == "cube")
                object.type = ObjectType::Cube;
            else if (type == "capsule")
                object.type = ObjectType::Capsule;
            else
                throw std::runtime_error("unknown object type: " + type);
            object.name = entry.at("name").get<std::string>();
            object.transform.position = ToVec3(entry.at("position"));
            object.transform.rotation = ToVec3(entry.at("rotation"));
            object.transform.scale = ToVec3(entry.at("scale"));
            if (version >= 2) {
                object.physics.body = ToBodyType(entry.at("body").get<std::string>());
                object.physics.mass = FiniteNumber(entry.at("mass").get<float>());
                object.physics.friction = FiniteNumber(entry.at("friction").get<float>());
                object.physics.restitution = FiniteNumber(entry.at("restitution").get<float>());
            } else {
                object.physics.body = BodyType::None;
            }
            objects.push_back(std::move(object));
        }

        const auto nextId = document.at("nextId").get<std::uint64_t>();
        if (nextId >= kMaximumId)
            throw std::runtime_error("\"nextId\" is out of range");
        scene.Load(std::move(objects), nextId, document.at("cubeCount").get<std::uint32_t>(),
                   document.at("capsuleCount").get<std::uint32_t>());
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

} // namespace eg
