#include "Daylight.hlsli"
#include "Surface.hlsli"

Texture2D<float4> albedo : register(t3);
SamplerState tiled : register(s4);
#ifndef WORLD_TILE
Texture2D<float4> relief : register(t5);
#endif
Texture2D<float> shadowMap : register(t6);
Texture2D<float> ridgeMap : register(t7);
Texture2D<float4> cloudMap : register(t8);
Texture2D<float4> reflectionMap : register(t9);
SamplerState clampLinear : register(s10);
Texture2D<float4> skyMap : register(t11);
#ifdef WORLD_TILE
#include "TileMask.hlsli"
#endif

float CloudLight(float3 world)
{
    float2 ground = world.xz - world.y * Sun.xz / max(Sun.y,0.05);
    if(skyView.shadow.w>31) ground -= skyView.shadow.xz;
    float2 offset = ground / 640;
    float direct = cloudMap.SampleLevel(clampLinear,0.5+offset,0).r;
    return lerp(direct,1 - 0.65 * skyView.weather.x,smoothstep(0.39,0.5,max(abs(offset.x),abs(offset.y))));
}

float RidgeLight(float3 world, float3 normal, float side)
{
    if (skyView.params.x < 0.5) return 1;
    float4 area=skyView.shadow.w>31 ? float4(skyView.shadow.xyz,300) : float4(0,0,0,180);
    float3 light=SunProjection(world+normal*area.w/side,Sun,area,side);
    float edge=max(abs(light.x),abs(light.y));
    if(edge>=1 || light.z<0 || light.z>1) return 1;
    float2 t=(light.xy*float2(.5,-.5)+.5)*side-.5;
    float2 f=frac(t);
    int2 at=clamp(int2(floor(t)),0,int(side)-2);
    float z=light.z-.45/side;
    float a=step(z,ridgeMap.Load(int3(at,0)));
    float b=step(z,ridgeMap.Load(int3(at+int2(1,0),0)));
    float c=step(z,ridgeMap.Load(int3(at+int2(0,1),0)));
    float d=step(z,ridgeMap.Load(int3(at+1,0)));
    return lerp(lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y),1,smoothstep(.86,1,edge));
}

float Visibility(float3 world, float3 normal)
{
    uint width, height;
    shadowMap.GetDimensions(width,height);
    float texel = 2*skyView.shadow.w / width;
    float slope = 1 - abs(dot(normal,Sun));
    float3 samplePoint = world + normal * texel * (0.32 + 1.05 * slope);
    float3 light = SunProjection(samplePoint,Sun,skyView.shadow,width);
    float edge = max(abs(light.x), abs(light.y));
    float farLight = edge>.82 || light.z<0 || light.z>1 ? RidgeLight(world,normal,width) : 1;
    if (edge >= 1 || light.z < 0 || light.z > 1) return farLight;
    float2 uv = (light.xy * float2(0.5,-0.5) + 0.5) * width - 0.5;
    float2 f = frac(uv);
    int2 base = int2(floor(uv));
    float z = light.z - (0.65 + slope) * texel / (5*skyView.shadow.w);
    float visibility = 0;
    // 3x3 tent filter, centered between texels. Linear weights across the
    // kernel prevent the sharp nine-step bands of a nearest-depth box filter.
    [unroll] for (int y = -1; y <= 2; ++y)
    {
        [unroll] for (int x = -1; x <= 2; ++x)
        {
            float2 weight = 2 - abs(float2(x,y) - f);
            int2 at = clamp(base + int2(x,y), 0, int(width)-1);
            visibility += weight.x * weight.y * step(z, shadowMap.Load(int3(at,0)));
        }
    }
    return lerp(visibility / 16, farLight, smoothstep(0.82, 1, edge));
}

float3 Perturb(float3 n, float3 localNormal, float3 dx, float3 dy, float2 du, float2 dv)
{
    // Recover a tangent frame from position and UV derivatives. Degenerate UVs
    // leave the geometric normal intact.
    float3 a = cross(dy,n), b = cross(n,dx);
    float3 tangent = a * du.x + b * dv.x;
    float3 bitangent = a * du.y + b * dv.y;
    float weight = rsqrt(max(max(dot(tangent,tangent),dot(bitangent,bitangent)),1e-22));
    return normalize(n * max(0.1,localNormal.z) + weight *
                     (tangent * localNormal.x + bitangent * localNormal.y));
}

