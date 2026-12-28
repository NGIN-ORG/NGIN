#include "SurfaceCache.hlsli"
Texture2D<float4> source : register(t3);
RWTexture2D<float4> filtered : register(u4);

// A dilated kernel smooths stochastic irradiance without filtering albedo,
// silhouettes or the direct shadow. Test separation along the receiver
// plane so a receding floor can share light at oblique camera angles.
[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id*2>=Extent())) return;
    uint2 pixel=PixelOf(id);
    SamplePoint s=ReadSurface(pixel);
    if(!s.key)
    {
        filtered[id]=0;
        return;
    }
    float3 sum=0;
    float weight=0;
    float separation=.017+.007*s.z;
    float3 dir=(s.pos-skyView.eyeTime.xyz)/s.z;
    float spacing=2*skyView.forwardTan.w/Extent().y;
    float3 toX=skyView.rightAspect.xyz*spacing;
    float3 toY=-skyView.upDebug.xyz*spacing;
    [unroll] for(int y=-2;y<=2;++y)
    [unroll] for(int x=-2;x<=2;++x)
    {
        int2 h=clamp(int2(id)+STEP*int2(x,y),int2(0,0),int2(Extent()-1)/2);
        float4 v=source.Load(int3(h,0));
        int2 q=PixelOf(h);
        float3 n=normalMap.Load(int3(q,0)).xyz*2-1;
        float2 delta=float2(q)-float2(pixel);
        float3 d=(v.w-s.z)*dir+v.w*(delta.x*toX+delta.y*toY);
        float normalWeight=saturate(3*dot(n,s.n)-2);
        float plane=saturate(1-abs(dot(s.n,d))/separation);
        float kernel=rcp(1+x*x+y*y);
        float w=normalWeight*plane*kernel*(v.w>0 && abs(v.w-s.z)<.55+.04*s.z);
        sum+=v.rgb*w;
        weight+=w;
    }
    filtered[id]=float4(sum/max(weight,.0001),weight>.0001?s.z:0);
}
