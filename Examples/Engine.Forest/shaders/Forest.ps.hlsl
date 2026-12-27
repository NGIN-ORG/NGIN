#include "Surface.hlsli"
Texture2D<float> shadowMap : register(t2);

float Visibility(float3 light, float bias, float size)
{
    if (any(abs(light.xy) >= .995)) return 1;
    float2 p = (light.xy * float2(.5, -.5) + .5) * size - .5;
    int2 at = int2(round(p));
    float2 f = p - at;
    float v = 0;
    [unroll] for (int y = -1; y <= 1; ++y)
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            float2 weight = saturate(1.5 - abs(float2(x,y) - f));
            float z = shadowMap.Load(int3(clamp(at + int2(x,y),0,int(size)-1),0));
            v += weight.x * weight.y * (z >= light.z - bias ? 1 : 0);
        }
    return v * .25;
}

// Four lattice corners in one vector. The coarser layer breaks up patches,
// the finer one adds flecks of grit, lichen or torn bark on static geometry.
float Grain(float2 uv)
{
    // Bit-cast the signed coordinates. A float-to-uint conversion would
    // collapse negative cells to zero on some SPIR-V targets.
    uint2 cell = asuint(int2(floor(uv)));
    uint4 corners = cell.x + uint4(0,1,0,1) + (cell.y + uint4(0,0,1,1)) * 21701u;
    corners = (corners ^ (corners >> 16)) * 0x7feb352du;
    corners = (corners ^ (corners >> 15)) * 0x846ca68bu;
    float4 values = (corners >> 16) / 65536.0;
    float2 t = frac(uv);
    t = t * t * (3 - 2 * t);
    float2 row = lerp(values.xz, values.yw, t.x);
    return lerp(row.x, row.y, t.y);
}

