// Use the engine's vertex stage and the same two albedo bindings as its lit pass.
Texture2D<float4> albedo : register(t2);
SamplerState pointSampler : register(s3);

struct Surface
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float3 relative : TEXCOORD1;
    nointerpolation float4 material : TEXCOORD2;
};

float4 main(Surface input) : SV_Target0
{
    float3 n = normalize(cross(ddy(input.relative), ddx(input.relative)));
    clip(albedo.Sample(pointSampler, input.uv).a * input.material.a - .5);
    return float4(n * .5 + .5, 1);
}
