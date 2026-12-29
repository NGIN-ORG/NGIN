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
        if(!NgHitBox(asfloat(lo.xyz)-p-.00001,asfloat(hi.xyz)-p+.00001,inv,.002,len))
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
            float distance;
            if(!NgHitTriangle(p,d,asfloat(v.xyz),e1,e2,1e-14,1e-6,distance) ||
               distance<.002 || distance>len) continue;
            len=distance;
            primitive=v.w;
            if(anyHit) return true;
        }
        at=hi.w;
    }
    return primitive!=0xffffffff;
}
