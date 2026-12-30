// NGIN.Renderer.Visibility stores successive level pairs in two chains.
// The project compiler requires local shader inputs. Keep the forest's
// projection and footprint traversal here, using the package wire format.
StructuredBuffer<uint> evenDepth : register(t8);
StructuredBuffer<uint> oddDepth : register(t9);

bool Hidden(Camera cam, float3 delta, float3 halfExtent)
{
    float centerZ = dot(cam.forwardTan.xyz, delta);
    float radiusZ = dot(abs(cam.forwardTan.xyz), halfExtent);
    float nearZ = centerZ - radiusZ, farZ = centerZ + radiusZ;
    if (nearZ <= .1) return false;
    float2 center = float2(dot(cam.rightAspect.xyz, delta), -dot(cam.upGroups.xyz, delta));
    float2 radius = float2(dot(abs(cam.rightAspect.xyz), halfExtent), dot(abs(cam.upGroups.xyz), halfExtent));
    // Project the whole camera-aligned bounding prism using both Z extrema.
    // Skipping partly offscreen bounds avoids any reliance on edge clamping.
    float2 scale = .5 / (cam.forwardTan.w * float2(cam.rightAspect.w,1));
    float2 origin = .5 + cam.temporal.xy * float2(.5,-.5);
    float2 lower = origin + min((center-radius)/nearZ,(center-radius)/farZ) * scale;
    float2 upper = origin + max((center+radius)/nearZ,(center+radius)/farZ) * scale;
    if (any(lower < 0) || any(upper > 1)) return false;
    float nearest = .1 * (176 - nearZ) / (175.9 * nearZ);
    uint2 size = uint2(cam.viewport.xy);
    uint2 lo = (uint2)max(lower * size - 1, 0);
    uint2 hi = min((uint2)(upper * size + 1), size - 1);
    uint here = 6, next = 6;
    bool odd = false;
    [loop] for (;;)
    {
        size = (size + 1) / 2;
        lo >>= 1;
        hi >>= 1;
        if (all(hi - lo <= 1)) break;
        uint end = here + size.x * size.y;
        here = next;
        next = end;
        odd = !odd;
    }
    // At most four minima cover the guarded rectangle, including odd edges.
    uint2 row = here + uint2(lo.y, hi.y) * size.x;
    uint4 corners = row.xxyy + uint4(lo.x, hi.x, lo.x, hi.x);
    uint4 samples = odd ? uint4(oddDepth[corners.x], oddDepth[corners.y],
                                oddDepth[corners.z], oddDepth[corners.w])
                        : uint4(evenDepth[corners.x], evenDepth[corners.y],
                                evenDepth[corners.z], evenDepth[corners.w]);
    return all(asfloat(samples) > nearest + .00001);
}
