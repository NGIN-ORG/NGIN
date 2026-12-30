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
#include "TreeLight.hlsli"

// Four fixed positions inside the projected pixel. Keep these out of the
// wind and jitter sequences so the footprint itself never rotates.
float LeafCoverage(Texture2D<float4> atlas,float2 uv,float2 dx,float2 dy)
{
    float2 a=.375*dx+.125*dy,b=.125*dx-.375*dy;
    float2 x=.55*dx,y=.55*dy;
    return .25*(atlas.SampleGrad(tiled,uv+a,x,y).a+atlas.SampleGrad(tiled,uv-a,x,y).a+
                atlas.SampleGrad(tiled,uv+b,x,y).a+atlas.SampleGrad(tiled,uv-b,x,y).a);
}
#endif

#include "SunVisibility.hlsli"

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
    if (material==101 || material==119 || material==118 || material==120)
    {
        uint map=material==101?18:material==119?21:24;
        float2 scale=material==101?float2(1,.5):float2(1,1);
        float2 uv=p.uv*scale;
        textureColor=scans[NonUniformResourceIndex(map)].SampleGrad(tiled,uv,tx*scale,ty*scale);
        float2 xy=scans[NonUniformResourceIndex(map+1)].SampleGrad(tiled,uv,tx*scale,ty*scale).xy;
        properties=scans[NonUniformResourceIndex(map+2)].SampleGrad(tiled,uv,tx*scale,ty*scale).rgb;
        bump=TangentNormal(xy,map==24?.64:.97);
    }
    if (material == 102) textureColor=leafAtlas.SampleGrad(tiled,p.uv,tx,ty);
    [branch] if((uint(p.surface.z)&2u) && textureColor.a>.04 && textureColor.a<.94)
    {
        if(material==102) textureColor.a=LeafCoverage(leafAtlas,p.uv,tx,ty);
        if(material==114) textureColor.a=LeafCoverage(albedo,p.uv,tx,ty);
        if(material==118) textureColor.a=LeafCoverage(scans[24],p.uv,tx,ty);
    }
    if (p.camera.w>0 && p.camera.w<5)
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
#ifdef WORLD_TILE
    bool crown = CrownModel(material);
    if(crown) p.world += p.camera.xyz;
#else
    const bool crown = false;
#endif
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
    if (model==117 && p.camera.w<5)
        return River(p,eye,distance);
    float3 normal = p.normal;
    bool ground = model == 115 || model == 116;
    bool fallback = dot(normal, normal) < 1e-6;
    if (fallback) normal = cross(dx,dy);
    normal = normalize(normal);
    // At a crest the smooth normal can face away within a visible triangle.
    // Keep terrain and stone normals outward for both lighting and shadow bias.
    // Crown normals describe a volume. Turning them toward the camera
    // swaps the sky and ground hemispheres and changes the patch key.
    if (!crown && (!ground || fallback) && dot(eye, normal) < 0) normal = -normal;
    float3 surfaceNormal = normal;
    float underside = crown ? smoothstep(-.4,.4,-dot(surfaceNormal,eye)) : 0;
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
    if (ground)
        BasinGround(p,dx,dy,base,normal,ao,rough);
    if(model==121)
    {
        float2 at=(p.uv-.5)*2;
        float radius=length(at+float2(.08,-.06))+.05*Noise(at*3);
        float rings=sin(152*radius+Noise(at*9)*3);
        float grain=Noise(at*82);
        float angle=atan2(at.y,at.x);
        float split=1-smoothstep(.004,.03,abs(sin(angle*3+.4+.07*grain)));
        base*=lerp(float3(.172,.084,.032),float3(.37,.228,.117),smoothstep(.2,.82,radius));
        base*=(.73+.16*rings+.38*grain)*(1-.82*split*smoothstep(.38,.84,radius));
    }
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
        float h = saturate(p.localWind.w);
        ao *= .55 + .45*sqrt(h);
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
    float3 plane = cross(dx,dy);
    // The projected plane is sign-invariant. The wide normal offset must
    // still move OUT of the surface, even on reversed or two-sided meshes.
    float3 receiver = foliage || dot(plane,plane)<1e-18 || skyView.effects.x==1 ?
                      surfaceNormal : normalize(plane)*(dot(plane,surfaceNormal)<0 ? -1 : 1);
    // A spray can bend its shading normal almost parallel to the triangle.
    // Filter sun depths on the wind-deformed triangle instead. A relative
    // test retains tiny nearby triangles but rejects collapsed footprints.
    float3 shadowNormal = receiver;
    if(crown && dot(plane,plane)>max(1e-30,1e-8*dot(dx,dx)*dot(dy,dy)))
        shadowNormal = normalize(plane)*(dot(plane,Sun)<0 ? -1 : 1);
    float visibility = Visibility(p.world, shadowNormal, !foliage, crown);
    if (p.camera.w>=5) return float4(visibility.xxx,1);
    float vis = visibility * cloud;
    float facing = dot(normal, Sun);
    float viewSun = dot(eye, Sun);
    // Blend the response of the two faces, never the opposing normals.
    float skyFacing = normal.y * (1 - 2*underside);
    float3 hemi = lerp(AmbientSky()*float3(.39,.33,.16), AmbientSky(), saturate(0.5 + 0.5 * skyFacing));
    hemi *= ao * lerp(0.70, 1, vis);
