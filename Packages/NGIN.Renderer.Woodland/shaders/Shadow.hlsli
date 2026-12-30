#include "Inputs.hlsli"
struct Caster
{
    float4 position : SV_Position;
    float2 foliage : TEXCOORD0;
    nointerpolation uint material : TEXCOORD1;
};

Caster Cast(uint id, bool local)
{
    Vertex v = FetchVertex(id,view[0]);
    Caster o;
    o.position = ProjectLight(view[0], Wind(v, view[0]), local);
    if (id >= view[0].pages.x && id < view[0].pages.y) o.position = 0;
    o.foliage = LeafUV(v,id);
    o.material = v.material & 127;
    // The still-air shadow cache has no clock. Flying insects must not
    // leave a frozen shadow behind when vegetation animation is disabled.
    if (o.material >= 18 && view[0].viewport.w == 0) o.position = 0;
    return o;
}
