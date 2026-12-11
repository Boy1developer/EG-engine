#pragma once

// Light data and the pure math helpers shared by the scene model, the
// renderer and the editor. Depends only on Vec3.hpp (Scene is forward
// declared) so Scene.hpp can include it at the top without a cycle.

#include <eg/engine/Vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace eg {

class Scene;

enum class ShadowQuality : std::uint8_t { Low = 0, Medium = 1, High = 2 };

// Shadow map edge length in pixels for each quality level.
inline std::uint32_t ShadowMapSize(const ShadowQuality quality)
{
    switch (quality) {
    case ShadowQuality::Low: return 512;
    case ShadowQuality::High: return 2048;
    case ShadowQuality::Medium: return 1024;
    }
    return 1024;
}

// Stable lowercase names shared with the scene file format.
inline const char* ShadowQualityName(const ShadowQuality quality)
{
    switch (quality) {
    case ShadowQuality::Low: return "low";
    case ShadowQuality::High: return "high";
    case ShadowQuality::Medium: return "medium";
    }
    return "medium";
}

inline bool ShadowQualityFromName(const std::string_view name, ShadowQuality& result)
{
    if (name == "low") {
        result = ShadowQuality::Low;
        return true;
    }
    if (name == "high") {
        result = ShadowQuality::High;
        return true;
    }
    if (name == "medium") {
        result = ShadowQuality::Medium;
        return true;
    }
    return false;
}

// Hemisphere (sky/ground gradient) light. No transform: orientation is the
// up direction used for the sky blend. Any number may exist in a scene.
struct HemisphereLight {
    std::uint64_t id = 0;
    std::string name;
    bool enabled = true;
    Vec3 skyColor{0.30F, 0.36F, 0.48F};
    Vec3 groundColor{0.10F, 0.09F, 0.08F};
    float intensity = 1.0F;
    Vec3 up{0.0F, 1.0F, 0.0F};
    bool operator==(const HemisphereLight&) const = default;
};

// Directional (parallel) light settings. The transform lives on the owning
// SceneObject (ObjectType::DirectionalLight); its rotated +Z axis is the
// direction the light travels. Several directional lights may exist, each
// with its own settings and shadow map.
struct DirectionalLight {
    bool enabled = true;
    Vec3 color{1.0F, 1.0F, 1.0F};
    float intensity = 1.0F;
    bool shadowsEnabled = true;
    ShadowQuality shadowQuality = ShadowQuality::Medium;
    float shadowStrength = 1.0F;
    float shadowBias = 0.002F;
    // Editor only: draw the shadow-volume aim box in the viewport.
    bool showShadowVolume = true;
    bool operator==(const DirectionalLight&) const = default;
};

// Renderer slot limit: at most this many directional lights (in scene
// order) are shaded and can cast shadows. Extra lights stay in the scene
// data but contribute nothing until earlier ones are removed.
inline constexpr std::size_t kMaxDirectionalLights = 8;

Vec3 NormalizeOr(const Vec3& value, const Vec3& fallback);

// Direction the light travels for an object's Euler rotation (degrees),
// following the project convention: roll/pitch/yaw applied X first, then Y,
// then Z (row-vector order matching the editor world matrix), with the
// object's +Z axis as the forward direction.
Vec3 DirectionFromEulerDegrees(const Vec3& rotationDegrees);

// Euler rotation (degrees, roll = 0 solution) whose travel direction is the
// given direction. Zero-length input yields the zero rotation.
Vec3 EulerDegreesFromDirection(const Vec3& direction);

// CPU-side combined hemisphere term. Each light contributes
// I * (ground + (sky - ground) * (0.5 + 0.5 * dot(n, up))), which collapses
// to ambient(n) = termA + columnX * n.x + columnY * n.y + columnZ * n.z, so
// the pixel shader cost is independent of the light count.
struct HemisphereAmbient {
    Vec3 termA{};
    Vec3 columnX{};
    Vec3 columnY{};
    Vec3 columnZ{};
    bool operator==(const HemisphereAmbient&) const = default;
};

HemisphereAmbient CombineHemisphereLights(const std::vector<HemisphereLight>& lights);

// Orthographic shadow camera fitted to a world-space bounds box.
struct ShadowCameraFit {
    Vec3 center{};
    Vec3 right{1.0F, 0.0F, 0.0F};
    Vec3 up{0.0F, 1.0F, 0.0F};
    Vec3 travelDirection{0.0F, -1.0F, 0.0F};
    float halfWidth = 0.5F;
    float halfHeight = 0.5F;
    float nearZ = 0.1F;
    float farZ = 1.0F;
    // Distance from center back toward the light where the shadow camera
    // sits (eye = center - travelDirection * eyeDistance).
    float eyeDistance = 1.0F;
};

// Fits an ortho box covering boundsMin..boundsMax for a light travelling
// along lightTravelDirection. Extents have a minimum size, and the center
// is snapped to shadow-map texels (in light space) so tiny scene changes
// do not shimmer the shadow edges.
ShadowCameraFit FitShadowCamera(const Vec3& boundsMin, const Vec3& boundsMax,
                                const Vec3& lightTravelDirection,
                                std::uint32_t shadowMapSize);

// Everything a cached shadow map depends on, copied out of the scene so the
// renderer can tell whether a light's map is still valid. Camera state is
// deliberately absent: moving the camera never invalidates a shadow map.
// Sampling-only settings (color, intensity, strength, bias) are excluded
// because they do not change the rendered depth.
struct ShadowCasterKey {
    std::uint64_t id = 0;
    Vec3 position{};
    Vec3 rotation{};
    Vec3 scale{1.0F, 1.0F, 1.0F};
    bool castShadow = true;
    bool operator==(const ShadowCasterKey&) const = default;
};

struct DirectionalShadowKey {
    std::uint64_t lightObjectId = 0;
    Vec3 position{};
    Vec3 rotation{};
    ShadowQuality quality = ShadowQuality::Medium;
    std::vector<ShadowCasterKey> casters;
    bool operator==(const DirectionalShadowKey&) const = default;
};

// One key per shadow-casting directional light (enabled, shadows on), in
// scene order. Comparing key sets tells the renderer which cached shadow
// maps must be re-rendered.
std::vector<DirectionalShadowKey> BuildDirectionalShadowKeys(const Scene& scene);

} // namespace eg
