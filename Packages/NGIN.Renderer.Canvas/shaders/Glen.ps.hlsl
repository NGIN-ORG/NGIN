#include "Frame.hlsli"
Texture2D<float4> art : register(t1);

float4 Plane(int2 p, float scroll, int layer)
{
    uint width, height;
    art.GetDimensions(width, height);
    return art.Load(int3(int(p.x + round(scroll)), p.y + int(height / 7) * layer, 0));
}

float4 main(Screen i) : SV_Target0
{
    int2 p = int2(i.position.xy) + int2(0, i.camera.y);
    float scroll = i.camera.x;
    float t = i.output.z;
    float3 c = Plane(p, scroll * .038, 0).rgb;
    float4 far = Plane(p, scroll * .19, 1);
    c = lerp(c, far.rgb, far.a * .89);
    float4 ridge = Plane(p, scroll * .36, 2);
    c = lerp(c, ridge.rgb, ridge.a * .91);
    c = lerp(c, float3(.46,.79,.78), smoothstep(116,225,p.y) * .67);
    float4 oak = Plane(p, scroll * .68, 3);
    c = lerp(c, oak.rgb, oak.a);
    c = lerp(c, float3(.14,.46,.49), smoothstep(143,240,p.y) * .4);

    // Low sun scatters through breaks in the tree line. Keep the angular
    // bands anchored to the sky plane as foreground layers move past.
    float2 v = p - float2(268 - round(scroll * .038), 65);
    float phase = v.x + v.y * .57 + sin(t * .5) * 2;
    float rays = .055 + .19 * smoothstep(.44,.94, sin(.091 * phase + sin(phase*.19)*.36));
    float glow = exp(-dot(v,v) * .000112);
    c += float3(1,.74,.34) * (.11 * glow + rays * saturate(1 - abs(v.x)/245) * smoothstep(-90,98,v.y));
    float4 grass = Plane(p, scroll, 4);
    return float4(lerp(c, grass.rgb, grass.a), 1);
}
