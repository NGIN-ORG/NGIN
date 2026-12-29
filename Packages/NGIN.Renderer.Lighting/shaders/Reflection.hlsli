#ifndef NGIN_REFLECTION
#define NGIN_REFLECTION

// Weight a dielectric interface by its normal and grazing reflectance.
float NgFresnel(float nDotV, float normal, float grazing)
{
    return normal + (grazing - normal) * pow(1 - saturate(nDotV), 5);
}

// Reflected planes are premultiplied. Missing samples reveal the
// environment. A transparent pane may fade coverage at the view boundary.
float3 NgPlanar(float3 environment, float4 reflected)
{
    return environment * (1 - reflected.a) + reflected.rgb;
}

float2 NgOctWrap(float2 xy)
{
    return (1 - abs(xy.yx)) * float2(xy.x >= 0 ? 1 : -1, xy.y >= 0 ? 1 : -1);
}

// Box projection of a reflected ray into a stack of octahedral captures.
// Each of the three roughness lobes contains tileCount consecutive squares.
float3 NgEnvironment(Texture2D<float4> captures, SamplerState linearClamp, float3 p, float3 r,
                     float rough, float3 boxLo, float3 boxHi, float3 center, uint tile, uint tileCount)
{
    float3 t = (lerp(boxLo, boxHi, step(0, r)) - p) /
        (r + float3(abs(r.x)<1e-5, abs(r.y)<1e-5, abs(r.z)<1e-5)*.00001);
    float3 ray = p + r * max(0, min(t.x, min(t.y, t.z))) - center;
    ray /= max(1e-5, dot(abs(ray), 1));
    float2 uv = (ray.z < 0 ? NgOctWrap(ray.xy) : ray.xy)*.5 + .5;
    float level = clamp(rough*3.4 - .09, 0, 2);
    uint size, height;
    captures.GetDimensions(size, height);
    float inset = .5 / size;
    float2 coord = clamp(uv, inset, 1 - inset);
    coord.y = (coord.y + tile + tileCount * min(1, floor(level))) / (3 * tileCount);
    return lerp(captures.SampleLevel(linearClamp, coord, 0).rgb,
                captures.SampleLevel(linearClamp, coord + float2(0, 1./3.), 0).rgb,
                level - min(1, floor(level)));
}
#endif
