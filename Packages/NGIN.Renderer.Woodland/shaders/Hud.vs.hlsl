#include "Camera.hlsli"
struct Glyph { float4 rect; uint bits; uint tail; uint rgb; float opacity; };
StructuredBuffer<Camera> view : register(t0);
StructuredBuffer<Glyph> glyphs : register(t1);
struct Output
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation uint2 masks : TEXCOORD1;
    nointerpolation float4 color : TEXCOORD2;
};
Output main(uint id : SV_VertexID, uint instance : SV_InstanceID)
{
    Glyph g = glyphs[instance];
    Output o;
    o.uv = float2(id & 1, id >> 1);
    float2 pixel = g.rect.xy + g.rect.zw * o.uv;
    o.position = float4(pixel / view[0].viewport.xy * float2(2,-2) + float2(-1,1),0,1);
    o.position.xy = o.position.xy * view[0].region.xy + view[0].region.zw;
    o.masks = uint2(g.bits,g.tail);
    float3 color = float3(g.rgb >> 16,(g.rgb >> 8) & 255,g.rgb & 255)/255;
#ifdef SC_RGB
    color = 2.5 * pow(color,2.2);
#endif
    o.color = float4(color,1)*g.opacity;
    return o;
}
