#include "Meshlet.hlsli"
struct Bounds
{
    float3 lo;
    uint firstLevel;
    float3 hi;
    uint levelCount;
};
StructuredBuffer<View> views : register(t0);
StructuredBuffer<Object> objects : register(t1);
StructuredBuffer<Bounds> patches : register(t2);
StructuredBuffer<Level> levels : register(t3);
RWStructuredBuffer<uint4> history : register(u4);
RWStructuredBuffer<uint> counts : register(u5);
RWStructuredBuffer<uint> visible : register(u6);

float Upper(float4 plane, float4 center, float3 halfSize)
{
    return dot(plane,center) + dot(abs(plane.xyz),halfSize);
}

[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    View view = views[0];
    if (id >= view.capacity * view.patches) return;
    uint item = id / view.patches;
    if (item >= view.instances) { history[id] = 0; return; }
    Object object = objects[item];
    Bounds box = patches[id % view.patches];
    float4x4 model = float4x4(object.x, object.y, object.z, float4(0,0,0,1));
    float4x4 frustum = mul(view.cullingProjection, model);
    float4 x = frustum[0], y = frustum[1], z = frustum[2], w = frustum[3];
    float4 center = float4(.5*box.lo + .5*box.hi, 1);
    float3 radius = .5*box.hi - .5*box.lo;
    const float tolerance = 1e-5;
    bool outside = Upper(w+x,center,radius) < -tolerance || Upper(w-x,center,radius) < -tolerance ||
                   Upper(w+y,center,radius) < -tolerance || Upper(w-y,center,radius) < -tolerance ||
                   Upper(z,center,radius) < -tolerance || Upper(w-z,center,radius) < -tolerance;
    bool draw = (view.flags & 1) != 0 || !outside;
    uint4 old = history[id];
    bool reuse = !(view.flags & 2) && old.w != 0 && all(old.xy == object.id);
    uint lod = 0;
    // The projected derivative is bounded over the entire expanded AABB.
    // Keep fine geometry near the eye where the homogeneous divide is unsafe.
    float4x4 clipMatrix = mul(view.projection, model);
    x = clipMatrix[0];
    y = clipMatrix[1];
    w = clipMatrix[3];
    float minW = -Upper(-w,center,radius);
    if (minW > tolerance && view.errorPixels > 0)
    {
        float2 numerator = abs(float2(dot(x,center), dot(y,center))) +
                           float2(dot(abs(x.xyz),radius), dot(abs(y.xyz),radius));
        float2 scale = float2(length(x.xyz),length(y.xyz)) + numerator / minW * length(w.xyz);
        float pixels = length(.5 * view.extent * scale / minW);
        for (uint i = 1; i < box.levelCount; ++i)
        {
            float band = reuse ? (i <= old.z ? view.hysteresis : -view.hysteresis) : 0;
            if (!(levels[box.firstLevel + i].error * pixels <= view.errorPixels * (1 + band))) break;
            lod = i;
        }
    }
    history[id] = uint4(object.id, lod, draw ? 2 : 1);
    if (!draw) return;
    // At most one reservation in this patch's level bins per instance.
    uint bucket = box.firstLevel + lod;
    uint slot;
    InterlockedAdd(counts[bucket], 1, slot);
    visible[bucket * view.instances + slot] = item;
}
