#include "Surface.hlsli"
#include "Coverage.hlsli"
Texture2D<float> shadowMap : register(t2);
Texture2D<float> contactMap : register(t3);

float Visibility(Texture2D<float> depthMap, float3 light, float bias, float size)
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
            float z = depthMap.Load(int3(clamp(at + int2(x,y),0,int(size)-1),0));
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

float3 Albedo(float3 base, float3 p, float2 canopy, float3 n, uint material, float distance, float footprint)
{
    if (distance > 25 || material == 3 || material == 5 || material == 7 || material == 11 || material == 12 || material >= 16)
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
    float close = saturate(1 - distance * .056) * saturate(1.6 - footprint * 42);
    float grain = large + (fine - .5) * close;
    float3 c = base * (.69 + .62 * grain);
    if (material == 0 || material == 6)
    {
        float pools = Grain(p.xz * 1.35 + Grain(p.xz * 2.45) * .63);
        float loam = smoothstep(.27, .7, pools + (grain - .45) * .61);
        float3 humus = material == 6 ? float3(.46,.29,.16) : float3(.16,.27,.11);
        float3 gravel = material == 6 ? float3(1.26,1.31,1.43) : float3(1.34,1.07,.72);
        c *= lerp(1, humus, loam * .68);
        c *= lerp(1, gravel, smoothstep(.64,.87,fine) * close);
    }
    if ((material == 4 || material == 15) && base.b > base.r * .4)
    {
        // A damp green edge on sky-facing ledges, with broken lichen below.
        float moss = smoothstep(.91, 1.11, .75 * n.y + grain + (material == 15 ? .17 : 0));
        float lichen = smoothstep(.63,.91, large + .37 * fine);
        float3 velvet = lerp(float3(.092,.18,.031), float3(.28,.40,.085), lichen);
        c = lerp(c, velvet * (.32 + grain), moss);
    }
    if (material == 1 || material == 9)
        c *= .59 + .57 * smoothstep(.16, .43, grain);
    if (material == 2)
        c *= .84 + .39 * smoothstep(.31, .68, grain);
    return lerp(base, c, saturate(2 - distance * .1));
}

float3 Relief(float3 n, float3 p, uint material, float footprint)
{
    bool bark = material == 1;
    bool ground = material == 0 || material == 6;
    if ((!ground && !bark && material != 9 && material != 4 && material != 15) || footprint > .084) return n;
    float3 axis = abs(n.y) < .86 ? float3(0,1,0) : float3(0,0,1);
    float3 tangent = normalize(cross(n, axis));
    float3 bitangent = cross(tangent,n);
    float2 uv = float2(dot(p,tangent), dot(p,bitangent));
    float2 grain = bark ? float2(22,2.2) : material == 9 ? float2(3.2,31) : ground ? 18 : 8;
    uv *= grain;
    float base = Grain(uv);
    float2 slope = float2(Grain(uv + float2(.33,0)), Grain(uv + float2(0,.33))) - base;
    slope *= grain / max(grain.x,grain.y);
    float filtered = saturate(1.45 - footprint * max(grain.x,grain.y));
    return normalize(n - (slope.x * tangent + slope.y * bitangent) * filtered * (bark ? 1.1 : .68));
}

// GGX reflection with height-correlated Smith visibility. Sunlight is
// expressed in diffuse-white units, so pi cancels in both lobes.
float3 Direct(float3 n, float3 v, float3 l, float3 base, float roughness, float metal)
{
    float nv = max(.001, dot(n,v)), nl = saturate(dot(n,l));
    float3 h = (l + v) * rsqrt(max(.0001,dot(l+v,l+v)));
    float nh = saturate(dot(n,h)), vh = saturate(dot(v,h));
    float a = roughness * roughness, a2 = a*a;
    float f = 1 - nh*nh*(1-a2);
    float distribution = a2 / (f*f);
    float vis = .5 / (nl * sqrt(a2 + nv*nv*(1-a2)) + nv * sqrt(a2 + nl*nl*(1-a2)));
    float3 reflectance = lerp(.035, base, metal);
    float3 fresnel = lerp(reflectance, 1, pow(1-vh,5));
    return nl * ((1-fresnel) * (1-metal) * base + fresnel * distribution * vis);
}

