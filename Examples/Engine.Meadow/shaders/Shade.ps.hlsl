Texture2D<float4> albedo : register(t3);
SamplerState tiled : register(s4);

void main(float4 position : SV_Position, float2 uv : TEXCOORD0,
          nointerpolation float2 mask : TEXCOORD1)
{
    clip(albedo.Sample(tiled,uv).a * mask.x - mask.y);
}
