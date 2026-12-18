// EG_SCENE_SHADER_STAMP_V4 (the editor refuses stale copies of this file)
// EG Engine scene shader: Cook-Torrance PBR (GGX) with extended material
// features (detail maps, clear coat, anisotropy, sheen, transmission,
// parallax, triplanar, specular workflow, surface modes). Feature use is
// gated by PerMaterial uniform flags so disabled features cost ~nothing.
// The environment lighting is a gradient approximation: the CPU combines
// every hemisphere light into one ambient term (A + columns * direction),
// uploaded per frame, so its cost does not grow with the light count (the
// engine has no skybox / PMREM textures yet); reflection-based specular
// ambient uses the same term blurred toward its average by roughness.
// Directional lights arrive as a fixed-size array (up to 8 slots).

cbuffer PerObject : register(b0) {
    float4x4 WorldViewProjection;
    float4x4 World;
    float4x4 NormalMatrix;
    float4 ObjectFlags; // x: receiveShadow (1/0), read by the pixel shader
};

cbuffer PerMaterial : register(b1) {
    float4 BaseColorMetallic; // rgb: base color, w: metallic
    float4 EmissiveRoughness; // rgb: emissive color, w: roughness
    float4 SurfaceOptions;    // x: normal scale, y: occlusion strength, z: opacity, w: alpha cutoff
    float4 UvMain;            // xy: tiling, zw: offset
    float4 UvEmissive;        // xy: tiling, zw: offset
    float4 UvDetail;          // xy: tiling, zw: offset
    float4 SurfaceModes;      // x: surface type, y: workflow, z: smoothness source, w: invert smoothness
    float4 SpecularOptions;   // x: IOR, y: specular highlights, z: environment reflections, w: height scale
    float4 OrmChannels;       // x: AO channel, y: roughness channel, z: metallic channel, w: triplanar
    float4 FeatureFlags;      // x: use height, y: use detail, z: clear coat mask present, w: triplanar sharpness
    float4 ClearCoatParams;   // x: amount, y: smoothness, z: anisotropy strength, w: anisotropy rotation (degrees)
    float4 SheenParams;       // rgb: sheen color, w: sheen roughness
    float4 SpecularParams;    // rgb: specular F0 color, w: transmission
    float4 MiscParams;        // x: detail normal scale, y: thickness, z: emission intensity, w: emission enabled
};

cbuffer PerFrame : register(b2) {
    float4 CameraPosition;
    float4 AmbientTermA;      // combined hemisphere ambient offset term
    float4 AmbientColumnX;    // ambient = A + colX*n.x + colY*n.y + colZ*n.z
    float4 AmbientColumnY;
    float4 AmbientColumnZ;
    float4 DirectionalDirection[8]; // xyz: toward the light, w: intensity (0 = off)
    float4 DirectionalColor[8];     // rgb: light color, w: shadow strength
    float4 DirectionalShadow[8];    // x: depth bias, y/z: world texel size, w: shadow map size (px, 0 = no live map)
    float4 LightCounts;             // x: directional slots in use
    float4 Exposure;
    float4x4 LightViewProjection[8];
};

Texture2D AlbedoTexture : register(t0);
Texture2D NormalTexture : register(t1);
Texture2D OrmTexture : register(t2); // channels selected per-material (default R: AO, G: roughness, B: metallic)
Texture2D EmissiveTexture : register(t3);
Texture2D HeightTexture : register(t4);
Texture2D SpecularTexture : register(t5);
Texture2D DetailMaskTexture : register(t6);
Texture2D DetailAlbedoTexture : register(t7);
Texture2D DetailNormalTexture : register(t8);
Texture2D ClearCoatMaskTexture : register(t9);
Texture2D ClearCoatRoughnessTexture : register(t10);
Texture2D<float> ShadowMap0 : register(t11);
Texture2D<float> ShadowMap1 : register(t12);
Texture2D<float> ShadowMap2 : register(t13);
Texture2D<float> ShadowMap3 : register(t14);
Texture2D<float> ShadowMap4 : register(t15);
Texture2D<float> ShadowMap5 : register(t16);
Texture2D<float> ShadowMap6 : register(t17);
Texture2D<float> ShadowMap7 : register(t18);
SamplerState MaterialSampler : register(s0);
SamplerComparisonState ShadowSampler : register(s1);