float3 Albedo(float3 base, float3 p, float2 canopy, float3 n, uint material, float distance)
{
    if (distance > 25 || material == 3 || material == 5 || material == 7 || material == 11 || material == 12)
        return base;
    float2 uv = material == 2 ? canopy * 8 : (p.xz + p.y * float2(.61,-.87)) * 5;
    if (material == 1)
    {
        bool birch = base.g > .48;
        uv = float2(p.x + p.z * .83, p.y + p.x * .09) * (birch ? float2(6,31) : float2(19,2));
    }
    if (material == 9) uv = float2(p.x - p.z * .16, p.z + p.x * .16 + p.y) * float2(2.5, 28);
    if (material == 15) uv = float2(p.x + p.z * .76, p.y - p.x * .13) * float2(8, 12);
    float large = Grain(uv);
    float fine = Grain(uv * 6.7);
    float close = saturate(1 - distance * .065);
    float grain = large + (fine - .5) * close;
    float3 c = base * (.68 + .64 * grain);
    if ((material == 4 || material == 15) && base.b > base.r * .4)
    {
        // A damp green edge on sky-facing ledges, with broken lichen below.
        float moss = smoothstep(.91, 1.11, .75 * n.y + grain + (material == 15 ? .17 : 0));
        c = lerp(c, float3(.21,.32,.045) * (.44 + grain), moss);
    }
    if (material == 1 || material == 9)
        c *= .59 + .57 * smoothstep(.16, .43, grain);
    if (material == 2)
        c *= .84 + .39 * smoothstep(.31, .68, grain);
    return lerp(base, c, saturate(2 - distance * .1));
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
    bool leaf = i.material == 2 || i.material == 3 || i.material == 5 || i.material == 13 || i.material == 14;
    float diffuse = dot(n, sun);
    float facing = leaf ? .48 + .52 * abs(diffuse) : saturate(diffuse);
    uint w, h;
    shadowMap.GetDimensions(w,h);
    float bias = (.45 + 1.5 * (1 - abs(diffuse))) * (68.0 / (110 * w));
    float visible = i.sunShadow.w > 0 ? Visibility(i.light, bias, w) : 1;
    float3 sky = lerp(float3(.17,.21,.46), float3(.27,.44,.61), day);
    float3 ambient = lerp(float3(.06,.064,.043), sky, saturate(.5 + .5*n.y));
    if (leaf) ambient = lerp(ambient, sky, .46);
    float glow = pow(saturate(dot(-v,sun)), 6);
    float3 sunlight = lerp(float3(2.04,.52,.15), float3(3.35,2.17,.92), day);
    float3 albedo = Albedo(i.tint, i.world, i.canopy, n, i.material, distance);
    float3 c = albedo * (ambient + sunlight * visible * facing);
    if (leaf) c += albedo * sunlight * (.15 + glow * 1.25) * visible;
    [unroll] for (int lamp = 0; lamp < 3; ++lamp)
    {
        float3 offset = i.lamps[lamp].xyz - i.world;
        float square = dot(offset, offset);
        float weight = saturate(1 - square * .19);
        float cosine = saturate(dot(n, offset) * rsqrt(.001 + square));
        c += albedo * float3(1,.37,.075) * (i.lamps[lamp].w * weight * weight * cosine / (.13 + square));
    }
    if (i.material == 11) c = i.tint * float3(7,5,3);
    if (i.material == 12)
    {
        float2 uv = i.world.xz * float2(3.1, 15) + float2(-1.3, .46) * i.seconds;
        float ripple = Grain(uv) + Grain(uv.yx * 1.87 + i.seconds * .8) * .44;
        float3 waterNormal = normalize(float3((Grain(uv * .7) - .5) * .26, 1, (ripple - .72) * .51));
        float fresnel = .035 + .965 * pow(1 - saturate(dot(waterNormal,v)), 5);
        float glint = pow(saturate(dot(reflect(-v, waterNormal), sun)), 125);
        c = lerp(float3(.012,.13,.115) * (.44 + visible), sky * 1.5, fresnel);
        c += sunlight * visible * glint * 4 + float3(.17,.48,.41) * smoothstep(1.09,1.31,ripple);
    }
    // Keep the pickup readable in deep shade, particularly at dusk. The
    // soft falloff is zero at 2.5 m, and the emitter goes out on collection.
    float3 amber = i.amber.xyz - i.world;
    float radius2 = dot(amber, amber);
    float att = saturate(1 - radius2 * .16);
    float local = dot(n, amber) * rsqrt(max(.001, radius2));
    float lit = leaf ? .39 + .61 * abs(local) : saturate(local);
    c += albedo * float3(1,.38,.04) * (lit * i.amber.w * att * att / (.37 + radius2));
    // Sample along the light-space view ray. Occluding branches interrupt the shafts.
    float scatter = 0;
    if (i.sunShadow.w > 0 && distance > 1)
    {
        float3 delta = float3(dot(v,i.lightRight), dot(v,i.lightUp), -dot(v,sun)/110);
        float jitter = frac(52.982 * frac(dot(i.position.xy, float2(.06711, .005837))));
        const int steps = 12;
        [unroll] for (int k = 0; k < steps; ++k)
        {
            float3 samplePoint = i.light + delta * ((k + jitter) * distance / steps);
            int2 at = int2((samplePoint.xy * float2(.5,-.5)+.5)*w);
            scatter += shadowMap.Load(int3(clamp(at,0,int(w)-1),0)) >= samplePoint.z ? 1.0 / steps : 0;
        }
    }
    float fog = 1 - exp(-.00066*distance*distance);
    float3 mist = lerp(float3(.20,.15,.37),float3(.22,.51,.63),day);
    c = lerp(c, mist, fog);
    // Preserve the shaft contribution separately for filtering at display
    // time. Opaque sprites write alpha one, naturally occluding the shafts.
    float shaft = lerp(.5, 1, day) * (.009 + glow * .43) * scatter * (1 - exp(-.145*distance));
    return float4(c, 1 - shaft);
}
