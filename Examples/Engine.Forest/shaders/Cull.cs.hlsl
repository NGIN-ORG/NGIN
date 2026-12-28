#include "Camera.hlsli"
#ifdef FOREST_HIZ
#include "Occlusion.hlsli"
#endif
struct Group
{
    float3 center;
    uint first;
    float3 halfExtent;
    uint count;
};
StructuredBuffer<Camera> view : register(t0);
StructuredBuffer<Group> groups : register(t1);
RWStructuredBuffer<uint> arguments : register(u2);
RWStructuredBuffer<uint> drawCount : register(u3);
RWStructuredBuffer<uint> sunArgs : register(u4);
RWStructuredBuffer<uint> sunCount : register(u5);
RWStructuredBuffer<uint> localArgs : register(u6);
RWStructuredBuffer<uint> localCount : register(u7);

bool Outside(float3 normal, float3 delta, float3 extent, float offset)
{
    return dot(normal, delta) + dot(abs(normal), extent) < offset;
}

// One invocation can publish at most one draw to each list. Every list
// has capacity for every group, even when both light volumes overlap.
void AppendDraw(RWStructuredBuffer<uint> outputArgs, RWStructuredBuffer<uint> count, Group box)
{
    uint slot;
    InterlockedAdd(count[0], 1, slot);
    uint base = slot * 5;
    outputArgs[base] = box.count;
    outputArgs[base + 1] = 1;
    outputArgs[base + 2] = box.first;
    outputArgs[base + 3] = 0;
    outputArgs[base + 4] = 0;
}

[numthreads(64, 1, 1)]
void main(uint id : SV_DispatchThreadID)
{
    Camera cam = view[0];
    const uint capacity = (uint)cam.upGroups.w;
    if (id >= capacity) return;
    Group box = groups[id];
    if (!box.count) return;
    bool distant = box.first >= cam.pages.x && box.first < cam.pages.y;
    if (cam.sunShadow.w > 0 && !distant)
    {
        float2 extent = float2(dot(abs(cam.lightRight.xyz), box.halfExtent),
                               dot(abs(cam.lightUp.xyz), box.halfExtent));
        if (abs(LightDepth(cam, box.center) - .5) <= .5 + dot(abs(cam.sunShadow.xyz), box.halfExtent) / 192)
        {
            if (all(abs(LightUV(cam, box.center, false)) <= 1 + cam.lightRight.w * extent))
                AppendDraw(sunArgs, sunCount, box);
            float2 local = LightUV(cam, box.center, true);
            if (all(abs(local) <= 1 + cam.lightUp.w * extent))
                AppendDraw(localArgs, localCount, box);
        }
    }
    float3 d = box.center - cam.eyeTime.xyz;
    float3 n = cam.forwardTan.xyz;
    float3 v = n * cam.forwardTan.w * (1 + abs(cam.temporal.y));
    float3 h = n * cam.forwardTan.w * cam.rightAspect.w * (1 + abs(cam.temporal.x));
    if (Outside(n, d, box.halfExtent, 0.1) ||
        Outside(-n, d, box.halfExtent, -176) ||
        Outside(h + cam.rightAspect.xyz, d, box.halfExtent, 0) ||
        Outside(h - cam.rightAspect.xyz, d, box.halfExtent, 0) ||
        Outside(v + cam.upGroups.xyz, d, box.halfExtent, 0) ||
        Outside(v - cam.upGroups.xyz, d, box.halfExtent, 0)) return;

#ifdef FOREST_HIZ
    if (Hidden(cam, d, box.halfExtent))
    {
        InterlockedAdd(drawCount[3], 1);
        return;
    }
#endif
#ifdef MESH_OUTPUT
    // Reserve the entire visible cell (or core group) in one atomic.
    // The host proves the sum of all possible reservations before dispatch.
    const uint blocks = (box.count + 383) / 384;
    uint start;
    InterlockedAdd(drawCount[0], blocks, start);
    for (uint i = 0; i < blocks; ++i)
    {
        arguments[(start + i) * 2] = box.first + i * 384;
        arguments[(start + i) * 2 + 1] = min(box.count - i * 384, 384u);
    }
#else
    AppendDraw(arguments, drawCount, box);
#endif
}
