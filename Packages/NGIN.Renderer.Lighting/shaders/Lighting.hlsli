#ifndef NGIN_LOCAL_LIGHTING
#define NGIN_LOCAL_LIGHTING

// CPU packing and the conservative sphere / frustum tests live in LightGrid.cpp.
// The same grid serves opaque, transparent and volume samples, including empty tiles.
#ifndef NGIN_LIGHT_TABLE_REGISTER
#define NGIN_LIGHT_TABLE_REGISTER t9
#endif
#ifndef NGIN_SHADOW_ATLAS_REGISTER
#define NGIN_SHADOW_ATLAS_REGISTER t10
#endif
Texture2D<float4> ngLightTable : register(NGIN_LIGHT_TABLE_REGISTER);
Texture2D<float> ngShadowAtlas : register(NGIN_SHADOW_ATLAS_REGISTER);

float4 NgLightRow(uint i)
{
    return ngLightTable.Load(int3(i & 127, i >> 7, 0));
}

uint NgLightCluster(float3 relative, float4 forward, out bool brute)
{
    float4 right = NgLightRow(2);
    float4 up = NgLightRow(3);
    float z = dot(forward.xyz, relative);
    float2 ndc = float2(dot(right.xyz, relative) * right.w, dot(up.xyz, relative) * up.w) / max(z, 1e-6);
    brute = NgLightRow(4).x > 0 || z <= 0 || any(abs(ndc) > 1);
    uint2 tile = min(uint2(saturate(ndc * .5 + .5) * float2(16, 9)), uint2(15, 8));
    uint slice = uint(clamp(floor(2 * log2(max(z, .125))) + 5, 0, 15));
    return tile.x + 16 * (tile.y + 9 * slice);
}

uint NgCubeFace(float3 d)
{
    float3 a = abs(d);
    if (a.x >= max(a.y, a.z)) return d.x < 0 ? 1 : 0;
    if (a.y >= a.z) return d.y < 0 ? 3 : 2;
    return d.z < 0 ? 5 : 4;
}

