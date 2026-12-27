struct Mark { int x,y,w,h; uint tint; };
StructuredBuffer<float4> view : register(t0);
StructuredBuffer<Mark> marks : register(t1);
struct Pixel { float4 position : SV_Position; nointerpolation float4 color : TEXCOORD0; };
Pixel main(uint id : SV_VertexID, uint instance : SV_InstanceID)
{
    Mark mark = marks[instance];
    float2 virtualSize = view[0].zw;
    float2 size = view[1].xy;
    float scale = min(size.x/virtualSize.x, size.y/virtualSize.y);
    float2 p = float2(mark.x,mark.y) + float2(id & 1, id >> 1) * float2(mark.w,mark.h);
    Pixel o;
    o.position = float4((p - virtualSize * .5) * float2(2,-2) * scale / size,0,1);
    o.color = float4((mark.tint >> 16) & 255, (mark.tint >> 8) & 255, mark.tint & 255, mark.tint >> 24) / 255.0;
    return o;
}
