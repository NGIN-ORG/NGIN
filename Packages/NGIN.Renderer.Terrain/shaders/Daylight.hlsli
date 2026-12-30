struct Camera
{
    float4 eyeTime;
    float4 forwardTan;
    float4 rightAspect;
    float4 upDebug;
    float4 region;
    float4 resolution;
    float4 sun;
    float4 weather; // cover, mist density, wetness, quality
    float4 shadow; // projection centre and half width in metres
    float4 params; // valley, reflection pass, exposure, wind multiplier
    float4 cascades; // follows eye, depth span, far half width, detail half width
    float4 effects; // sun filter, debug view, spatial filter, flags (1 sun contact, 2 GTAO, 4 interior tone, 8 indoor AA,
                    // 16 spatial patches, 32 extended warmup, 64 explicit cut, bits 7+ DDGI contact mode)
};

// NGIN structured buffers are vertex inputs. Carry the uniform climate
// across the raster stage without a per-fragment buffer fetch.
struct Climate
{
    nointerpolation float4 sun : TEXCOORD8;
    nointerpolation float4 weather : TEXCOORD9;
    nointerpolation float4 eyeTime : TEXCOORD10;
    nointerpolation float4 shadow : TEXCOORD11;
    nointerpolation float4 params : TEXCOORD12;
    nointerpolation float4 cascades : TEXCOORD16;
    nointerpolation float4 effects : TEXCOORD17;
};

Climate ToClimate(Camera c)
{
    Climate v = { c.sun, c.weather, c.eyeTime, c.shadow, c.params, c.cascades, c.effects };
    return v;
}

Camera FromClimate(Climate v)
{
    Camera c = (Camera)0;
    c.sun=v.sun; c.weather=v.weather; c.eyeTime=v.eyeTime; c.shadow=v.shadow; c.params=v.params;
    c.cascades=v.cascades; c.effects=v.effects;
    return c;
}

static Camera skyView;
#define Sun (skyView.sun.xyz)

// Snap in the light's plane. Neither a yaw change nor fractional camera
// motion should translate the sun texels over a stationary surface.
float3 SunProjection(float3 world, float3 direction, float4 tile, float side, float depthSpan)
{
    float3 right = normalize(cross(float3(0,1,0),direction));
    float3 up = cross(direction,right);
    float stepSize = 2 * tile.w / side;
    float2 center = float2(dot(tile.xyz,right), dot(tile.xyz,up));
    float2 xy = float2(dot(world,right),dot(world,up)) - round(center / stepSize) * stepSize;
    return float3(xy / tile.w, 0.5 - dot(world-tile.xyz,direction) / depthSpan);
}

float Hash(float2 p)
{
    float3 q = frac(p.xyx * float3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

float Noise(float2 p)
{
    float2 g = floor(p);
    float2 f = frac(p);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(Hash(g), Hash(g + float2(1,0)), f.x),
                lerp(Hash(g + float2(0,1)), Hash(g + 1), f.x), f.y);
}

#include "Weather.hlsli"