float NgShadow(float3 fromLight, float3 geometricNormal, float3 toLight, uint face, uint mode, float radius, bool volume)
{
    if (!mode) return 1;
    // The light supplies the absolute start of its face rows. Faces follow
    // this frame's cluster masks, so small views pay for active faces only.
    if (mode == 2) face += NgCubeFace(fromLight) * 3;
    float4 r = NgLightRow(face);
    float4 u = NgLightRow(face + 1);
    float4 f = NgLightRow(face + 2);
    const float nearPlane = .003;
    float z = dot(fromLight, f.xyz);
    if (z <= nearPlane) return 1;

    // Normal bias in texels, measured with the geometric normal. A normal map
    // must never push a surface into its shadow or flip a tap to another face.
    float invScaleSq = rcp(dot(r.xyz, r.xyz));
    float texel = (2 * z / f.w) * sqrt(invScaleSq);
    float facing = dot(geometricNormal, toLight);
    float3 n = facing < 0 ? -geometricNormal : geometricNormal;
    if (!volume)
        fromLight += n * min(.018, texel * (.18 + .7 * (1 - abs(facing))));
    z = max(nearPlane, dot(fromLight, f.xyz));
    float2 pixel = float2(r.w, u.w) + (.5 + (.5 / z) * float2(dot(r.xyz, fromLight), -dot(u.xyz, fromLight))) * f.w;
    // Keep every tap in its tile, including the overscan around a cube seam.
    float border = radius > 0 ? 3.5 : 1.5;
    pixel = clamp(pixel, float2(r.w, u.w) + border, float2(r.w, u.w) + (f.w - border - .001));
    float depth = nearPlane / z;
    int2 center = int2(pixel);
    if (volume)
        return ngShadowAtlas.Load(int3(center, 0)) <= depth ? 1 : 0;

    // Perspective depth is affine on the receiver plane. Evaluate at each
    // tap even for sloping walls, without screen derivatives across edges.
    float plane = min(-.12 * z, dot(n, fromLight));
    float2 slope = float2(dot(n, r.xyz), -dot(n, u.xyz)) * (2 * nearPlane * invScaleSq / (f.w * plane));
    depth *= 1 + .00008 + min(.0015, .15 * texel) / z;
    float2 fraction = pixel - (float2(center) + .5);
    float wide = 0, blend = 0;
    // Estimate blocker separation in light space. With reverse perspective
    // depth, z_receiver / z_blocker is the ratio of the two depth values.
    // The guard band covers all seven taps, even at a cube face boundary.
    [branch] if (radius > 0)
    {
        float separation = 0, blockers = 0;
        [unroll] for (int y = -2; y <= 2; y += 2)
        [unroll] for (int x = -2; x <= 2; x += 2)
        {
            float sampleDepth = ngShadowAtlas.Load(int3(center + int2(x, y), 0));
            float receiver = max(1e-8, depth + dot(slope, float2(x, y) - fraction));
            float blocked = sampleDepth > receiver ? 1 : 0;
            separation += blocked * (sampleDepth / receiver - 1);
            blockers += blocked;
        }

        // Retain the centre PCF for thin occluders. Only pay for a wider
        // footprint near a detected blocker boundary. No frame jitter.
        float penumbra = (radius / texel) * separation / max(1, blockers);
        [branch] if (blockers > 0 && blockers < 9 && penumbra > .25)
        {
            float support = min(3.5, sqrt(2.25 + penumbra * penumbra));
            float2 total = 0;
            [unroll] for (int j = -3; j <= 3; ++j)
            [unroll] for (int i = -3; i <= 3; ++i)
            {
                float2 delta = float2(i, j) - fraction;
                float w = saturate(1 - dot(delta, delta) / (support * support));
                float b = ngShadowAtlas.Load(int3(center + int2(i, j), 0));
                total += float2(b <= depth + dot(slope, delta) ? w : 0, w);
            }
            wide = total.x / total.y;
            blend = smoothstep(.25, 1, penumbra);
            if (blend >= 1) return wide;
        }
    }

    float lit = 0;
    // Normalized quadratic B-spline. A continuous 3x3 PCF footprint follows
    // sub-texel motion without rotating noise or a history buffer.
    [unroll] for (int j = -1; j <= 1; ++j)
    [unroll] for (int i = -1; i <= 1; ++i)
    {
        float2 delta = float2(i, j) - fraction;
        float2 edge = 1.5 - abs(delta);
        float2 w = .5 * edge * edge;
        if (i == 0) w.x = .75 - delta.x * delta.x;
        if (j == 0) w.y = .75 - delta.y * delta.y;
        float blocker = ngShadowAtlas.Load(int3(center + int2(i, j), 0));
        lit += blocker <= depth + dot(slope, delta) ? w.x * w.y : 0;
    }
    return lerp(saturate(lit), wide, blend);
}

float3 NgLocalBRDF(float3 n, float3 v, float3 l, float3 base, float roughness, float metallic, float angularRadius)
{
    const float invPi = .31830988618;
    float3 h = v + l;
    h *= rsqrt(max(1e-8, dot(h, h)));
    float nl = saturate(dot(n, l));
    float nv = max(.001, saturate(dot(n, v)));
    float nh = saturate(dot(n, h));
    float a = clamp(roughness * roughness + .5 * angularRadius, .01, 1);
    float a2 = a * a;
    float denom = 1 - nh * nh * (1 - a2);
    float distribution = invPi * a2 / (denom * denom);
    float gv = nl * sqrt(nv * nv * (1 - a2) + a2);
    float gl = nv * sqrt(nl * nl * (1 - a2) + a2);
    float visibility = .5 / max(1e-6, gv + gl);
    float3 f0 = lerp(float3(.04, .04, .04), base, metallic);
    float t = 1 - saturate(dot(v, h));
    float3 fresnel = f0 + (1 - f0) * (t * t * t * t * t);
    return (1 - fresnel) * (1 - metallic) * base * invPi + fresnel * (distribution * visibility);
}

