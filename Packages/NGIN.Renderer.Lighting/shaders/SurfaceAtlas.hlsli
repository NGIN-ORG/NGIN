#include "SurfacePatch.hlsli"

// Counterpart of SurfacePatches.hpp. No camera data or history. Moving
// receivers and their triangles share a grid in the object's local space.
Texture2D<float4> surfaceAtlas : register(NGIN_PATCH_SLOT);
float4 SurfaceRow(uint index)
{
    return surfaceAtlas.Load(int3(index & 511, index >> 9, 0));
}

#if !defined(PROBE_PASS) || defined(REBOUND)
float3 LookupSurface(float3 world,float3 n,float door,float4 motion)
{
    float4 header=SurfaceRow(0);
    float3 coord=(world-motion.xyz)/header.x;
    float3 g=coord-.5;
#ifdef PROBE_PASS
    int3 base=int3(floor(g));
    const uint edge=2;
#else
    // A quadratic B-spline rounds patch boundaries on smooth surfaces.
    // Secondary transport can use the more compact linear support.
    int3 base=int3(floor(coord))-1;
    const uint edge=3;
#endif
    float3 sum=0;
    float weight=0;
    [loop] for(uint j=0;j<edge*edge*edge;++j)
    {
        int3 cell=base+int3(j%edge,(j/edge)%edge,j/(edge*edge));
        uint h=MixBits(asuint(cell.x)*73856093u ^ asuint(cell.y)*19349663u ^
                       asuint(cell.z)*83492791u ^ uint(motion.w));
        uint2 range=uint2(SurfaceRow(1+(h&uint(header.y))).xy);
        float3 d=abs(g-float3(cell));
#ifdef PROBE_PASS
        float3 w=saturate(1-d);
#else
        float3 w=lerp(.75-d*d,.5*(1.5-d)*(1.5-d),step(.5,d));
#endif
        [loop] for(uint i=range.x;i<range.y;i++)
        {
            uint index=uint(header.z)+2*i;
            float4 a=SurfaceRow(index);
            if(a.w!=motion.w || any(int3(floor(a.xyz/header.x))!=cell)) continue;
            float3 direction=SurfaceRow(index+1).xyz;
            float cosine=dot(direction,n);
            float3 delta=a.xyz/header.x-coord;
            float error=SurfacePlaneError(delta,n,direction);
            float t=w.x*w.y*w.z*SurfacePatchWeight(error,abs(cosine));
            float3 p=a.xyz+motion.xyz+direction*(cosine<0?-.004:.004);
            if(t<=0 || !NGIN_PATCH_VISIBLE(world,p,door)) continue;
            sum+=t*field.Load(int3((i&511)*2+(cosine<0),i>>9,0)).rgb;
            weight+=t;
        }
    }
    return sum/max(.0001,weight);
}
#endif
