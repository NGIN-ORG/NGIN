#include "Camera.hlsli"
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

bool Outside(float3 normal, float3 delta, float3 extent, float offset)
{
    return dot(normal, delta) + dot(abs(normal), extent) < offset;
}

[numthreads(64, 1, 1)]
void main(uint id : SV_DispatchThreadID)
{
    Camera cam = view[0];
    const uint capacity = (uint)cam.upGroups.w;
    if (id >= capacity) return;
    Group box = groups[id];
    if (!box.count) return;
    float3 d = box.center - cam.eyeTime.xyz;
    float3 n = cam.forwardTan.xyz;
    float3 v = n * cam.forwardTan.w;
    float3 h = v * cam.rightAspect.w;
    if (Outside(n, d, box.halfExtent, 0.1) ||
        Outside(-n, d, box.halfExtent, -72) ||
        Outside(h + cam.rightAspect.xyz, d, box.halfExtent, 0) ||
        Outside(h - cam.rightAspect.xyz, d, box.halfExtent, 0) ||
        Outside(v + cam.upGroups.xyz, d, box.halfExtent, 0) ||
        Outside(v - cam.upGroups.xyz, d, box.halfExtent, 0)) return;

    uint slot;
    InterlockedAdd(drawCount[0], 1, slot);
    if (slot >= capacity) return;
    uint base = slot * 5;
    arguments[base] = box.count;
    arguments[base + 1] = 1;
    arguments[base + 2] = box.first;
    arguments[base + 3] = 0;
    arguments[base + 4] = 0;
}
