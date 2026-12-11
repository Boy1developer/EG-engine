#include <eg/engine/assets/ModelData.hpp>

#include <ufbx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace eg {
namespace {

constexpr std::uintmax_t kMaximumFbxBytes = 512ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kMaximumTriangles = 10'000'000ULL;

void SetError(std::string* error, std::string message)
{
    if (error != nullptr) *error = std::move(message);
}

std::string ToString(const ufbx_string& value)
{
    if (value.data == nullptr || value.length == 0) return {};
    return {value.data, value.length};
}

float Clamp01(const double value)
{
    if (!std::isfinite(value)) return 0.0F;
    return static_cast<float>((std::clamp)(value, 0.0, 1.0));
}

bool Finite(const ufbx_real value)
{
    return std::isfinite(static_cast<double>(value));
}

struct Vec3d {
    double x = 0.0, y = 0.0, z = 0.0;
};

Vec3d Cross(const Vec3d a, const Vec3d b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Dot(const Vec3d a, const Vec3d b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

std::string PathToUtf8(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::filesystem::path PathFromUtf8(const std::string_view text)
{
    const auto* begin = reinterpret_cast<const char8_t*>(text.data());
    return std::filesystem::path(std::u8string(begin, begin + text.size()));
}

std::string LeafName(const std::string_view text)
{
    const std::size_t separator = text.find_last_of("/\\");
    return separator == std::string_view::npos
        ? std::string(text)
        : std::string(text.substr(separator + 1));
}

class FbxImporter {
public:
    explicit FbxImporter(std::filesystem::path sourceDirectory)
        : m_sourceDirectory(std::move(sourceDirectory))
    {
    }

    bool Import(const std::filesystem::path& path, ModelData& result, std::string* error)
    {
        const std::string utf8Path = PathToUtf8(path);
        ufbx_load_opts options{};
        options.ignore_animation = true;
        // Deterministic single-threaded ASCII parsing: avoids the threaded
        // array/object fast paths on the editor import path (binary FBX
        // loading is unaffected).
        options.force_single_thread_ascii_parsing = true;
        options.generate_missing_normals = true;
        options.ignore_missing_external_files = true;
        options.use_blender_pbr_material = true;
        options.target_axes = ufbx_axes_left_handed_y_up;
        options.target_unit_meters = 1.0;
        options.space_conversion = UFBX_SPACE_CONVERSION_TRANSFORM_ROOT;

        ufbx_error loadError{};
        const std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> scene(
            ufbx_load_file_len(utf8Path.data(), utf8Path.size(), &options, &loadError),
            &ufbx_free_scene);
        if (!scene) {
            char description[512]{};
            ufbx_format_error(description, sizeof(description), &loadError);
            SetError(error, "Failed to import FBX: " + std::string(description));
            return false;
        }

        m_model = ModelData{};
        for (std::size_t index = 0; index < scene->metadata.warnings.count; ++index) {
            const ufbx_warning& warning = scene->metadata.warnings.data[index];
            std::string message = ToString(warning.description);
            if (message.empty()) message = "ufbx reported a warning";
            if (warning.count > 1)
                message += " (repeated " + std::to_string(warning.count) + " times)";
            m_model.warnings.push_back(std::move(message));
        }

        std::vector<ufbx_node*> stack;
        if (scene->root_node != nullptr) stack.push_back(scene->root_node);
        while (!stack.empty()) {
            ufbx_node* node = stack.back();
            stack.pop_back();
            ++m_nodesVisited;
            for (std::size_t index = 0; index < node->children.count; ++index)
                stack.push_back(node->children.data[index]);
            if (node->mesh != nullptr && !AppendMeshInstance(*node, error))
                return false;
        }

        if (m_model.indices.empty()) {
            SetError(error, "FBX file contains no mesh geometry (nodes=" +
                            std::to_string(m_nodesVisited) +
                            ", meshInstances=" + std::to_string(m_meshInstances) +
                            ", faces=" + std::to_string(m_facesSeen) +
                            ", materialParts=" + std::to_string(m_partsSeen) +
                            ", sceneNodes=" + std::to_string(scene->nodes.count) +
                            ", sceneMeshes=" + std::to_string(scene->meshes.count) +
                            ", sceneMaterials=" +
                            std::to_string(scene->materials.count) + ").");
            return false;
        }
        result = std::move(m_model);
        return true;
    }

private:
    void Warn(std::string message)
    {
        m_model.warnings.push_back(std::move(message));
    }

    std::optional<std::string> ResolveTextureMap(const ufbx_material_map& map)
    {
        if (!map.texture_enabled || map.texture == nullptr) return std::nullopt;
        ufbx_texture* texture = map.texture;
        const auto cached = m_texturePaths.find(texture);
        if (cached != m_texturePaths.end()) return cached->second;

        std::optional<std::string> resolved;
        if (texture->content.data != nullptr && texture->content.size > 0) {
            std::string name = LeafName(ToString(texture->filename));
            if (name.empty())
                name = "embedded_texture_" + std::to_string(m_model.embeddedTextures.size()) + ".bin";
            EmbeddedTexture embedded;
            embedded.name = name;
            const auto* bytes = static_cast<const std::uint8_t*>(texture->content.data);
            embedded.contents.assign(bytes, bytes + texture->content.size);
            m_model.embeddedTextures.push_back(std::move(embedded));
            resolved = name;
        } else {
            const std::string relative = ToString(texture->relative_filename);
            const std::string absolute = ToString(texture->absolute_filename);
            const std::string filename = ToString(texture->filename);
            std::vector<std::filesystem::path> candidates;
            if (!relative.empty()) candidates.push_back(m_sourceDirectory / PathFromUtf8(relative));
            const std::string relativeLeaf = LeafName(relative.empty() ? filename : relative);
            if (!relativeLeaf.empty()) candidates.push_back(m_sourceDirectory / PathFromUtf8(relativeLeaf));
            if (!filename.empty() && filename != relativeLeaf)
                candidates.push_back(m_sourceDirectory / PathFromUtf8(LeafName(filename)));
            if (!absolute.empty()) candidates.push_back(PathFromUtf8(absolute));
            std::error_code ignored;
            for (const std::filesystem::path& candidate : candidates) {
                if (std::filesystem::exists(candidate, ignored)) {
                    resolved = PathToUtf8(candidate);
                    break;
                }
            }
            if (!resolved) {
                const std::string shown = !relativeLeaf.empty() ? relativeLeaf
                    : (!filename.empty() ? filename : std::string("unknown texture"));
                Warn("Texture not found: " + shown);
                resolved = std::string{};
            }
        }
        m_texturePaths.emplace(texture, *resolved);
        return resolved;
    }

    std::optional<Vec3> MapVec3(const ufbx_material_map& map) const
    {
        if (!map.has_value || map.value_components < 3) return std::nullopt;
        return Vec3{Clamp01(map.value_vec3.x), Clamp01(map.value_vec3.y), Clamp01(map.value_vec3.z)};
    }

    std::optional<float> MapReal(const ufbx_material_map& map) const
    {
        if (!map.has_value || map.value_components < 1) return std::nullopt;
        return Clamp01(map.value_real);
    }

    Material ConvertMaterial(const ufbx_material* material)
    {
        Material converted{};
        const ufbx_material_pbr_maps& pbr = material->pbr;
        const ufbx_material_fbx_maps& fbx = material->fbx;

        if (const auto color = MapVec3(pbr.base_color)) converted.baseColor = *color;
        else if (const auto color = MapVec3(fbx.diffuse_color)) converted.baseColor = *color;
        if (const auto metallic = MapReal(pbr.metalness)) converted.metallic = *metallic;
        if (const auto roughness = MapReal(pbr.roughness)) converted.roughness = *roughness;
        if (const auto occlusion = MapReal(pbr.ambient_occlusion))
            converted.occlusionStrength = *occlusion;

        std::optional<Vec3> emissiveColor = MapVec3(pbr.emission_color);
        if (!emissiveColor) emissiveColor = MapVec3(fbx.emission_color);
        float emissiveFactor = 1.0F;
        if (const auto factor = MapReal(pbr.emission_factor)) emissiveFactor = *factor;
        else if (const auto factor = MapReal(fbx.emission_factor)) emissiveFactor = *factor;
        if (emissiveColor) {
            // Keep the color unscaled; the factor becomes emissionIntensity
            // (the shader multiplies color x intensity x map), which keeps
            // the previous product-identical result.
            converted.emissive = *emissiveColor;
            converted.emissionIntensity = emissiveFactor;
        }

        const auto assignMap = [this](const ufbx_material_map& primary,
                                      const ufbx_material_map* fallback,
                                      std::string& target) {
            if (const auto path = ResolveTextureMap(primary); path && !path->empty()) {
                target = *path;
                return;
            }
            if (fallback != nullptr) {
                if (const auto path = ResolveTextureMap(*fallback); path && !path->empty())
                    target = *path;
            }
        };
        assignMap(pbr.base_color, &fbx.diffuse_color, converted.albedoMap);
        assignMap(pbr.normal_map, &fbx.normal_map, converted.normalMap);
        assignMap(pbr.roughness, nullptr, converted.roughnessMap);
        assignMap(pbr.metalness, nullptr, converted.metallicMap);
        assignMap(pbr.ambient_occlusion, nullptr, converted.aoMap);
        assignMap(pbr.emission_color, &fbx.emission_color, converted.emissiveMap);
        assignMap(pbr.specular_color, &fbx.specular_color, converted.specularMap);
        assignMap(pbr.displacement_map, &fbx.displacement, converted.heightMap);
        assignMap(pbr.coat_factor, nullptr, converted.clearCoatMaskMap);

        // Extended PBR scalars from ufbx's PBR maps (values only; textured
        // variants of these factors are picked up as maps where noted).
        if (const auto specular = MapVec3(pbr.specular_color))
            converted.specularColor = *specular;
        else if (const auto specular = MapVec3(fbx.specular_color))
            converted.specularColor = *specular;
        if (pbr.specular_ior.has_value && pbr.specular_ior.value_components >= 1)
            converted.ior = (std::clamp)(static_cast<float>(pbr.specular_ior.value_real),
                                         1.0F, 4.0F);
        if (const auto coat = MapReal(pbr.coat_factor)) converted.clearCoat = *coat;
        if (material->features.coat_roughness_as_glossiness.enabled) {
            if (const auto gloss = MapReal(pbr.coat_glossiness))
                converted.clearCoatSmoothness = *gloss;
        } else if (const auto rough = MapReal(pbr.coat_roughness)) {
            converted.clearCoatSmoothness = 1.0F - *rough;
        }
        if (const auto sheenFactor = MapReal(pbr.sheen_factor)) {
            if (const auto sheen = MapVec3(pbr.sheen_color))
                converted.sheenColor = {sheen->x * *sheenFactor, sheen->y * *sheenFactor,
                                        sheen->z * *sheenFactor};
        }
        if (const auto sheenRoughness = MapReal(pbr.sheen_roughness))
            converted.sheenRoughness = *sheenRoughness;
        if (const auto anisotropy = MapReal(pbr.specular_anisotropy))
            converted.anisotropy = *anisotropy;
        if (const auto transmission = MapReal(pbr.transmission_factor))
            converted.transmission = *transmission;
        if (const auto bump = MapReal(fbx.bump_factor)) converted.normalScale = *bump;
        if (const auto displacement = MapReal(fbx.displacement_factor))
            converted.heightScale = *displacement * 0.05F;

        // Opacity: prefer the PBR opacity map, fall back to FBX transparency.
        std::optional<float> opacity = MapReal(pbr.opacity);
        if (!opacity) {
            if (const auto transparency = MapReal(fbx.transparency_factor))
                opacity = 1.0F - *transparency;
        }
        if (opacity) {
            converted.opacity = *opacity;
            if (*opacity < 1.0F) converted.surfaceType = SurfaceType::Fade;
        }
        if (material->features.double_sided.enabled)
            converted.renderFace = RenderFace::Both;
        return converted;
    }

    std::uint32_t MaterialSlotFor(const ufbx_material* material)
    {
        if (material == nullptr) {
            if (!m_hasDefaultSlot) {
                m_defaultSlot = static_cast<std::uint32_t>(m_model.importedMaterials.size());
                Material fallback{};
                fallback.baseColor = {0.8F, 0.8F, 0.8F};
                m_model.importedMaterials.push_back(fallback);
                m_hasDefaultSlot = true;
            }
            return m_defaultSlot;
        }
        const auto found = m_materialSlots.find(material);
        if (found != m_materialSlots.end()) return found->second;
        const std::uint32_t slot =
            static_cast<std::uint32_t>(m_model.importedMaterials.size());
        m_model.importedMaterials.push_back(ConvertMaterial(material));
        m_materialSlots.emplace(material, slot);
        return slot;
    }

    // Inverse-transpose of the upper 3x3 of `geometry_to_world`, returned as
    // the three cross-product columns scaled by 1/determinant.
    static void NormalMatrix(const ufbx_matrix& matrix, Vec3d columns[3], double& determinant)
    {
        const Vec3d a{matrix.cols[0].x, matrix.cols[0].y, matrix.cols[0].z};
        const Vec3d b{matrix.cols[1].x, matrix.cols[1].y, matrix.cols[1].z};
        const Vec3d c{matrix.cols[2].x, matrix.cols[2].y, matrix.cols[2].z};
        determinant = Dot(a, Cross(b, c));
        if (std::abs(determinant) < 1e-300) {
            columns[0] = {1.0, 0.0, 0.0};
            columns[1] = {0.0, 1.0, 0.0};
            columns[2] = {0.0, 0.0, 1.0};
            return;
        }
        columns[0] = Cross(b, c);
        columns[1] = Cross(c, a);
        columns[2] = Cross(a, b);
    }

    static Vec3 TransformNormal(const Vec3d columns[3], const double determinant, const Vec3d normal)
    {
        const double scale = determinant == 0.0 ? 1.0 : 1.0 / determinant;
        const Vec3d transformed{
            columns[0].x * normal.x * scale + columns[1].x * normal.y * scale +
                columns[2].x * normal.z * scale,
            columns[0].y * normal.x * scale + columns[1].y * normal.y * scale +
                columns[2].y * normal.z * scale,
            columns[0].z * normal.x * scale + columns[1].z * normal.y * scale +
                columns[2].z * normal.z * scale};
        const double length = std::sqrt(Dot(transformed, transformed));
        if (!std::isfinite(length) || length < 1e-12) return {0.0F, 1.0F, 0.0F};
        return {static_cast<float>(transformed.x / length),
                static_cast<float>(transformed.y / length),
                static_cast<float>(transformed.z / length)};
    }

    bool AppendMeshInstance(ufbx_node& node, std::string* error)
    {
        ufbx_mesh* mesh = node.mesh;
        ++m_meshInstances;
        if (mesh == nullptr || !mesh->vertex_position.exists || mesh->num_faces == 0)
            return true;
        m_facesSeen += mesh->num_faces;
        m_partsSeen += mesh->material_parts.count;

        const ufbx_material_list& nodeMaterials = node.materials;
        const bool useNodeMaterials =
            mesh->materials.count > 0 && nodeMaterials.count == mesh->materials.count;
        const ufbx_material_list& materials = useNodeMaterials ? nodeMaterials : mesh->materials;

        Vec3d normalColumns[3];
        double determinant = 1.0;
        NormalMatrix(node.geometry_to_world, normalColumns, determinant);
        const bool flipWinding = determinant < 0.0;

        std::unordered_map<std::uint32_t, std::uint32_t> cornerToVertex;
        // ufbx_triangulate_face needs room for (face.num_indices - 2) * 3
        // indices; max_face_triangles * 3 is the documented safe size.
        std::vector<std::uint32_t> triangulated(
            (std::max)(mesh->max_face_triangles, std::size_t{3}) * 3);
        bool warnedInvalidVertex = false;

        const auto emitCorner = [&](const std::uint32_t corner, bool& valid) -> std::uint32_t {
            const auto existing = cornerToVertex.find(corner);
            if (existing != cornerToVertex.end()) return existing->second;

            const ufbx_vec3 position = ufbx_get_vertex_vec3(&mesh->vertex_position, corner);
            ufbx_vec3 normal{};
            normal.y = 1.0;
            if (mesh->vertex_normal.exists)
                normal = ufbx_get_vertex_vec3(&mesh->vertex_normal, corner);
            ufbx_vec2 uv{};
            if (mesh->vertex_uv.exists)
                uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, corner);

            const ufbx_vec3 world = ufbx_transform_position(&node.geometry_to_world, position);
            if (!Finite(world.x) || !Finite(world.y) || !Finite(world.z) ||
                !Finite(normal.x) || !Finite(normal.y) || !Finite(normal.z) ||
                !Finite(uv.x) || !Finite(uv.y)) {
                valid = false;
                if (!warnedInvalidVertex) {
                    warnedInvalidVertex = true;
                    Warn("Skipped faces that reference non-finite vertex data.");
                }
                return 0;
            }
            const Vec3 transformedNormal = TransformNormal(
                normalColumns, determinant, {normal.x, normal.y, normal.z});

            MeshVertex vertex;
            vertex.px = static_cast<float>(world.x);
            vertex.py = static_cast<float>(world.y);
            vertex.pz = static_cast<float>(world.z);
            vertex.nx = transformedNormal.x;
            vertex.ny = transformedNormal.y;
            vertex.nz = transformedNormal.z;
            vertex.u = static_cast<float>(uv.x);
            // FBX UVs are bottom-left origin; the renderer's texture space is
            // top-left (matching stb_image row order), so flip V.
            vertex.v = static_cast<float>(1.0 - uv.y);

            const std::uint32_t index = static_cast<std::uint32_t>(m_model.vertices.size());
            if (index == std::numeric_limits<std::uint32_t>::max()) {
                valid = false;
                return 0;
            }
            m_model.vertices.push_back(vertex);
            if (m_model.vertices.size() == 1) {
                m_model.boundsMin = {vertex.px, vertex.py, vertex.pz};
                m_model.boundsMax = m_model.boundsMin;
            } else {
                m_model.boundsMin.x = (std::min)(m_model.boundsMin.x, vertex.px);
                m_model.boundsMin.y = (std::min)(m_model.boundsMin.y, vertex.py);
                m_model.boundsMin.z = (std::min)(m_model.boundsMin.z, vertex.pz);
                m_model.boundsMax.x = (std::max)(m_model.boundsMax.x, vertex.px);
                m_model.boundsMax.y = (std::max)(m_model.boundsMax.y, vertex.py);
                m_model.boundsMax.z = (std::max)(m_model.boundsMax.z, vertex.pz);
            }
            cornerToVertex.emplace(corner, index);
            return index;
        };

        const std::size_t partCount = mesh->material_parts.count;
        for (std::size_t partIndex = 0; partIndex < partCount; ++partIndex) {
            const ufbx_mesh_part& part = mesh->material_parts.data[partIndex];
            if (part.face_indices.count == 0) continue;

            std::optional<std::uint32_t> materialIndex;
            if (mesh->face_material.count == mesh->num_faces && part.face_indices.count > 0) {
                const std::uint32_t candidate =
                    mesh->face_material.data[part.face_indices.data[0]];
                if (candidate < materials.count) materialIndex = candidate;
            }
            const std::uint32_t slot = MaterialSlotFor(
                materialIndex ? materials.data[*materialIndex] : nullptr);

            SubMesh subMesh;
            subMesh.firstIndex = static_cast<std::uint32_t>(m_model.indices.size());
            subMesh.materialSlot = slot;

            for (std::size_t faceOffset = 0; faceOffset < part.face_indices.count; ++faceOffset) {
                const ufbx_face face =
                    mesh->faces.data[part.face_indices.data[faceOffset]];
                if (face.num_indices < 3) continue;
                const std::uint32_t triangles =
                    ufbx_triangulate_face(triangulated.data(), triangulated.size(), mesh, face);
                for (std::uint32_t tri = 0; tri < triangles; ++tri) {
                    m_triangleCount += 1;
                    if (m_triangleCount > kMaximumTriangles) {
                        SetError(error, "FBX file exceeds the 10 million triangle import limit.");
                        return false;
                    }
                    const std::array<std::uint32_t, 3> corners{
                        triangulated[tri * 3], triangulated[tri * 3 + 1],
                        triangulated[tri * 3 + 2]};
                    const std::array<std::size_t, 3> order =
                        flipWinding ? std::array<std::size_t, 3>{0, 2, 1}
                                    : std::array<std::size_t, 3>{0, 1, 2};
                    bool valid = true;
                    std::array<std::uint32_t, 3> emitted{};
                    for (std::size_t cornerIndex = 0; cornerIndex < 3; ++cornerIndex) {
                        const std::uint32_t corner = corners[order[cornerIndex]];
                        if (corner >= mesh->vertex_position.indices.count) {
                            valid = false;
                            break;
                        }
                        emitted[cornerIndex] = emitCorner(corner, valid);
                        if (!valid) break;
                    }
                    if (!valid) continue;
                    m_model.indices.push_back(emitted[0]);
                    m_model.indices.push_back(emitted[1]);
                    m_model.indices.push_back(emitted[2]);
                }
            }
            subMesh.indexCount =
                static_cast<std::uint32_t>(m_model.indices.size()) - subMesh.firstIndex;
            if (subMesh.indexCount > 0) m_model.subMeshes.push_back(subMesh);
        }
        return true;
    }

    std::filesystem::path m_sourceDirectory;
    ModelData m_model;
    std::unordered_map<const ufbx_material*, std::uint32_t> m_materialSlots;
    std::unordered_map<const ufbx_texture*, std::string> m_texturePaths;
    std::uint32_t m_defaultSlot = 0;
    bool m_hasDefaultSlot = false;
    std::uint64_t m_triangleCount = 0;
    std::uint64_t m_nodesVisited = 0;
    std::uint64_t m_meshInstances = 0;
    std::uint64_t m_facesSeen = 0;
    std::uint64_t m_partsSeen = 0;
};

} // namespace

std::uint64_t ComputeModelContentHash(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return 0;
    std::uint64_t hash = 14695981039346656037ULL;
    constexpr std::uint64_t prime = 1099511628211ULL;
    std::array<char, 64 * 1024> buffer{};
    while (stream) {
        stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = stream.gcount();
        for (std::streamsize index = 0; index < count; ++index) {
            hash ^= static_cast<std::uint8_t>(buffer[static_cast<std::size_t>(index)]);
            hash *= prime;
        }
    }
    return stream.eof() ? hash : 0;
}

bool ImportFbx(const std::filesystem::path& path, ModelData& model, std::string* error)
{
    std::error_code sizeError;
    const std::uintmax_t fileSize = std::filesystem::file_size(path, sizeError);
    if (sizeError) {
        SetError(error, "Could not read FBX file size: " + sizeError.message());
        return false;
    }
    if (fileSize == 0) {
        SetError(error, "FBX file is empty.");
        return false;
    }
    if (fileSize > kMaximumFbxBytes) {
        SetError(error, "FBX file exceeds the 512 MiB import limit.");
        return false;
    }
    FbxImporter importer(std::filesystem::absolute(path).parent_path());
    return importer.Import(path, model, error);
}

} // namespace eg