#ifdef WORLD_TILE
    // Approximate light returned by vegetation below the crown. Tie the
    // fill to incoming sky radiance so a change of exposure or sun power
    // affects both sides of a branch together.
    if (leaf || wood || model==120)
        hemi+=ao*AmbientSky()*float3(.24,.23,.09)*(1-.66*vis)*saturate(.91-.48*skyFacing);
#endif
    if (model >= 109 && model <= 113)
        hemi += AmbientSky() * .28 * lerp(1,0.42,vis);
    float diffuse = saturate(facing);
    float3 transmission = 0;
    if (foliage)
    {
        // Thin leaf blades transmit a green-yellow lobe in backlight.
        float forward = pow(saturate(-viewSun), 4);
        float through = saturate(0.25 - 0.75 * facing);
        diffuse = lerp(diffuse,saturate(-facing),underside);
        through = lerp(through,saturate(0.25 + 0.75 * facing),underside);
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
#ifdef WORLD_TILE
        // Keep the baked crown's sun-facing green close to a filtered
        // branch spray as groups take over at the tree line.
        base*=float3(.74,.82,.95);
#endif
    }
#ifdef WORLD_TILE
    // Shade the inside of a crown even beyond the tracing range. Preserve
    // the sky-facing fringe and the sunlit bark at the edge of a clearing.
    if(leaf || wood || model==114)
        hemi*=lerp(.63,1,saturate(.58*vis+.42*saturate(skyFacing)));
#endif
    float3 direct = vis * SunlightColor();
    float3 halfVector = normalize(Sun + eye + float3(0,0.0001,0));
    float nh = dot(normal,halfVector);
    float noH = saturate(crown ? abs(nh) : nh);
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
    float specularSun = saturate(facing);
    if(crown)
        specularSun = nh<0 ? underside*saturate(-facing) : (1-underside)*specularSun;
    float3 specular = fresnel * distribution * specularSun * (foliage ? 0.18 : 0.30);
    // The projected crown describes a volume, not a planar glossy surface.
    if (model==114) specular=0;
    if (model==401)
    {
        // A thin diffusing globe has less luminous material along a grazing
        // view ray. Preserve its mean projected power across the disk.
        float path=saturate(dot(eye,surfaceNormal));
        base*=.10+1.35*path;
    }
    if (model >= 400)
        return float4(ApplyAir(base,p.camera.xyz,p.world),1);
#ifdef GI_RECEIVER
#ifdef GI_STONE
    // A flat plane is invariant under material detail and camera motion.
    receiverPlane=dot(plane,plane)>1e-22 ? normalize(plane) : surfaceNormal;
    if(dot(receiverPlane,eye)<0) receiverPlane=-receiverPlane;
#endif
    // Material detail stays in the forward pass. Use the unperturbed
    // crown normal for patch identity, probe lookup and the reference.
    float weight=Receiver(crown ? surfaceNormal : normal,base*(1-metal)*ao,distance,foliage);
#ifdef WORLD_TILE
    // Retain broad sky and ground fill at every distance. The traced
    // component replaces only the remaining fraction in the near field.
    if(crown) receiverNormal.w=CrownReceiver;
    if(wood) receiverNormal.w=BarkReceiver;
    // Keep the full receiver weight for local lamps and contact shadows.
    if(!(uint(p.surface.z)&1u)) weight*=IndirectShare(receiverNormal.w);
#endif
    hemi *= 1-weight;
#endif
    float3 radiance = base * (1 - metal) * (hemi + direct * (diffuse + transmission));
    radiance += direct * specular + emissionMetal.rgb;
#ifdef NGIN_LOCAL_LIGHTING
    radiance += LocalLighting(p.world,normal,receiver,p.camera.xyz,base,rough,metal);
#endif
    radiance += wet*AmbientSky()*(.024+.33*pow(1-saturate(dot(normal,eye)),4))*ao;
    radiance = ApplyAir(radiance,p.camera.xyz,p.world);

    uint debug = uint(p.camera.w);
    if (debug == 1) radiance = 0.5 + 0.5 * normal;
    if (debug == 2) radiance = base;
    if (debug == 3) radiance = distance / 55;
    if (debug == 4) radiance = lerp(float3(0.04,0.10,0.20), float3(0.89,0.68,0.21), vis);
    // Only the diffuse sunlight term is eligible for the short contact
    // trace. The cache resolve already has albedo and a receiver mask.
    return float4(max(0,radiance),vis*diffuse);
}
