#include "Inputs.hlsli"
struct Caster
{
    float4 position : SV_Position;
    float2 foliage : TEXCOORD0;
    nointerpolation uint material : TEXCOORD1;
};

Caster Cast(uint id, bool local)
{
    Vertex v = mesh[id];
    Caster o;
    o.position = ProjectLight(view[0], Wind(v, view[0]), local);
    o.foliage = LeafUV(v,id);
    o.material = v.material & 127;
    return o;
}
