#include "Screen.hlsli"
Texture2D<float4> leftView : register(t0);
Texture2D<float4> rightView : register(t1);

float4 main(Screen i, nointerpolation float4 viewport : TEXCOORD1) : SV_Target0
{
    float2 screen = viewport.z > 0 ? (i.position.xy - viewport.xy) / viewport.zw : i.uv;
    float aspect = abs(ddy(screen.y) / ddx(screen.x)) / (16. / 9.);
    float2 uv = (screen - .5) * max(1, float2(aspect,1/aspect)) + .5;
    if (any(uv < 0) || any(uv >= 1)) return float4(.04,.04,.12,1);
    int2 p = int2(frac(uv * float2(2,1)) * float2(512,576));
    float3 rgb = uv.x < .5 ? leftView.Load(int3(p,0)).rgb : rightView.Load(int3(p,0)).rgb;
    if (abs(uv.x - .5) * 1024 < 1) rgb = float3(.67,.85,.82);
    return float4(rgb,1);
}
