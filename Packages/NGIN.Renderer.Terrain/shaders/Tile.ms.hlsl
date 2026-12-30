#include "TileVertex.hlsli"

// Meshlet header and payload layout match BuildTileMesh in TileMesh.hpp.
StructuredBuffer<uint> meshletWords : register(t42);

// DXC in Vulkan SDK 1.3.250 cannot lower a nested structure in a mesh
// output array. Keep the Pixel semantics and flatten just its Climate.
struct MeshPixel
{
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 color : TEXCOORD3;
    nointerpolation float4 camera : TEXCOORD4;
    nointerpolation float4 surface : TEXCOORD5;
    nointerpolation float4 emissionMetal : TEXCOORD6;
    float4 localWind : TEXCOORD7;
    nointerpolation float4 sun : TEXCOORD8;
    nointerpolation float4 weather : TEXCOORD9;
    nointerpolation float4 eyeTime : TEXCOORD10;
    nointerpolation float4 shadow : TEXCOORD11;
    nointerpolation float4 params : TEXCOORD12;
    nointerpolation float4 cascades : TEXCOORD16;
    nointerpolation float4 effects : TEXCOORD17;
    nointerpolation float2 viewport : TEXCOORD13;
    nointerpolation float4 forwardTan : TEXCOORD14;
    float3 previous : TEXCOORD15;
};

bool IntersectsTileView(Camera c, float3 offset, float3 radius)
{
    // The projected extent of the box along each inward plane normal
    // includes the full bend of the vegetation. Do not cull backfaces:
    // leaf and grass clusters can be visible from either side.
    float3 f = c.forwardTan.xyz;
    float3 horizontal = f * (c.forwardTan.w * c.rightAspect.w);
    float3 vertical = f * c.forwardTan.w;
    float3 left = horizontal + c.rightAspect.xyz;
    float3 right = horizontal - c.rightAspect.xyz;
    float3 bottom = vertical + c.upDebug.xyz;
    float3 top = vertical - c.upDebug.xyz;
    return dot(offset, f) + dot(radius, abs(f)) >= 0 &&
           dot(offset, left) + dot(radius, abs(left)) >= 0 &&
           dot(offset, right) + dot(radius, abs(right)) >= 0 &&
           dot(offset, bottom) + dot(radius, abs(bottom)) >= 0 &&
           dot(offset, top) + dot(radius, abs(top)) >= 0;
}

[outputtopology("triangle")]
[numthreads(32, 1, 1)]
void main(uint3 group : SV_GroupID, uint lane : SV_GroupIndex,
          out vertices MeshPixel verticesOut[64], out indices uint3 indicesOut[64])
{
    uint base = group.x * 8;
    float3 center = asfloat(uint3(meshletWords[base], meshletWords[base + 1], meshletWords[base + 2]));
    float3 radius = asfloat(uint3(meshletWords[base + 3], meshletWords[base + 4], meshletWords[base + 5]));
    Camera c = view[0];
    bool visible = IntersectsTileView(c, center - c.eyeTime.xyz, radius);
    uint first = meshletWords[base + 6];
    uint counts = visible ? meshletWords[base + 7] : 0;
    uint vertexCount = counts & 255;
    uint faceCount = counts >> 8;
    SetMeshOutputCounts(vertexCount, faceCount);
    [unroll] for (uint i = 0; i < 2; ++i)
    {
        uint at = lane + 32 * i;
        if (at < faceCount)
        {
            uint corners = meshletWords[first + vertexCount + at];
            indicesOut[at] = uint3(corners & 255, (corners >> 8) & 255, corners >> 16);
        }
        if (at < vertexCount)
        {
            Pixel p = ProjectTile(meshletWords[first + at]);
            MeshPixel o = {p.position, p.world, p.normal, p.uv, p.color, p.camera, p.surface,
                           p.emissionMetal, p.localWind, p.climate.sun, p.climate.weather,
                           p.climate.eyeTime, p.climate.shadow, p.climate.params, p.climate.cascades, p.climate.effects,
                           p.viewport, p.forwardTan, p.previous};
            verticesOut[at] = o;
        }
    }
}