struct VSInput {
    float3 Position : ATTRIB0;
    float3 Normal : ATTRIB1;
    float2 UV : ATTRIB2;
    float3 Tangent : ATTRIB3;
    float3 Bitangent : ATTRIB4;
};

struct VSOutput {
    float4 Position : SV_POSITION;
    float3 WorldPosition : POSITION;
    float3 Normal : NORMAL;
    float3 Tangent : TANGENT;
    float3 Bitangent : BITANGENT;
    float2 UV : TEXCOORD0;
    float ReceiveShadow : TEXCOORD1;
};

struct PSInput {
    float4 Position : SV_POSITION;
    float3 WorldPosition : POSITION;
    float3 Normal : NORMAL;
    float3 Tangent : TANGENT;
    float3 Bitangent : BITANGENT;
    float2 UV : TEXCOORD0;
    float ReceiveShadow : TEXCOORD1;
    bool FrontFace : SV_IsFrontFace;
};

VSOutput VSMain(VSInput input) {
    VSOutput output;
    float4 worldPosition = mul(float4(input.Position, 1.0), World);
    output.Position = mul(float4(input.Position, 1.0), WorldViewProjection);
    output.WorldPosition = worldPosition.xyz;
    output.Normal = normalize(mul(input.Normal, (float3x3)NormalMatrix));
    output.Tangent = normalize(mul(input.Tangent, (float3x3)NormalMatrix));
    output.Bitangent = normalize(mul(input.Bitangent, (float3x3)NormalMatrix));
    output.UV = input.UV;
    output.ReceiveShadow = ObjectFlags.x;
    return output;
}

static const float PI = 3.14159265359;

