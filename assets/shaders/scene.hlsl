cbuffer SceneConstants : register(b0) {
    float4x4 WorldViewProjection;
    float4x4 World;
    float4x4 NormalMatrix;
    float4 MaterialColorRoughness;
};
struct VSInput { float3 Position : ATTRIB0; float3 Normal : ATTRIB1; };
struct VSOutput { float4 Position : SV_POSITION; float3 Normal : NORMAL; };
VSOutput VSMain(VSInput input) {
    VSOutput output;
    output.Position = mul(float4(input.Position, 1.0), WorldViewProjection);
    output.Normal = normalize(mul(input.Normal, (float3x3)NormalMatrix));
    return output;
}
float4 PSMain(VSOutput input) : SV_TARGET {
    const float3 lightDirection = normalize(float3(-0.45, 0.8, -0.6));
    const float diffuse = saturate(dot(normalize(input.Normal), lightDirection));
    const float roughness = saturate(MaterialColorRoughness.a);
    const float light = 0.28 + diffuse * (0.72 - roughness * 0.2);
    return float4(MaterialColorRoughness.rgb * light, 1.0);
}
