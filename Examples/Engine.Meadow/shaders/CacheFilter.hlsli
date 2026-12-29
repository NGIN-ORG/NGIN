#include "SurfaceCache.hlsli"
Texture2D<float4> source : register(t3);
RWTexture2D<float4> filtered : register(u4);

// Preserve the angular response during both dilated passes. Reject by
// receiver plane distance rather than by depth alone on sloping surfaces.
[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id>=GridExtent())) return;
    uint2 pixel=PixelOf(id);
    SamplePoint s=ReadSurface(pixel);
    uint2 plane=uint2(0,GridExtent().y);
    float4 r=0,g=0,b=0;
    float weight=0;
    if(s.key)
    {
        float separation=.017+.007*s.z;
        float3 dir=(s.pos-skyView.eyeTime.xyz)/s.z;
        float spacing=2*skyView.forwardTan.w/Extent().y;
        float3 toX=skyView.rightAspect.xyz*spacing;
        float3 toY=-skyView.upDebug.xyz*spacing;
        [loop] for(int y=-2;y<=2;++y)
        [loop] for(int x=-2;x<=2;++x)
        {
            int2 h=clamp(int2(id)+STEP*int2(x,y),int2(0,0),int2(GridExtent())-1);
            int2 q=PixelOf(h);
            float4 red=source.Load(int3(h,0));
            float depth=.045/max(depthMap.Load(int3(q,0)),1e-8);
            float3 n=GeometryNormal(normalMap.Load(int3(q,0)));
            float2 delta=float2(q)-float2(pixel);
            float3 d=(depth-s.z)*dir+depth*(delta.x*toX+delta.y*toY);
            float normalWeight=saturate(3*dot(n,s.n)-2);
            float onPlane=saturate(1-abs(dot(s.n,d))/separation);
            if(settings[0].tuning.z)
                onPlane=min(onPlane,saturate(1-abs(dot(n,d))/(1.5*separation)));
            float kernel=rcp(1+x*x+y*y);
            float w=normalWeight*onPlane*kernel*(red.x>=0 && abs(depth-s.z)<.55+.04*s.z);
            r+=red*w;
            g+=source.Load(int3(h+plane,0))*w;
            b+=source.Load(int3(h+plane*2,0))*w;
            weight+=w;
        }
    }
    float scale=rcp(max(.0001,weight));
    filtered[id]=weight>.0001?r*scale:float4(-1,0,0,0);
    filtered[id+plane]=g*scale;
    filtered[id+plane*2]=b*scale;
}
