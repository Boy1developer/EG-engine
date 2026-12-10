cbuffer PerObject : register(b0) {
    float4x4 WorldViewProjection;
    float4x4 World;
    float4x4 NormalMatrix;
};

cbuffer PerMaterial : register(b1) {
    float4 BaseColorMetallic;
    float4 EmissiveRoughness;
    float4 SurfaceOptions; // x: normal scale, y: occlusion strength
};

cbuffer PerFrame : register(b2) {
    float4 CameraPosition;
    float4 SunDirection;
    float4 SunColorIntensity;
    float4 AmbientSky;
    float4 AmbientGround;
    float4 Exposure;
};

Texture2D AlbedoTexture : register(t0);
Texture2D NormalTexture : register(t1);
Texture2D OrmTexture : register(t2); // R: AO, G: roughness, B: metallic
Texture2D EmissiveTexture : register(t3);
SamplerState MaterialSampler : register(s0);

struct VSInput {
    float3 Position : ATTRIB0;
    float3 Normal : ATTRIB1;
    float2 UV : ATTRIB2;
};

struct VSOutput {
    float4 Position : SV_POSITION;
    float3 WorldPosition : POSITION;
    float3 Normal : NORMAL;
    float2 UV : TEXCOORD0;
};

VSOutput VSMain(VSInput input) {
    VSOutput output;
    float4 worldPosition = mul(float4(input.Position, 1.0), World);
    output.Position = mul(float4(input.Position, 1.0), WorldViewProjection);
    output.WorldPosition = worldPosition.xyz;
    output.Normal = normalize(mul(input.Normal, (float3x3)NormalMatrix));
    output.UV = input.UV;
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

float3 ApplyNormalMap(float3 geometricNormal, float3 worldPosition, float2 uv) {
    float3 mapNormal = NormalTexture.Sample(MaterialSampler, uv).xyz * 2.0 - 1.0;
    mapNormal.xy *= SurfaceOptions.x;
    float3 positionDx = ddx(worldPosition);
    float3 positionDy = ddy(worldPosition);
    float2 uvDx = ddx(uv);
    float2 uvDy = ddy(uv);
    float3 tangent = normalize(positionDx * uvDy.y - positionDy * uvDx.y);
    float3 bitangent = normalize(-positionDx * uvDy.x + positionDy * uvDx.x);
    return normalize(tangent * mapNormal.x + bitangent * mapNormal.y + geometricNormal * mapNormal.z);
}

float4 PSMain(VSOutput input) : SV_TARGET {
    float4 albedoSample = AlbedoTexture.Sample(MaterialSampler, input.UV);
    float3 albedo = albedoSample.rgb * BaseColorMetallic.rgb;
    float3 orm = OrmTexture.Sample(MaterialSampler, input.UV).rgb;
    float roughness = clamp(EmissiveRoughness.w * orm.g, 0.045, 1.0);
    float metallic = saturate(BaseColorMetallic.w * orm.b);
    float occlusion = lerp(1.0, orm.r, saturate(SurfaceOptions.y));

    float3 n = ApplyNormalMap(normalize(input.Normal), input.WorldPosition, input.UV);
    float3 v = normalize(CameraPosition.xyz - input.WorldPosition);
    float3 l = normalize(SunDirection.xyz);
    float3 h = normalize(v + l);
    float nDotV = max(dot(n, v), 1.0e-4);
    float nDotL = max(dot(n, l), 0.0);
    float nDotH = max(dot(n, h), 0.0);
    float3 f0 = lerp(0.04.xxx, albedo, metallic);
    float3 fresnel = FresnelSchlick(max(dot(h, v), 0.0), f0);
    float distribution = DistributionGGX(nDotH, roughness);
    float geometry = GeometrySmith(nDotV, nDotL, roughness);
    float3 specular = distribution * geometry * fresnel /
        max(4.0 * nDotV * nDotL, 1.0e-4);
    float3 diffuseWeight = (1.0 - fresnel) * (1.0 - metallic);
    float3 radiance = SunColorIntensity.rgb * SunColorIntensity.a;
    float3 directLight = (diffuseWeight * albedo / PI + specular) * radiance * nDotL;

    float hemisphere = saturate(n.y * 0.5 + 0.5);
    float3 ambient = lerp(AmbientGround.rgb, AmbientSky.rgb, hemisphere);
    float3 diffuseAmbient = ambient * albedo * diffuseWeight * occlusion;
    float3 ambientFresnel = FresnelSchlick(nDotV, f0);
    float specularAmbientStrength = max(0.18, 1.0 - roughness * 0.78);
    float3 specularAmbient = ambient * ambientFresnel * specularAmbientStrength *
        lerp(1.0, occlusion, 0.5);
    float3 emissive = EmissiveRoughness.rgb *
        EmissiveTexture.Sample(MaterialSampler, input.UV).rgb;
    float3 color = (directLight + diffuseAmbient + specularAmbient + emissive) * Exposure.x;
    return float4(LinearToSrgb(ToneMapACES(color)), 1.0);
}
