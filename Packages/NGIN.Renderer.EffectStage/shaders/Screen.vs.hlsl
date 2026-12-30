struct Scene
{
    float4 eyeTime,forwardTan,rightAspect,upOrtho,pane,sun,depth,size;
    float4 options,viewport;
};
StructuredBuffer<Scene> scene : register(t0);
float4 main(uint id:SV_VertexID,out float2 uv:TEXCOORD0,out float3 ray:TEXCOORD1,
    out nointerpolation float4 eye:TEXCOORD2,out nointerpolation float4 options:TEXCOORD3,
    out nointerpolation float4 pane:TEXCOORD4,out nointerpolation float4 dims:TEXCOORD5,
    out nointerpolation float4 ortho:TEXCOORD6,out nointerpolation float4 viewport:TEXCOORD7):SV_Position
{
    Scene c=scene[0];
    float2 xy=float2(id==1?3:-1,id==2?3:-1);
    uv=xy*float2(.5,-.5)+.5;
    ray=c.forwardTan.xyz+(c.upOrtho.xyz*xy.y+c.rightAspect.xyz*xy.x*c.rightAspect.w)*c.forwardTan.w;
    eye=c.eyeTime;options=c.options;pane=c.pane;dims=c.size;ortho=c.upOrtho;
    viewport=c.viewport;
    return float4(xy,0,1);
}
