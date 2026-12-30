float4 main(uint id: SV_VertexID,out float2 uv:TEXCOORD0): SV_Position
{
    float2 xy=float2(id==1?3:-1,id==2?3:-1);
    uv=xy*float2(.5,-.5)+.5;
    return float4(xy,0,1);
}
