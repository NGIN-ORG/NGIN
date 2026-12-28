#include "Surface.hlsli"
#include "Coverage.hlsli"
Texture2D<float> shadowMap : register(t2);
Texture2D<float> contactMap : register(t3);
Texture2D<float4> surfaceMap : register(t8);
Texture2D<float4> lightGrid : register(t11);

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

#include "Weather.hlsli"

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

float3 Relief(float3 n, float3 p, uint material, float footprint, inout float3 albedo, inout float rough)
{
    bool bark = material == 1;
    bool ground = material == 0 || material == 6;
    if ((!ground && !bark && material != 9 && material != 4 && material != 15) || footprint > .084) return n;
    float3 axis = abs(n.y) < .86 ? float3(0,1,0) : float3(0,0,1);
    float3 tangent = normalize(cross(n, axis));
    float3 bitangent = cross(tangent,n);
    // Bark grain follows the trunk. Project soil onto the horizontal
    // plane so the decomposing leaves span terrain triangle boundaries.
    bool birch = bark && albedo.g > .37;
    float2 mapped = float2(dot(p,tangent),dot(p,bitangent));
    float2 uv = ground ? p.xz * .46 : mapped * .72;
    if (bark) uv = birch ? mapped.yx * float2(.56,1.43) : mapped * float2(.85,.51);
    if (material == 9) uv = mapped.yx * float2(.98,.35);
    float mip = max(0, log2(max(footprint,.0001) * (ground ? 103 : 168)));
    float4 sample0 = surfaceMap.SampleLevel(leafSampler,uv,mip);
    bool timber = material == 9 || bark;
    float height = timber ? sample0.r : sample0.g;
    float weight = 1 - smoothstep(.032,.084,footprint);
    float2 offset = float2(exp2(mip)/512,0);
    float2 sx = surfaceMap.SampleLevel(leafSampler,uv+offset.xy,mip).rg;
    float2 sy = surfaceMap.SampleLevel(leafSampler,uv+offset.yx,mip).rg;
    float2 slope = timber ? float2(sx.x,sy.x) : float2(sx.y,sy.y);
    slope -= height;
    if (birch || material == 9) slope = slope.yx;
    if (ground)
    {
        float litter = sample0.a * (.19 + .81 * smoothstep(.26,.65,Grain(p.xz*.82)));
        float pigment = saturate(sample0.b / max(.035,sample0.a));
        float3 copper = lerp(float3(.092,.034,.014),float3(.88,.47,.085),pigment*pigment);
        if (material == 6) litter *= .28;
        albedo = lerp(albedo, lerp(albedo * (.24 + 1.55 * height),copper,litter),weight);
        rough = lerp(rough,.49,weight * smoothstep(.48,.82,height));
    }
    else if (timber)
    {
        float grain = smoothstep(.18,.72,height);
        albedo *= lerp(1, .41 + .92 * grain, weight * (birch ? .49 : 1));
        if (bark)
        {
            float damp = Grain(mapped * float2(2.71,1.26) + sample0.g * .86);
            float lichen = smoothstep(.79,.98,damp) * weight * (.37+.6*sample0.g);
            albedo = lerp(albedo,float3(.17,.21,.076) * (height+.42),lichen);
        }
        rough = lerp(rough,.52,grain*weight*.6);
    }
    else
    {
        albedo *= lerp(1,.21 + 1.59*height,weight);
        rough = lerp(rough,.44,weight*smoothstep(.45,.78,height));
    }
    n = normalize(n - (slope.x*tangent + slope.y*bitangent) * weight * (bark ? 2.19 : 1.17));
    // Break the bare banks into mixed cobble and sand. Use world-space
    // cells on the same meandering reaches as the terrain generator.
    if (ground && material == 0 && footprint < .051)
    {
        float bank = 1 - smoothstep(.49,1.31,abs(p.y - (2.3 + .72*sin(p.x*.019))));
        float shore = smoothstep(.66,.93,albedo.b / max(.002,albedo.g) + .13);
        float amount = bank * shore * (1-smoothstep(.017,.051,footprint));
        if (amount > .015)
        {
            float2 uv = p.xz * float2(7.7,9.8);
            float2 index = floor(uv);
            float variety = Grain(index);
            float2 xy = (frac(uv)-.5 + .31*float2(variety-.5, Grain(index+31)-.5));
            float r = .09 + .24*Grain(index+69);
            xy /= r;
            float rr = dot(xy,xy);
            float blend = amount * (1-smoothstep(.69,1.18,rr));
            float3 gravel = lerp(float3(.061,.053,.042), float3(.39,.335,.283),variety);
            float3 cap = float3(xy.x, sqrt(saturate(1-rr)), xy.y);
            n = normalize(lerp(n,cap,.69*blend));
            albedo = lerp(albedo,gravel*(.48+.52*cap.y),blend);
            rough = lerp(rough,.32,blend);
        }
    }
    return n;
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

float4 main(Surface i
#ifdef WRITE_MOTION
            , out float4 motion : SV_Target1
#endif
#ifdef WRITE_DIAGNOSTICS
            , out float4 diagnostic : SV_Target2
#endif
            ) : SV_Target0
{
#ifdef WRITE_DIAGNOSTICS
    // Two exact 16-bit words, the rasterizer's reversed Z and material.
    diagnostic = float4(i.sourceTriangle & 65535, i.sourceTriangle >> 16, i.position.z, i.material & 127);
#endif
    float3 eye = i.eyeDay.xyz;
    float day = i.eyeDay.w;
    float3 d = eye - i.world;
    const uint layer = (i.material >> 8) & 255;
    const uint debug = i.material >> 16;
    i.material &= 127;
    // Both representations overlap for a full cell. Dissolve in screen
    // space only inside that band. Keep terrain continuous under the trees.
    float horizontal = length(d.xz);
    float noise = frac(52.982 * frac(dot(i.position.xy, float2(.06711, .005837))));
    if (layer == 1 && horizontal < 70)
        clip(smoothstep(53,70,horizontal) - noise - .0001);
    if (layer == 2)
        clip(noise - smoothstep(70,84,horizontal));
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
    float veins = LeafCoverage(i.canopy.xy, i.material, layer == 1 ? .42 : .5);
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
    float3 albedo = Albedo(i.tint.rgb, i.world, i.canopy.xy, n, i.material, distance, footprint) * veins;
    float rough = i.material == 10 ? .33 : leaf ? .59 : i.material == 9 ? .57 : i.material == 6 ? .73 : .84;
    n = Relief(n, i.world, i.material, footprint, albedo, rough);
    float3 sky = lerp(float3(.17,.21,.46), float3(.29,.44,.61), day);
    float3 ambient = lerp(float3(.06,.064,.043), sky, saturate(.5 + .5*n.y));
    if (leaf) ambient = lerp(ambient, sky, .46);
    float glow = pow(saturate(dot(-v,sun)), 6);
    float3 sunlight = lerp(float3(2.04,.52,.15), float3(3.35,2.17,.92), day);
    if (wing) albedo = WingScales(albedo, i.canopy.xy, footprint);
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
    if (layer == 1 && leaf)
        c *= .73 + .59*Grain(i.world.xz*1.17 + i.world.y*.59);
    if (wing) c += albedo * (localSky + sunlight * visible * saturate(-diffuse) * .52);
    float linearDepth = 17.6 / (.1 + i.position.z * 175.9);
    uint slice = min(15u, uint(max(0, floor(log2(linearDepth*10) * (16 / log2(1760.))))));
    uint2 tile = min(uint2(31,17), uint2(i.position.xy * i.canopy.zw * float2(32,18)));
    uint4 bytes = uint4(lightGrid.Load(int3(tile.x,1+tile.y+18*slice,0)));
    uint lights = bytes.x | (bytes.y<<8) | (bytes.z<<16) | (bytes.w<<24);
    [loop] while (lights)
    {
        uint index = firstbitlow(lights);
        lights &= lights-1;
        float4 lamp = lightGrid.Load(int3(index,0,0));
        float3 offset = lamp.xyz - i.world;
        float square = dot(offset, offset);
        float weight = saturate(1 - square / 16);
        float cosine = saturate(dot(n, offset) * rsqrt(.001 + square));
        uint packedTint = uint(lamp.w);
        float3 tint = float3(packedTint & 255, (packedTint >> 8) & 255, packedTint >> 16) / 255.0;
        c += albedo * float3(1,.37,.075) * tint * (1.64 * weight * weight * cosine / (.13 + square));
    }
    if (i.material == 11) c = i.tint.rgb * float3(7,4.6,2.7) * (.8 + .17*sin(i.world.y*7 + i.previousTime.w*3));
    if (i.material == 12)
    {
        float2 current = i.world.xz + float2(-.42,.037) * i.previousTime.w;
        float2 uv = current * float2(3.4,8.5);
        float fine = 1 - smoothstep(.019,.12,footprint);
        float swell = Grain(uv*.36 + Grain(uv.yx*.64));
        float ripple = Grain(uv + swell) + (Grain(uv.yx * 2.37 + i.previousTime.w * .8) - .5) * .56 * fine;
        float3 waterNormal = normalize(float3((swell - .5) * .094, 1, (ripple - .5) * (.048 + .063*fine)));
        float fresnel = .035 + .94 * pow(1 - saturate(dot(waterNormal,v)), 4.2);
        float3 reflected = reflect(-v, waterNormal);
        float glint = pow(saturate(dot(reflected, sun)), 172);
        float3 reflection = SkyColor(reflected, sun, day) * 1.18;
        // Disturb the reflected treeline with the same wave normals that
        // carry the solar glint. Shoals below it stay fixed in world space.
        float2 bank = i.world.xz + reflected.xz * (4 / max(.19,reflected.y));
        float foliage = Grain(bank*.48) + (Grain(bank*1.63)-.5)*.51;
        float canopy = smoothstep(.16,.76,foliage - .56*reflected.y);
        reflection = lerp(reflection, float3(.063,.161,.089) * (.6 + foliage), canopy*.86);
        float2 shoal = i.world.xz + waterNormal.xz*.36;
        float sand = Grain(shoal*1.41);
        float3 bed = lerp(float3(.012,.057,.063),float3(.091,.204,.132),sand*sand);
        float caustic = 1 - abs(Grain(shoal*11 + swell)*2-1);
        bed *= .93 + .48*pow(caustic,6)*fine;
        float crest = smoothstep(.92,1.21,ripple) * smoothstep(.38,.93,swell);
        c = lerp(bed * (.48 + visible), reflection, fresnel);
        c += sunlight * visible * glint * 1.43 + float3(.36,.57,.53) * crest;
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
    float fog = 1 - exp(-.0093*distance - .000044*distance*distance);
    fog = lerp(fog, 1, smoothstep(131, 173, distance));
    float3 mist = Mist(day, -v, sun);
    c = lerp(c, mist, fog);
    // Preserve the shaft contribution separately for filtering at display
    // time. Opaque sprites write alpha one, naturally occluding the shafts.
    float shaft = lerp(.5, 1, day) * (.009 + glow * .43) * scatter * (1 - exp(-.145*distance));
#ifdef WRITE_MOTION
    // Reproject only covered samples. The previous clip coordinates have
    // been perspective interpolated at the current pixel before division.
    float2 oldUV = i.previousTime.xy * float2(.5, -.5) / max(.1,i.previousTime.z) + .5;
    motion = float4(clamp(oldUV - i.position.xy * i.canopy.zw, -2, 2), i.previousTime.z, linearDepth);
#endif
    if (debug == 1) return float4(n * .5 + .5,1);
    if (debug == 2) return float4(albedo,1);
    if (debug == 3) return float4(saturate(1-distance/176).xxx,1);
    if (debug == 4)
        return float4(layer == 0 ? float3(.28,.61,.92) : layer == 1 ? float3(.8,.14,.12) :
                      layer == 2 ? float3(.85,.52,.082) : float3(.1,.74,.36),1);
    // Reserve negative alpha until the reflection pass. The original
    // light shaft signal is restored before history and bloom filtering.
    float alpha = 1 - shaft * (1-smoothstep(48,93,distance));
    return float4(c, i.material == 12 ? alpha-2 : alpha);
}