#include "River.hlsli"
#ifdef WORLD_TILE
#include "BasinSurface.hlsli"
#endif

float4 main(Pixel p) : SV_Target0
{
    skyView = FromClimate(p.climate);
#ifdef WORLD_TILE
    TileMask(p.position.xy,p.emissionMetal.xy);
    uint material = uint(p.surface.x);
    float4 textureColor = 1;
    float3 bump = float3(0,0,1);
    float2 tx = ddx(p.uv), ty = ddy(p.uv);
    if (material == 114) textureColor=albedo.SampleGrad(tiled,p.uv,tx,ty);
    float3 properties=float3(1,p.surface.y,.5);
    if (material==101 || material==119 || material==118)
    {
        uint map=material==101?18:material==119?21:24;
        float2 scale=material==101?float2(1,.5):float2(1,1);
        float2 uv=p.uv*scale;
        textureColor=scans[NonUniformResourceIndex(map)].SampleGrad(tiled,uv,tx*scale,ty*scale);
        float2 xy=scans[NonUniformResourceIndex(map+1)].SampleGrad(tiled,uv,tx*scale,ty*scale).xy;
        properties=scans[NonUniformResourceIndex(map+2)].SampleGrad(tiled,uv,tx*scale,ty*scale).rgb;
        bump=TangentNormal(xy,material==118?.64:.97);
    }
    if (material == 102) textureColor=leafAtlas.SampleGrad(tiled,p.uv,tx,ty);
    if (material == 106) textureColor=bladeAtlas.SampleGrad(tiled,p.uv,tx,ty);
    if (p.camera.w>0)
    {
        clip(textureColor.a-p.surface.w);
        float level=p.emissionMetal.z;
        float3 debug=.53+.34*cos(level*1.14+float3(0,2.1,4.2));
        if (p.camera.w==2) debug=lerp(float3(.12,.19,.32),float3(1,.51,.07),1-(p.emissionMetal.y-p.emissionMetal.x));
        if (p.camera.w==3) debug=saturate(p.emissionMetal.w/35).xxx;
        if (p.camera.w==4) debug=float3(abs(p.normal.y),saturate(p.normal.x),saturate(p.normal.z));
        return float4(debug,1);
    }
    float4 emissionMetal=0;
#else
    float4 textureColor = albedo.Sample(tiled, p.uv);
    float3 bump = relief.Sample(tiled, p.uv).xyz * 2 - 1;
    float4 emissionMetal=p.emissionMetal;
#endif
    float3 dx = ddx(p.world), dy = ddy(p.world);
    float2 du = ddx(p.uv), dv = ddy(p.uv);
    clip(textureColor.a * p.color.a - p.surface.w);
    if (skyView.params.y>0) clip(p.world.y);

    uint model = uint(p.surface.x);
    bool leaf = model == 102 || model == 104 || model == 118;
    bool grass = model == 106 || model == 107;
    bool foliage = leaf || grass || model == 114;
    bool wood = model == 101 || model == 103 || model == 111 || model==119;
    float3 delta = p.camera.xyz - p.world;
    float distance = max(length(delta), 0.001);
    float3 eye = delta / distance;
#ifdef WORLD_TILE
    if (model==114 || model==102)
#else
    if (model==114)
#endif
    {
        // Fade grazing crown cuts before their undersampled mips turn into
        // solid spokes. Shadow coverage remains independent of the viewer.
        float3 face=cross(dx,dy);
        float incidence=abs(dot(eye,face))*rsqrt(max(1e-20,dot(face,face)));
#ifdef WORLD_TILE
        clip(textureColor.a*smoothstep(.07,.27,incidence)-p.surface.w);
#else
        clip(textureColor.a*smoothstep(.06,.24,incidence)-p.surface.w);
#endif
    }
    if (model==117)
        return River(p,eye,distance);
    float3 normal = p.normal;
    if (dot(normal, normal) < 1e-6) normal = cross(dx,dy);
    normal = normalize(normal);
    if (dot(eye, normal) < 0) normal = -normal;
    float3 surfaceNormal = normal;
#ifndef WORLD_TILE
    bump.xy *= p.surface.z;
#endif
    normal = Perturb(normal, bump, dx, dy, du, dv);
    float3 base = textureColor.rgb * p.color.rgb;
    float ao = 1;
    float rough=p.surface.y;
#ifdef WORLD_TILE
    rough=properties.g;
    ao=properties.r;
#endif

    // Fade fine detail before its footprint crosses a pixel. Grains on the
    // wooden latch must follow its rotating object frame as the gate lifts.
    float3 local = p.localWind.xyz;
    float footprint = max(max(length(dx),length(dy)), 0.0001);
    if (model == 105 || model == 108)
    {
        float2 at = local.xz + local.y * float2(0.42,1.14);
#ifdef WORLD_TILE
        at = local.xz + float2(.064,-.096)*local.y;
#endif
        float mottling = Noise(at * 3.8) - 0.5;
        float damp = Noise(at * 0.58);
        float grain = (Noise(at * 28 + mottling) - 0.5) * (1 - smoothstep(0.015,0.065,footprint));
        float dust = (Noise(at * 107) - 0.5) * (1 - smoothstep(0.004,0.018,footprint));
        float path = saturate((base.r - base.g) * 8);
        if(model!=115)
            base *= lerp(float3(0.54,0.56,0.85),float3(0.73,0.76,0.81),path);
        base *= 0.84 + 0.28 * damp + 0.30 * mottling + 0.39 * grain + 0.56 * dust;
#ifdef WORLD_TILE
        float heath=Noise(at*.112+.72*damp);
        float loam=Noise(at*.87+.28*mottling);
        base *= (.81+.38*loam)*lerp(float3(.82,.91,.94),float3(1.16,1.05,.89),heath);
        base *= lerp(float3(1.11,1.04,.89),float3(.84,.98,1.19),damp);
#endif
        float reliefHeight = grain * 0.003 + dust * 0.0007;
        normal = normalize(normal - (dx * ddx(reliefHeight) + dy * ddy(reliefHeight)) / (footprint * footprint));
    }
#ifdef WORLD_TILE
    if (model==115 || model==116)
        BasinGround(p,dx,dy,base,normal,ao,rough);
#else
    if (model==116 || (model==115 && abs(surfaceNormal.y)<.69))
        Outcrop(base,normal,local,dx,dy,footprint);
#endif
    if (model >= 109 && model <= 113 && (p.uv.y > 4 || model == 111))
    {
        float2 uv = model == 111 ? float2(local.x, local.z - local.y) : p.uv;
        // Distort the long fibres near a knot. Keep the displacement
        // continuous where neighbouring knot cells meet.
        float2 cell = uv * float2(1.7, 5.2);
        float2 knot = frac(cell) - 0.5;
        knot.x -= (Hash(floor(cell)) - 0.5) * 0.46;
        knot.y -= (Hash(floor(cell) + 52) - 0.5) * 0.36;
        float radius = length(knot * float2(1.55, 1));
        float warp = Noise(uv * float2(2.6, 6)) - 0.5;
        uv.y += warp * 0.023 + 0.06 * knot.y * (1 - smoothstep(0, 0.3, radius));
        uv.y += 0.0016 * Noise(uv * float2(17, 47));
        float close = 1 - smoothstep(0.002, 0.012, footprint);
        float fine = 1 - smoothstep(0.0007, 0.0032, footprint);
        float growth = Noise(uv * float2(2.3, 43));
        float rings = sin(uv.y * 1030 + growth * 3);
        float fibre = Noise(uv * float2(16, 580));
        float crack = smoothstep(0.69, 0.84, Noise(uv * float2(4, 280)));
        float pores = Noise(uv * float2(196, 750)) - 0.5;
        float grain = (growth - 0.5) * 0.48 + warp * 0.26;
        grain += close * (0.17 * rings - 0.59 * crack + 0.43 * (fibre - 0.5));
        grain += fine * (0.4 * pores + 0.14 * sin(uv.y * 2900 + fibre * 2));
        float heart = 1 - smoothstep(0.04, 0.10, radius);
        float silver = saturate(0.31 + warp * 0.37 + 0.2 * surfaceNormal.y);
        if (model != 111)
            base = lerp(base, base * float3(1.04,1.56,3.15), silver);
        base *= max(0.18, 0.96 + 0.72 * grain) * (1 - 0.68 * heart);
        float ridge = (grain - 0.48 * heart) * (model == 111 ? 0.003 : 0.00072);
        normal = normalize(normal - (dx * ddx(ridge) + dy * ddy(ridge)) / (footprint * footprint));
    }
    if (wood) ao *= lerp(0.55,1,smoothstep(0,0.6,p.localWind.y));
    if (grass)
    {
#ifdef WORLD_TILE
        float h = saturate(model==106?p.uv.y:p.localWind.w);
        ao *= .55 + .45*sqrt(h);
        if(model==106)
            base*=float3(1.38,1.42,1.12);
#else
        float h = saturate(p.localWind.w);
        ao *= 0.28 + 0.72 * sqrt(h);
#endif
        if (model == 106 || base.g > base.r)
        {
            float moisture = Noise(local.xz * 1.9);
            base *= lerp(float3(0.52,0.58,0.90),float3(0.80,0.77,1.42),h);
            base *= lerp(float3(1.20,1.09,0.92),float3(0.75,0.91,1.31),moisture);
        }
    }
    if (leaf)
    {
        ao *= lerp(0.62, 1, saturate(p.localWind.y * (model == 102 ? 0.115 : 0.25)));
        base *= float3(0.88,0.83,1.13);
    }

    float cloud = CloudLight(p.world);
    float vis = Visibility(p.world, surfaceNormal) * cloud;
    float facing = dot(normal, Sun);
    float viewSun = dot(eye, Sun);
    float3 hemi = lerp(AmbientSky()*float3(.39,.33,.16), AmbientSky(), saturate(0.5 + 0.5 * normal.y));
    hemi *= ao * lerp(0.70, 1, vis);
    if (model >= 109 && model <= 113)
        hemi += AmbientSky() * .28 * lerp(1,0.42,vis);
    float diffuse = saturate(facing);
    float3 transmission = 0;
    if (foliage)
    {
        // Thin leaf blades transmit a green-yellow lobe in backlight.
        float forward = pow(saturate(-viewSun), 4);
        float through = saturate(0.25 - 0.75 * facing);
        transmission = through * (0.43 + 0.48 * forward) * float3(0.98, 1, 0.57);
#ifdef WORLD_TILE
        if (model==118)
        {
            // Thick midribs transmit less light than the membrane.
            transmission*=lerp(1.34,.51,properties.b);
            rough=clamp(rough,.38,.84);
        }
#endif
        diffuse = lerp(diffuse, 0.56, grass ? 0.34 : 0.19);
        hemi += ao * float3(0.038,0.063,0.017);
    }
    if (model == 114)
    {
        // Distant cards already include a soft crown occlusion gradient.
        // A broad response keeps the crossing planes from revealing their axes.
        hemi = AmbientSky() * .54;
        diffuse = 0.47*(0.5+0.5*dot(p.normal,Sun));
        transmission = 0;
    }
    float3 direct = vis * SunlightColor();
    float3 halfVector = normalize(Sun + eye + float3(0,0.0001,0));
    float noH = saturate(dot(normal,halfVector));
    rough = clamp(rough,0.26,1);
    float wet=skyView.weather.z * lerp(.35,1,saturate(normal.y)) * saturate(1.3-Noise(local.xz*.87));
    if (model==114) wet=0;
    base *= 1-.39*wet;
    rough = lerp(rough,.24,wet);
    float a2 = rough * rough * rough * rough;
    float denom = 1 - noH * noH * (1 - a2);
    float distribution = a2 / max(0.001, denom * denom);
    float metal = emissionMetal.a;
    float3 fresnel = lerp(0.035,base,metal);
    fresnel += (1 - fresnel) * pow(1 - saturate(dot(eye,halfVector)), 5);
    float3 specular = fresnel * distribution * saturate(facing) * (foliage ? 0.18 : 0.30);
    // The projected crown describes a volume, not a planar glossy surface.
    if (model==114) specular=0;
    float3 radiance = base * (1 - metal) * (hemi + direct * (diffuse + transmission));
    radiance += direct * specular + emissionMetal.rgb;
    radiance += wet*AmbientSky()*(.024+.33*pow(1-saturate(dot(normal,eye)),4))*ao;
    radiance = ApplyAir(radiance,p.camera.xyz,p.world);

    uint debug = uint(p.camera.w);
    if (debug == 1) radiance = 0.5 + 0.5 * normal;
    if (debug == 2) radiance = base;
    if (debug == 3) radiance = distance / 55;
    if (debug == 4) radiance = lerp(float3(0.04,0.10,0.20), float3(0.89,0.68,0.21), vis);
    return float4(max(0,radiance),1);
}
