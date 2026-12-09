cbuffer SceneConstants : register(b0) {
    float4x4 WorldViewProjection;
    float4x4 World;
    float4x4 NormalMatrix;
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
    const float light = saturate(dot(normalize(input.Normal), lightDirection)) * 0.65 + 0.35;
    return float4(float3(0.28, 0.62, 0.92) * light, 1.0);
}