float3 WingScales(float3 color, float2 uv, float footprint)
{
    // Barycentric distance to the joint and to each radial vein. Dissolve
    // sub-pixel patterning before it starts to shimmer in flight.
    float edge = uv.x, gap = min(uv.y, edge - uv.y);
    float detail = 1 - smoothstep(.001, .008, footprint);
    float vein = 1 - smoothstep(.016, .054, gap);
    float band = smoothstep(.75, .88, edge);
    float spot = 1 - smoothstep(.081, .134, length(float2(uv.y - .5 * edge, (edge - .875) * 2)));
    float3 pigment = lerp(color, float3(.035,.015,.029), saturate(band + .74 * vein));
    return lerp(color * .84, lerp(pigment, float3(1,.93,.79), spot), detail);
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
    float footprint = length(fwidth(i.world));
    bool wing = i.material == 19 || i.material == 20;
    if (wing)
    {
        float3 folded = cross(ddx(i.world), ddy(i.world));
        n = folded * rsqrt(max(dot(folded,folded), 1e-22));
        if (dot(n,v) < 0) n = -n;
    }
    float veins = LeafCoverage(i.canopy, i.material);
    bool leaf = i.material == 2 || i.material == 3 || i.material == 5 || i.material == 13 || i.material == 14 || i.material == 16 || i.material == 17;
    float diffuse = dot(n, sun);
    uint w, h;
    shadowMap.GetDimensions(w,h);
    float bias = (.58 + 1.9 * (1 - abs(diffuse))) / (192 * w);
    float visible = 1;
    if (i.sunShadow.w > 0)
    {
        float edge = max(abs(i.localLight.x), abs(i.localLight.y));
        if (edge > .76) visible = Visibility(shadowMap, i.light.xyz, bias*88, w);
        if (edge < .974)
        {
            float nearVis = Visibility(contactMap, float3(i.localLight.xy, i.light.z), bias*18, w);
            visible = lerp(nearVis, visible, smoothstep(.76, .974, edge));
        }
    }
    n = Relief(n, i.world, i.material, footprint);
    float3 sky = lerp(float3(.17,.21,.46), float3(.29,.44,.61), day);
    float3 ambient = lerp(float3(.06,.064,.043), sky, saturate(.5 + .5*n.y));
    if (leaf) ambient = lerp(ambient, sky, .46);
    float glow = pow(saturate(dot(-v,sun)), 6);
    float3 sunlight = lerp(float3(2.04,.52,.15), float3(3.35,2.17,.92), day);
    float3 albedo = Albedo(i.tint.rgb, i.world, i.canopy, n, i.material, distance, footprint) * veins;
    if (wing) albedo = WingScales(albedo, i.canopy, footprint);
    float rough = i.material == 10 ? .33 : leaf ? .59 : i.material == 9 ? .57 : i.material == 6 ? .73 : .84;
    float metal = i.material == 10 ? .83 : 0;
    float3 direct = Direct(n, v, sun, albedo, rough, metal);
    if (leaf)
    {
        float rear = saturate(-diffuse);
        float through = rear * (.69 + .95 * glow) + .17 + .13 * glow;
        direct = direct * .79 + albedo * through * float3(1,.92,.57);
    }
    float rim = pow(1 - saturate(dot(n,v)), 5);
    float3 rebound = float3(i.light.w,i.localLight.zw);
    float3 localSky = sky * lerp(.29,1,i.tint.w);
    ambient *= lerp(.41,1,i.tint.w);
    ambient += rebound * (sky * .6 + sunlight * (.18 * i.tint.w));
    float3 bounced = albedo * lerp(ambient, localSky, metal*.72) + localSky * rim * (1-rough) * .16;
    float3 c = bounced + direct * sunlight * visible;
    if (wing) c += albedo * (localSky + sunlight * visible * saturate(-diffuse) * .52);
    [unroll] for (int lamp = 0; lamp < 3; ++lamp)
    {
        float3 offset = i.lamps[lamp].xyz - i.world;
        float square = dot(offset, offset);
        float weight = saturate(1 - square * .19);
        float cosine = saturate(dot(n, offset) * rsqrt(.001 + square));
        uint packedTint = uint(i.lamps[lamp].w);
        float3 tint = float3(packedTint & 255, (packedTint >> 8) & 255, packedTint >> 16) / 255.0;
        c += albedo * float3(1,.37,.075) * tint * (1.2 * weight * weight * cosine / (.13 + square));
    }
    if (i.material == 11) c = i.tint.rgb * float3(7,4.6,2.7) * (.8 + .17*sin(i.world.y*7 + i.seconds*3));
    if (i.material == 12)
    {
        float2 uv = i.world.xz * float2(3.1, 15) + float2(-1.3, .46) * i.seconds;
        float ripple = Grain(uv) + Grain(uv.yx * 1.87 + i.seconds * .8) * .44;
        float3 waterNormal = normalize(float3((Grain(uv * .7) - .5) * .26, 1, (ripple - .72) * .51));
        float fresnel = .035 + .965 * pow(1 - saturate(dot(waterNormal,v)), 5);
        float glint = pow(saturate(dot(reflect(-v, waterNormal), sun)), 125);
        c = lerp(float3(.012,.13,.115) * (.44 + visible), sky * 1.5, fresnel);
        c += sunlight * visible * glint * 4 + float3(.17,.48,.41) * smoothstep(1.09,1.31,ripple);
        // Water shades a procedural reflection in place of its base albedo.
        // Recover the authored multiplier relative to the brook's rest color.
        const float3 water = float3(63,145,142) / 255;
        c *= saturate(i.tint.rgb / (water * water));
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
        float3 delta = float3(dot(v,i.lightRight), dot(v,i.lightUp), -dot(v,sun)/192);
        float jitter = frac(52.982 * frac(dot(i.position.xy, float2(.06711, .005837))));
        const int steps = 12;
        [unroll] for (int k = 0; k < steps; ++k)
        {
            float3 samplePoint = i.light.xyz + delta * ((k + jitter) * distance / steps);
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