float3 NgLocalSum(float3 p, float3 n, float3 geom, float3 v, float3 base, float roughness, float metallic,
                  bool volume, bool irradiance)
{
    float4 eye = NgLightRow(0);
    float4 forward = NgLightRow(1);
    bool brute;
    uint cell = NgLightCluster(p - eye.xyz, forward, brute);
    uint groups = uint(forward.w);
    float3 sum = 0;
    [loop] for (uint group = 0; group < groups; ++group)
    {
        uint4 w = uint4(NgLightRow(2304 + cell * groups + group));
        uint2 bits = brute ? uint2(0xffffffffu, 0xffffffffu) : uint2(w.x | (w.y << 16), w.z | (w.w << 16));
        [loop] while (any(bits))
        {
            uint word = bits.x ? 0 : 1;
            uint mask = bits[word];
            uint index = group * 64 + word * 32 + firstbitlow(mask);
            bits[word] = mask & (mask - 1);
            if (index >= uint(eye.w)) break;

            uint offset = 256 + 4 * index;
            float4 pos = NgLightRow(offset);
            float3 d = pos.xyz - p;
            float distSq = dot(d, d);
            if (distSq >= pos.w * pos.w) continue;
#ifdef NGIN_LIGHT_PATH
            if (!NGIN_LIGHT_PATH(p, pos.xyz)) continue;
#endif
            float invDist = rsqrt(max(distSq, 1e-10));
            float3 l = d * invDist;
            float nl = volume ? 1 : saturate(dot(n, l));
            // A perturbed shading normal cannot admit light through the wall.
            if (nl <= 0 || (!volume && dot(geom, l) <= 0)) continue;
            float4 axis = NgLightRow(offset + 2);
            float4 options = NgLightRow(offset + 3);
            float cone = 1;
            if (axis.w > -.5)
            {
                float t = saturate((dot(axis.xyz, -l) - axis.w) / max(1e-7, options.x - axis.w));
                if (t <= 0) continue;
                cone = t * t * (3 - 2 * t);
            }
            float shadow = NgShadow(-d, geom, l, uint(options.y), uint(options.z), options.w, volume);
            if (shadow <= 0) continue;
            float4 source = NgLightRow(offset + 1);
            float rangeSq = distSq / (pos.w * pos.w);
            float fade = 1 - rangeSq * rangeSq;
            float scale = shadow * cone * nl * fade * fade / max(.0001, distSq + source.w * source.w);
            float3 light = source.xyz * scale;
            if (volume)
            {
                const float g = .22;
                float phase = rsqrt(max(1e-5, 1 + g * g - 2 * g * dot(-l, v)));
                light *= (.07957747 * (1 - g * g)) * phase * phase * phase;
            }
            else if (!irradiance)
                light *= NgLocalBRDF(n, v, l, base, roughness, metallic, source.w * invDist);
            sum += light;
        }
    }
    return min(sum, 65504);
}

// All directions are unit length. eye is a world position. eyeDir points from p to eye.
float3 LocalLighting(float3 p, float3 normal, float3 geometricNormal, float3 eye, float3 base, float roughness, float metallic)
{
    float3 v = eye - p;
    v *= rsqrt(max(dot(v, v), 1e-10));
    return NgLocalSum(p, normal, geometricNormal, v, saturate(base), saturate(roughness), saturate(metallic), false, false);
}

float3 LocalIrradiance(float3 p, float3 normal)
{
    return NgLocalSum(p, normal, normal, 0, 0, 1, 0, false, true);
}

float3 FogScattering(float3 p, float3 eyeDir)
{
    return NgLocalSum(p, 0, 0, eyeDir, 0, 1, 0, true, false);
}
#endif
