#include "Camera.hlsli"

StructuredBuffer<Camera> view : register(t0);
RWTexture2D<float4> grid : register(u1);

// Row zero stores world position and a packed tint. All other rows are
// masks for one of 16 logarithmic depth slices, each with 32 x 18 tiles.
// Byte lanes preserve all 32 lights without floating point bit casts.
[numthreads(8,6,1)]
void main(uint3 id : SV_DispatchThreadID)
{
    Camera cam = view[0];
    if (id.y == 0 && id.z == 0) grid[uint2(id.x,0)] = cam.lamps[id.x];
    float2 extent = cam.forwardTan.w * float2(cam.rightAspect.w,1);
    float2 lo = (float2(id.x,17-id.y) / float2(16,9) - 1 - cam.temporal.xy) * extent;
    float2 hi = lo + extent / float2(16,9);
    float2 depth = .1 * exp2((id.z + float2(0,1)) * (log2(1760.)/16));
    // Bound the eight corners of the view-space frustum tile. A conservative
    // box admits some extra lights but never drops a sphere across an edge.
    float3 low = float3(min(lo*depth.x,lo*depth.y),depth.x);
    float3 high = float3(max(hi*depth.x,hi*depth.y),depth.y);
    uint mask = 0;
    [loop] for (uint j = 0; j < 32; ++j)
    {
        float4 lamp = cam.lamps[j];
        if (lamp.w == 0) continue;
        float3 v = lamp.xyz - cam.eyeTime.xyz;
        float3 p = float3(dot(v,cam.rightAspect.xyz), dot(v,cam.upGroups.xyz), dot(v,cam.forwardTan.xyz));
        float3 d = p - clamp(p,low,high);
        if (dot(d,d) <= 16.001) mask |= 1u << j;
    }
    grid[uint2(id.x,1+id.y+18*id.z)] = float4(mask & 255, (mask>>8)&255, (mask>>16)&255, mask>>24);
}
