#include "Inputs.hlsli"

struct Surface
{
    float4 position : SV_Position;
    float4 previous : TEXCOORD0;
    nointerpolation float2 inverseExtent : TEXCOORD1;
    float2 foliage : TEXCOORD2;
    nointerpolation uint material : TEXCOORD3;
};

Surface ShadeVertex(uint id)
{
    Vertex v = mesh[id];
    Surface o;
    o.position = Project(view[0], Wind(v, view[0]));
    o.previous = Project(view[1], Wind(v, view[1]));
    if (view[0].temporal.z == 0) o.previous = 0;
    o.inverseExtent = 1.0 / view[0].viewport.xy;
    o.foliage = LeafUV(v,id);
    o.material = v.material & 127;
    return o;
}
