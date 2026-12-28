struct Vertex
{
    float4 position : SV_Position;
    float3 normal : NORMAL0;
    nointerpolation float3 albedo : COLOR0;
};

struct SurfaceData
{
    float4 base : SV_Target0;
    float4 direction : SV_Target1;
};

SurfaceData Encode(Vertex v)
{
    // Match the bandwidth and precision of the two UNORM G-buffer channels.
    SurfaceData s;
    s.base = round(float4(v.albedo, .65) * 255) / 255;
    s.direction = round(float4(normalize(v.normal) * .5 + .5, 1) * 255) / 255;
    return s;
}

float4 Illuminate(float2 pixel, float depth, SurfaceData s)
{
    const float3 p = float3(pixel / float2(1440, 1440), depth * .6);
    float3 n = normalize(s.direction.xyz * 2 - 1);
    float3 direct = float3(1.7, 1.6, 1.25) * saturate(dot(n, float3(-.6,.48,.64)));
    float3 diffuse = direct + float3(.19, .23, .29);
    float3 specular = 0;
    // Each screen tile shares the four nearby lamps of a staggered lattice.
    float2 tile = floor(p.xy * 5);
    [unroll] for (uint i = 0; i < 4; ++i)
    {
        float2 id = tile + float2(i & 1, i >> 1);
        float odd = frac((id.y + id.x) * .5) * 2;
        float3 lamp = float3(id * .2, .28 + .39 * odd);
        float3 color = lerp(float3(1,.52,.21), float3(.4,.8,1), odd);
        float3 delta = lamp - p;
        float radius2 = dot(delta, delta);
        float envelope = saturate(1 - radius2 * 25);
        float3 incoming = color * (envelope * envelope / (.3 + 50 * radius2));
        float3 l = delta * rsqrt(max(radius2, 1e-6));
        float3 h = normalize(l + float3(0,0,1.001));
        diffuse += incoming * saturate(dot(n, l));
        specular += incoming * pow(saturate(dot(n,h)), 24 - 16 * s.base.w) * .08;
    }
    return float4(s.base.rgb * diffuse + specular, 1);
}
