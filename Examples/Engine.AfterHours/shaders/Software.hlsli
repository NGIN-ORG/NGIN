#ifndef SOFTWARE_SLOT
#define SOFTWARE_SLOT t0
#endif
StructuredBuffer<uint4> software : register(SOFTWARE_SLOT);

// Keep slab distances finite for rays parallel to a face, including rays
// originating exactly on that face. Directions are normalized, in metres.
float SoftwareInverse(float d)
{
    return abs(d)<1e-20 ? 1e20 : rcp(d);
}

bool SoftwareTrace(float3 p,float3 d,float3 cartTranslation,bool anyHit,inout float len,out uint primitive)
{
    primitive=0xffffffff;
    float3 inv=float3(SoftwareInverse(d.x),SoftwareInverse(d.y),SoftwareInverse(d.z));
    uint2 end=software[0].xy;
    // Both trees share one stream, with static geometry first. On the
    // hardware path only the translated tree is present (end.x == 1).
    uint at=1;
    [loop] while(at<end.y)
    {
        if(at==end.x) p-=cartTranslation;
        uint4 lo=software[at],hi=software[at+1];
        // A little padding for grazing hits and zero-thickness boxes.
        float3 a=(asfloat(lo.xyz)-p-.00001)*inv;
        float3 b=(asfloat(hi.xyz)-p+.00001)*inv;
        float3 nearT=min(a,b),farT=max(a,b);
        float enter=max(max(nearT.x,nearT.y),max(nearT.z,.002));
        float leave=min(min(farT.x,farT.y),min(farT.z,len));
        if(enter>leave)
        {
            at=hi.w;
            continue;
        }
        at+=2;
        if(!lo.w) continue;

        // Two-sided Moller-Trumbore. Keep the original primitive index
        // for material lookup even though the leaves are in spatial order.
        [loop] for(uint j=at;j<hi.w;j+=3)
        {
            uint4 v=software[j];
            float3 e1=asfloat(software[j+1].xyz);
            float3 e2=asfloat(software[j+2].xyz);
            float3 h=cross(d,e2);
            float det=dot(e1,h);
            if(abs(det)<1e-14) continue;
            float3 s=p-asfloat(v.xyz);
            float3 q=cross(s,e1);
            float3 hit=float3(dot(s,h),dot(d,q),dot(e2,q))/det;
            if(min(hit.x,hit.y)<-1e-6 || hit.x+hit.y>1.000001 || hit.z<.002 || hit.z>len) continue;
            len=hit.z;
            primitive=v.w;
            if(anyHit) return true;
        }
        at=hi.w;
    }
    return primitive!=0xffffffff;
}
