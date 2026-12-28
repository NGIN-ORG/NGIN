#include "Lighting.hlsli"
Texture2D<float4> material : register(t0);
Texture2D<float4> direction : register(t1);
Texture2D<float> depth : register(t2);

float4 main(float4 at : SV_Position) : SV_Target0
{
    int3 texel = int3(at.xy, 0);
    float z = depth.Load(texel);
    if (z == 0) return 0;
    SurfaceData s;
    s.base = material.Load(texel);
    s.direction = direction.Load(texel);
    return Illuminate(at.xy, z, s);
}