float3 FresnelSchlick(float cosTheta, float3 f0) {
    return f0 + (1.0 - f0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float DistributionGGX(float nDotH, float roughness) {
    float alpha = roughness * roughness;
    float alphaSquared = alpha * alpha;
    float denominator = nDotH * nDotH * (alphaSquared - 1.0) + 1.0;
    return alphaSquared / max(PI * denominator * denominator, 1.0e-6);
}

// Walter et al. anisotropic GGX: alpha stretched along the tangent axis.
// Reduces exactly to DistributionGGX when alphaT == alphaB.
float DistributionGGXAniso(float3 h, float3 t, float3 b, float3 n, float alphaT, float alphaB) {
    float3 ht = float3(dot(h, t), dot(h, b), dot(h, n));
    float denom = (ht.x * ht.x) / (alphaT * alphaT) + (ht.y * ht.y) / (alphaB * alphaB) +
        ht.z * ht.z;
    return 1.0 / max(PI * alphaT * alphaB * denom * denom, 1.0e-6);
}

float GeometrySchlickGGX(float nDotDirection, float roughness) {
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    return nDotDirection / max(nDotDirection * (1.0 - k) + k, 1.0e-6);
}

float GeometrySmith(float nDotV, float nDotL, float roughness) {
    return GeometrySchlickGGX(nDotV, roughness) * GeometrySchlickGGX(nDotL, roughness);
}

float3 ToneMapACES(float3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((color * (a * color + b)) /
                    max(color * (c * color + d) + e, 1.0e-5));
}

float3 LinearToSrgb(float3 color) {
    float3 low = color * 12.92;
    float3 high = 1.055 * pow(max(color, 0.0), 1.0 / 2.4) - 0.055;
    float3 useLow = 1.0 - step(0.0031308, color);
    return lerp(high, low, useLow);
}

// Selects one channel (0=R, 1=G, 2=B) from a sampled ORM texel.
float OrmChannel(float3 orm, float channel) {
    return channel < 0.5 ? orm.r : (channel < 1.5 ? orm.g : orm.b);
}

// Parallax occlusion mapping: marches through height layers along the
// view direction in tangent space, then refines with a binary search.
// Only called when a height map is assigned (uniform branch).
float2 ParallaxOcclusionMapping(float2 uv, float3 viewDirTangent, float scale) {
    if (scale <= 0.0) return uv;
    float3 v = normalize(viewDirTangent);
    float2 p = v.xy / max(v.z, 0.001) * scale;
    const int steps = 8;
    const float stepSize = 1.0 / steps;
    float2 deltaUv = p / steps;
    float layer = 1.0;
    float2 currentUv = uv;
    float height = HeightTexture.Sample(MaterialSampler, currentUv).r;
    [loop] for (int i = 0; i < steps; ++i) {
        layer -= stepSize;
        currentUv -= deltaUv;
        height = HeightTexture.Sample(MaterialSampler, currentUv).r;
        if (height > layer) break;
    }
    float2 previousUv = currentUv + deltaUv;
    float previousLayer = layer + stepSize;
    float previousHeight = HeightTexture.Sample(MaterialSampler, previousUv).r;
    float weight = (previousHeight - previousLayer) /
        max((previousHeight - layer) + (layer - previousLayer), 1.0e-5);
    return lerp(previousUv, currentUv, saturate(weight));
}

float3 TriplanarWeights(float3 n, float sharpness) {
    float3 w = pow(abs(n), sharpness);
    return w / max(dot(w, float3(1.0, 1.0, 1.0)), 1.0e-5);
}

float4 SampleTriplanar(Texture2D tex, float3 worldPosition, float3 weights,
                       float2 tiling, float2 offset) {
    float4 sx = tex.Sample(MaterialSampler, worldPosition.zy * tiling + offset);
    float4 sy = tex.Sample(MaterialSampler, worldPosition.xz * tiling + offset);
    float4 sz = tex.Sample(MaterialSampler, worldPosition.xy * tiling + offset);
    return sx * weights.x + sy * weights.y + sz * weights.z;
}

// Triplanar normal blend using world-axis frames per plane (approximate;
// each plane's tangent/bitangent axes are chosen so T x B = plane normal).
float3 SampleTriplanarNormal(float3 worldPosition, float3 n, float3 weights,
                             float2 tiling, float2 offset, float scale) {
    float sx = n.x < 0.0 ? -1.0 : 1.0;
    float sy = n.y < 0.0 ? -1.0 : 1.0;
    float sz = n.z < 0.0 ? -1.0 : 1.0;
    float3 nx = NormalTexture.Sample(MaterialSampler, worldPosition.zy * tiling + offset).xyz * 2.0 - 1.0;
    float3 ny = NormalTexture.Sample(MaterialSampler, worldPosition.xz * tiling + offset).xyz * 2.0 - 1.0;
    float3 nz = NormalTexture.Sample(MaterialSampler, worldPosition.xy * tiling + offset).xyz * 2.0 - 1.0;
    nx.xy *= scale;
    ny.xy *= scale;
    nz.xy *= scale;
    float3 wx = normalize(float3(0.0, 0.0, -1.0) * nx.x + float3(0.0, 1.0, 0.0) * nx.y +
                          float3(sx, 0.0, 0.0) * nx.z);
    float3 wy = normalize(float3(1.0, 0.0, 0.0) * ny.x + float3(0.0, 0.0, -1.0) * ny.y +
                          float3(0.0, sy, 0.0) * ny.z);
    float3 wz = normalize(float3(1.0, 0.0, 0.0) * nz.x + float3(0.0, 1.0, 0.0) * nz.y +
                          float3(0.0, 0.0, sz) * nz.z);
    return normalize(wx * weights.x + wy * weights.y + wz * weights.z);
}

// Stored depth at one texel of a directional light's shadow map. The
// comparison is done manually on Load values (lit when the receiver depth
// is not behind the stored occluder depth): hardware SampleCmp returned a
// constant 0 with this depth format/sampler setup on the test hardware,
// while Load reads the rendered depth back correctly.
float LoadShadowDepth(const int index, const int2 texel)
{
    switch (index) {
    case 0: return ShadowMap0.Load(int3(texel, 0));
    case 1: return ShadowMap1.Load(int3(texel, 0));
    case 2: return ShadowMap2.Load(int3(texel, 0));
    case 3: return ShadowMap3.Load(int3(texel, 0));
    case 4: return ShadowMap4.Load(int3(texel, 0));
    case 5: return ShadowMap5.Load(int3(texel, 0));
    case 6: return ShadowMap6.Load(int3(texel, 0));
    case 7: return ShadowMap7.Load(int3(texel, 0));
    }
    return 1.0;
}

// Shadow visibility (1 = lit) for one directional light: a manual 2x2 PCF
// over Load taps, matching the earlier hardware comparison-filter intent.
// Slots without a live shadow map have size 0 and count as fully lit (their
// strength is 0 as well, so they normally never reach the sample).
float SampleShadowMap(const int index, const float2 uv, const float compareZ)
{
    const float mapSize = DirectionalShadow[index].w;
    if (mapSize < 1.0)
        return 1.0;
    const int2 maxTexel = int2(mapSize - 1.0, mapSize - 1.0);
    const float2 texelCoord = uv * mapSize - 0.5;
    const int2 baseTexel = int2(floor(texelCoord));
    const float2 fracCoord = texelCoord - float2(baseTexel);
    float lit = 0.0;
    lit += (1.0 - fracCoord.x) * (1.0 - fracCoord.y) *
        ((compareZ <= LoadShadowDepth(index, clamp(baseTexel + int2(0, 0), int2(0, 0), maxTexel))) ? 1.0 : 0.0);
    lit += fracCoord.x * (1.0 - fracCoord.y) *
        ((compareZ <= LoadShadowDepth(index, clamp(baseTexel + int2(1, 0), int2(0, 0), maxTexel))) ? 1.0 : 0.0);
    lit += (1.0 - fracCoord.x) * fracCoord.y *
        ((compareZ <= LoadShadowDepth(index, clamp(baseTexel + int2(0, 1), int2(0, 0), maxTexel))) ? 1.0 : 0.0);
    lit += fracCoord.x * fracCoord.y *
        ((compareZ <= LoadShadowDepth(index, clamp(baseTexel + int2(1, 1), int2(0, 0), maxTexel))) ? 1.0 : 0.0);
    return lit;
}

// Shadow factor (1 = fully lit) for one directional light: the sampling
// position is pushed slightly along the surface normal (texel-scaled) to
// avoid self-shadowing acne, then compared with a slope-scaled bias (the
// depth error per texel grows as the surface turns away from the light, so
// a flat configured bias acnes across large slabs). Anything outside the
// light's ortho volume counts as fully lit.
float ShadowFactorForLight(const int index, const float3 worldPosition,
                           const float3 normal, const float nDotL)
{
    float strength = saturate(DirectionalColor[index].w);
    if (strength <= 0.0)
        return 1.0;
    const float texelSize = max(DirectionalShadow[index].y, DirectionalShadow[index].z);
    float3 samplePosition = worldPosition + normal * (texelSize * 2.0);
    const float slopeBias = DirectionalShadow[index].x *
        (1.0 + (1.0 - saturate(nDotL)) * 1.5);
    float4 lightSpace = mul(float4(samplePosition, 1.0), LightViewProjection[index]);
    float3 projected = lightSpace.xyz / max(lightSpace.w, 1.0e-6);
    float2 uv = float2(projected.x * 0.5 + 0.5, 0.5 - projected.y * 0.5);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 ||
        projected.z < 0.0 || projected.z > 1.0)
        return 1.0;
    float shadow = SampleShadowMap(index, uv, projected.z - slopeBias);
    return lerp(1.0, shadow, strength);
}

float4 PSMain(PSInput input) : SV_TARGET {
    const int surfaceType = int(SurfaceModes.x + 0.5);
    const int workflow = int(SurfaceModes.y + 0.5);
    const int smoothnessSource = int(SurfaceModes.z + 0.5);
    const bool triplanar = OrmChannels.w > 0.5;

    float3 geometricNormal = normalize(input.Normal) * (input.FrontFace ? 1.0 : -1.0);
    float3 tangent = normalize(input.Tangent);
    float3 bitangent = normalize(input.Bitangent) * (input.FrontFace ? 1.0 : -1.0);
    // Gram-Schmidt orthonormalization against the (possibly flipped) normal.
    tangent = normalize(tangent - geometricNormal * dot(geometricNormal, tangent));
    bitangent = normalize(bitangent - geometricNormal * dot(geometricNormal, bitangent) -
                          tangent * dot(tangent, bitangent));

    float3 viewDir = normalize(CameraPosition.xyz - input.WorldPosition);
    float2 uvMain = input.UV * UvMain.xy + UvMain.zw;
    if (FeatureFlags.x > 0.5 && !triplanar) {
        float3 viewTangent = float3(dot(viewDir, tangent), dot(viewDir, bitangent),
                                    dot(viewDir, geometricNormal));
        uvMain = ParallaxOcclusionMapping(uvMain, viewTangent, SpecularOptions.w);
    }
    float2 uvEmissive = input.UV * UvEmissive.xy + UvEmissive.zw;
    float2 uvDetail = input.UV * UvDetail.xy + UvDetail.zw;

    float3 triWeights = triplanar ? TriplanarWeights(geometricNormal, FeatureFlags.w)
                                  : float3(1.0, 0.0, 0.0);
    float4 albedoSample = triplanar
        ? SampleTriplanar(AlbedoTexture, input.WorldPosition, triWeights, UvMain.xy, UvMain.zw)
        : AlbedoTexture.Sample(MaterialSampler, uvMain);
    float3 albedoTexel = albedoSample.rgb;
    float detailMask = 1.0;
    if (FeatureFlags.y > 0.5) {
        // Secondary (detail) maps: detail albedo multiplies (x2, 0.5 = neutral),
        // masked by the detail mask.
        detailMask = DetailMaskTexture.Sample(MaterialSampler, uvDetail).r;
        float3 detailTexel = DetailAlbedoTexture.Sample(MaterialSampler, uvDetail).rgb * 2.0;
        albedoTexel = lerp(albedoTexel, albedoTexel * detailTexel, detailMask);
    }
    float3 albedo = albedoTexel * BaseColorMetallic.rgb;
    float opacity = saturate(SurfaceOptions.z) * saturate(albedoSample.a);
    if (surfaceType == 1 && opacity < SurfaceOptions.w) discard; // Cutout

    float4 ormSample = triplanar
        ? SampleTriplanar(OrmTexture, input.WorldPosition, triWeights, UvMain.xy, UvMain.zw)
        : OrmTexture.Sample(MaterialSampler, uvMain);
    float3 orm = ormSample.rgb;
    float occlusion = OrmChannels.x < -0.5
        ? 1.0
        : lerp(1.0, OrmChannel(orm, OrmChannels.x), saturate(SurfaceOptions.y));
    float metallic = OrmChannels.z < -0.5
        ? saturate(BaseColorMetallic.w)
        : saturate(BaseColorMetallic.w * OrmChannel(orm, OrmChannels.z));
    float roughnessFromMap = OrmChannels.y < -0.5
        ? EmissiveRoughness.w
        : EmissiveRoughness.w * OrmChannel(orm, OrmChannels.y);
    float smoothness = smoothnessSource == 1 ? ormSample.a
        : smoothnessSource == 2 ? albedoSample.a
                                : 1.0 - roughnessFromMap;
    if (SurfaceModes.w > 0.5) smoothness = 1.0 - smoothness;
    float roughness = clamp(1.0 - smoothness, 0.045, 1.0);

    // Base normal from the (CPU-generated) tangent frame; triplanar uses
    // world-axis frames instead. Detail normal blends in tangent space
    // approximated in world space (documented simplification).
    float3 n;
    if (triplanar) {
        n = SampleTriplanarNormal(input.WorldPosition, geometricNormal, triWeights,
                                  UvMain.xy, UvMain.zw, SurfaceOptions.x);
    } else {
        float3 mapNormal = NormalTexture.Sample(MaterialSampler, uvMain).xyz * 2.0 - 1.0;
        mapNormal.xy *= SurfaceOptions.x;
        n = normalize(tangent * mapNormal.x + bitangent * mapNormal.y +
                      geometricNormal * mapNormal.z);
    }
    if (FeatureFlags.y > 0.5 && !triplanar) {
        float3 detailNormalTexel =
            DetailNormalTexture.Sample(MaterialSampler, uvDetail).xyz * 2.0 - 1.0;
        detailNormalTexel.xy *= MiscParams.x;
        float3 detailNormal = normalize(tangent * detailNormalTexel.x +
                                        bitangent * detailNormalTexel.y +
                                        geometricNormal * detailNormalTexel.z);
        n = normalize(lerp(n, detailNormal, saturate(detailMask * 0.5)));
    }

    float3 v = viewDir;
    float nDotV = max(dot(n, v), 1.0e-4);

    // Workflow: Metallic derives dielectric F0 from IOR; Specular takes F0
    // from the specular color/map and treats the surface as dielectric.
    float3 f0;
    float metallicEff = metallic;
    if (workflow == 1) {
        f0 = SpecularParams.rgb * SpecularTexture.Sample(MaterialSampler, uvMain).rgb;
        metallicEff = 0.0;
    } else {
        float iorF0 = (SpecularOptions.x - 1.0) / (SpecularOptions.x + 1.0);
        f0 = lerp(float3(iorF0 * iorF0, iorF0 * iorF0, iorF0 * iorF0), albedo, metallicEff);
    }
    float specHighlight = SpecularOptions.y;

    // Anisotropic GGX when requested: rotate the T/B frame around N and
    // stretch the distribution along the tangent axis (light-independent).
    float anisotropy = clamp(ClearCoatParams.z, -0.95, 0.95);
    float3 anisoT = tangent;
    float3 anisoB = bitangent;
    float alphaAnisoT = 0.0;
    float alphaAnisoB = 0.0;
    if (abs(anisotropy) > 0.001) {
        float angle = radians(ClearCoatParams.w);
        float ca = cos(angle);
        float sa = sin(angle);
        anisoT = tangent * ca + bitangent * sa;
        anisoB = bitangent * ca - tangent * sa;
        float alpha = max(roughness * roughness, 1.0e-4);
        alphaAnisoT = max(alpha * (1.0 + anisotropy), 1.0e-4);
        alphaAnisoB = max(alpha * (1.0 - anisotropy), 1.0e-4);
    }

    // Clear coat coverage is light-independent: sample its mask once.
    float coatAmount = 0.0;
    float coatRoughness = 1.0;
    if (ClearCoatParams.x > 0.0) {
        float coatMask = FeatureFlags.z > 0.5
            ? ClearCoatMaskTexture.Sample(MaterialSampler, uvMain).r
            : 1.0;
        coatAmount = saturate(ClearCoatParams.x * coatMask);
        coatRoughness = clamp((1.0 - ClearCoatParams.y) *
            ClearCoatRoughnessTexture.Sample(MaterialSampler, uvMain).r, 0.03, 1.0);
    }

    float sheenStrength = max(SheenParams.r, max(SheenParams.g, SheenParams.b));

    // Direct lighting: one Cook-Torrance term per directional light slot.
    // The receive flag arrives by two paths (the PerObject cbuffer read
    // directly here, and the TEXCOORD1 varying from the vertex shader) and
    // both must agree to receive: if either path is ever dropped by the
    // pipeline, the gate fails closed (lit) instead of silently receiving.
    const bool receiveShadow = ObjectFlags.x > 0.5 && input.ReceiveShadow > 0.5;
    float3 directLight = float3(0.0, 0.0, 0.0);
    const int directionalCount = (int)LightCounts.x;
    for (int lightIndex = 0; lightIndex < 8; ++lightIndex) {
        if (lightIndex >= directionalCount)
            break;
        float intensity = DirectionalDirection[lightIndex].w;
        if (intensity <= 0.0)
            continue;
        float3 l = normalize(DirectionalDirection[lightIndex].xyz);
        float nDotL = max(dot(n, l), 0.0);
        if (nDotL <= 0.0)
            continue;
        float3 h = normalize(v + l);
        float nDotH = max(dot(n, h), 0.0);
        float vDotH = max(dot(v, h), 0.0);
        float3 fresnel = FresnelSchlick(vDotH, f0);
        float distribution;
        if (abs(anisotropy) > 0.001) {
            distribution = DistributionGGXAniso(h, anisoT, anisoB, n,
                                                 alphaAnisoT, alphaAnisoB);
        } else {
            distribution = DistributionGGX(nDotH, roughness);
        }
        float geometry = GeometrySmith(nDotV, nDotL, roughness);
        float3 specular = distribution * geometry * fresnel /
            max(4.0 * nDotV * nDotL, 1.0e-4) * specHighlight;
        float3 diffuseWeight = (1.0 - fresnel) * (1.0 - metallicEff);
        float3 radiance = DirectionalColor[lightIndex].rgb * intensity;

        // Clear coat: second GGX lobe with F0 = 0.04, masked by coat mask.
        // The base specular is attenuated by the coat fresnel (approximation).
        float3 directSpecular = specular;
        if (coatAmount > 0.0) {
            float3 coatFresnel = FresnelSchlick(vDotH, float3(0.04, 0.04, 0.04));
            float coatSpecular = DistributionGGX(nDotH, coatRoughness) *
                GeometrySmith(nDotV, nDotL, coatRoughness) *
                (coatFresnel.r + coatFresnel.g + coatFresnel.b) / 3.0 /
                max(4.0 * nDotV * nDotL, 1.0e-4);
            directSpecular *= 1.0 - coatAmount * ((coatFresnel.r + coatFresnel.g + coatFresnel.b) / 3.0);
            directSpecular += coatSpecular * coatAmount * specHighlight;
        }

        float3 lightContribution =
            (diffuseWeight * albedo / PI + directSpecular) * radiance * nDotL;

        // Sheen (cloth retroreflection approximation, Charlie-style lobe).
        if (sheenStrength > 0.0) {
            float sheenLobe = pow(saturate(1.0 - nDotH), 3.0) * (1.0 - SheenParams.w * 0.5);
            lightContribution += SheenParams.rgb * sheenLobe * radiance * nDotL * 0.5 *
                (1.0 - metallicEff);
        }

        // Thickness-based transmission approximation: sun wrap through the
        // surface attenuated by thickness behind the fragment.
        if (SpecularParams.w > 0.0) {
            float3 transmissionLight = albedo * radiance *
                pow(saturate(dot(v, -l) * 0.5 + 0.5), 2.0) *
                exp(-MiscParams.y * 0.75) * SpecularParams.w * (1.0 - metallicEff);
            lightContribution += transmissionLight * 0.5;
        }

        float shadowFactor = receiveShadow
            ? ShadowFactorForLight(lightIndex, input.WorldPosition, n, nDotL)
            : 1.0;
        directLight += lightContribution * shadowFactor;
    }

    // Environment lighting (combined hemisphere term, see file header).
    float3 ambientDiffuseWeight =
        (1.0 - FresnelSchlick(nDotV, f0)) * (1.0 - metallicEff);
    float3 ambient = AmbientTermA.rgb + AmbientColumnX.rgb * n.x +
        AmbientColumnY.rgb * n.y + AmbientColumnZ.rgb * n.z;
    float3 diffuseAmbient = ambient * albedo * ambientDiffuseWeight * occlusion;
    float3 reflectDir = reflect(-v, n);
    float3 envAtReflect = AmbientTermA.rgb + AmbientColumnX.rgb * reflectDir.x +
        AmbientColumnY.rgb * reflectDir.y + AmbientColumnZ.rgb * reflectDir.z;
    float3 envAverage = AmbientTermA.rgb;
    float3 envBlurred = lerp(envAtReflect, envAverage, roughness * 0.75);
    float3 specularAmbient = envBlurred * FresnelSchlick(nDotV, f0) *
        (1.0 - roughness * 0.6) * SpecularOptions.z * specHighlight *
        lerp(1.0, occlusion, 0.5);

    float3 emissive = MiscParams.w > 0.5
        ? EmissiveRoughness.rgb * MiscParams.z *
              EmissiveTexture.Sample(MaterialSampler, uvEmissive).rgb
        : float3(0.0, 0.0, 0.0);
    float3 color = (directLight + diffuseAmbient + specularAmbient + emissive) * Exposure.x;
    float3 tonemapped = LinearToSrgb(ToneMapACES(color));
    if (surfaceType == 3) {
        // Premultiplied transparent (blend ONE / ONE_MINUS_SRC_ALPHA).
        return float4(tonemapped * opacity, opacity);
    }
    return float4(tonemapped, surfaceType == 2 ? opacity : 1.0);
}
