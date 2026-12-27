#include "Surface.hlsli"
Texture2D<float> shadowMap : register(t2);

float Visibility(float3 light, float bias, float size)
{
    if (any(abs(light.xy) >= .995)) return 1;
    float2 p = (light.xy * float2(.5, -.5) + .5) * size - .5;
    float2 f = frac(p);
    int2 at = int2(floor(p));
    float v = 0;
    [unroll] for (int y = -1; y <= 1; ++y)
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            float2 weight = saturate(1.5 - abs(float2(x,y) - f));
            float z = shadowMap.Load(int3(clamp(at + int2(x,y),0,int(size)-1),0));
            v += weight.x * weight.y * (z >= light.z - bias ? 1 : 0);
        }
    float2 sum = 2 - max(f - .5, 0);
    return v / (sum.x * sum.y);
}

float4 main(Surface i) : SV_Target0
{
    float3 eye = i.eyeDay.xyz;
    float day = i.eyeDay.w;
    float3 d = eye - i.world;
    float distance = length(d);
    float3 v = d / max(distance, .001);
    float3 sun = i.sunShadow.xyz;
    float3 n = dot(i.normal, v) < 0 ? -i.normal : i.normal;
    bool leaf = i.material == 2 || i.material == 3 || i.material == 5;
    float diffuse = dot(n, sun);
    float facing = leaf ? .48 + .52 * abs(diffuse) : saturate(diffuse);
    uint w, h;
    shadowMap.GetDimensions(w,h);
    float bias = (.45 + 1.5 * (1 - abs(diffuse))) * (68.0 / (110 * w));
    float visible = i.sunShadow.w > 0 ? Visibility(i.light, bias, w) : 1;
    float3 sky = lerp(float3(.21,.32,.49), float3(.34,.48,.63), day);
    float3 ambient = lerp(float3(.09,.105,.08), sky, saturate(.5 + .5*n.y));
    if (leaf) ambient = lerp(ambient, sky, .46);
    float glow = pow(saturate(dot(-v,sun)), 6);
    float3 sunlight = lerp(float3(1.65,.53,.18), float3(2.72,2.1,1.18), day);
    float3 c = i.tint * (ambient + sunlight * visible * facing);
    if (leaf) c += i.tint * sunlight * (.15 + glow * 1.25) * visible;
    // Sample along the light-space view ray. Occluding branches interrupt the shafts.
    float scatter = 0;
    if (i.sunShadow.w > 0 && distance > 1)
    {
        float3 delta = float3(dot(v,i.lightRight), dot(v,i.lightUp), -dot(v,sun)/110);
        float jitter = frac(52.982 * frac(dot(i.position.xy, float2(.06711, .005837))));
        [unroll] for (int k = 0; k < 8; ++k)
        {
            float3 samplePoint = i.light + delta * ((k + jitter) * distance * .125);
            int2 at = int2((samplePoint.xy * float2(.5,-.5)+.5)*w);
            scatter += shadowMap.Load(int3(clamp(at,0,int(w)-1),0)) >= samplePoint.z ? .125 : 0;
        }
    }
    float fog = 1 - exp(-.003*distance - .00080*distance*distance);
    float3 mist = lerp(float3(.26,.35,.47),float3(.41,.63,.69),day);
    c = lerp(c, mist, fog);
    c += sunlight * (.012 + glow * .25) * scatter * (1 - exp(-.145*distance));
    return float4(c,1);
}
