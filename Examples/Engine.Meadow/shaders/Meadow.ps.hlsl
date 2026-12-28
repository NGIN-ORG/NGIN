#include "Daylight.hlsli"
#include "Surface.hlsli"

Texture2D<float4> albedo : register(t3);
SamplerState tiled : register(s4);
Texture2D<float4> relief : register(t5);
Texture2D<float> shadowMap : register(t6);

float Visibility(float3 world, float3 normal)
{
    uint width, height;
    shadowMap.GetDimensions(width,height);
    float texel = 46.0 / width;
    float slope = 1 - abs(dot(normal,Sun));
    float3 samplePoint = world + normal * texel * (0.32 + 1.05 * slope);
    float3 light = ProjectShadow(samplePoint);
    float edge = max(abs(light.x), abs(light.y));
    if (edge >= 1 || light.z < 0 || light.z > 1) return 1;
    float2 uv = (light.xy * float2(0.5,-0.5) + 0.5) * width - 0.5;
    float2 f = frac(uv);
    int2 base = int2(floor(uv));
    float z = light.z - (0.65 + slope) * texel / 96.0;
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
    return lerp(visibility / 16, 1, smoothstep(0.88, 1, edge));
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

float4 main(Pixel p) : SV_Target0
{
    float4 textureColor = albedo.Sample(tiled, p.uv);
    float3 bump = relief.Sample(tiled, p.uv).xyz * 2 - 1;
    float3 dx = ddx(p.world), dy = ddy(p.world);
    float2 du = ddx(p.uv), dv = ddy(p.uv);
    clip(textureColor.a * p.color.a - p.surface.w);

    uint model = uint(p.surface.x);
    bool leaf = model == 102 || model == 104;
    bool grass = model == 106 || model == 107;
    bool foliage = leaf || grass || model == 114;
    bool wood = model == 101 || model == 103 || model == 111;
    float3 delta = p.camera.xyz - p.world;
    float distance = max(length(delta), 0.001);
    float3 eye = delta / distance;
    float3 normal = p.normal;
    if (dot(normal, normal) < 1e-6) normal = cross(dx,dy);
    normal = normalize(normal);
    if (dot(eye, normal) < 0) normal = -normal;
    float3 surfaceNormal = normal;
    bump.xy *= p.surface.z;
    normal = Perturb(normal, bump, dx, dy, du, dv);
    float3 base = textureColor.rgb * p.color.rgb;
    float ao = 1;

    // Fade fine detail before its footprint crosses a pixel. Grains on the
    // wooden latch must follow its rotating object frame as the gate lifts.
    float3 local = p.localWind.xyz;
    float footprint = max(max(length(dx),length(dy)), 0.0001);
    if (model == 105 || model == 108)
    {
        float2 at = local.xz + local.y * float2(0.42,1.14);
        float mottling = Noise(at * 3.8) - 0.5;
        float damp = Noise(at * 0.58);
        float grain = (Noise(at * 28 + mottling) - 0.5) * (1 - smoothstep(0.015,0.065,footprint));
        float dust = (Noise(at * 107) - 0.5) * (1 - smoothstep(0.004,0.018,footprint));
        float path = saturate((base.r - base.g) * 8);
        base *= lerp(float3(0.54,0.56,0.85),float3(0.73,0.76,0.81),path);
        base *= 0.84 + 0.28 * damp + 0.30 * mottling + 0.39 * grain + 0.56 * dust;
        float reliefHeight = grain * 0.003 + dust * 0.0007;
        normal = normalize(normal - (dx * ddx(reliefHeight) + dy * ddy(reliefHeight)) / (footprint * footprint));
    }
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
        float h = saturate(p.localWind.w);
        ao *= 0.28 + 0.72 * sqrt(h);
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

    float vis = Visibility(p.world, surfaceNormal);
    float facing = dot(normal, Sun);
    float viewSun = dot(eye, Sun);
    float3 hemi = lerp(float3(0.16,0.165,0.105), float3(0.41,0.52,0.68), saturate(0.5 + 0.5 * normal.y));
    hemi *= ao * lerp(0.70, 1, vis);
    if (model >= 109 && model <= 113)
        hemi += float3(0.121,0.144,0.18) * lerp(1,0.42,vis);
    float diffuse = saturate(facing);
    float3 transmission = 0;
    if (foliage)
    {
        // Thin leaf blades transmit a green-yellow lobe in backlight.
        float forward = pow(saturate(-viewSun), 4);
        float through = saturate(0.25 - 0.75 * facing);
        transmission = through * (0.43 + 0.48 * forward) * float3(0.98, 1, 0.57);
        diffuse = lerp(diffuse, 0.56, grass ? 0.34 : 0.19);
        hemi += ao * float3(0.038,0.063,0.017);
    }
    if (model == 114)
    {
        // Distant cards already include a soft crown occlusion gradient.
        // A broad response keeps the crossing planes from revealing their axes.
        hemi = float3(0.30,0.39,0.47);
        diffuse = 0.38;
        transmission = 0;
    }
    float3 direct = vis * float3(1.79,1.61,1.31);
    float3 halfVector = normalize(Sun + eye + float3(0,0.0001,0));
    float noH = saturate(dot(normal,halfVector));
    float rough = clamp(p.surface.y,0.26,1);
    float a2 = rough * rough * rough * rough;
    float denom = 1 - noH * noH * (1 - a2);
    float distribution = a2 / max(0.001, denom * denom);
    float metal = p.emissionMetal.a;
    float3 fresnel = lerp(0.035,base,metal);
    fresnel += (1 - fresnel) * pow(1 - saturate(dot(eye,halfVector)), 5);
    float3 specular = fresnel * distribution * saturate(facing) * (foliage ? 0.18 : 0.30);
    float3 radiance = base * (1 - metal) * (hemi + direct * (diffuse + transmission));
    radiance += direct * specular + p.emissionMetal.rgb;
    float fog = 1 - exp(-0.0026 * distance * (0.26 + smoothstep(8, 150, distance)));
    radiance = lerp(radiance, Horizon(-eye), fog);

    uint debug = uint(p.camera.w);
    if (debug == 1) radiance = 0.5 + 0.5 * normal;
    if (debug == 2) radiance = base;
    if (debug == 3) radiance = distance / 55;
    if (debug == 4) radiance = lerp(float3(0.04,0.10,0.20), float3(0.89,0.68,0.21), vis);
    return float4(max(0,radiance),1);
}
