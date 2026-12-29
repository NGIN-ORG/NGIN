#include "Canopy.hlsli"

float3 LocalLight(float3 p,float3 n)
{
    float3 result=0;
    bool spheres=settings[0].jitter.w!=0;
    float strength=spheres ? settings[0].strengths.y : settings[0].strengths.x;
    if(strength<=0) return 0;
    [loop] for(uint i=0;i<4;i++)
    {
        Lamp light=settings[0].lights[i];
        float3 d=light.positionRange.xyz-p;
        float len=length(d);
        if((!spheres && len>=light.positionRange.w) || len<.001) continue;
        d/=len;
        float c=dot(d,n);
        float dist=max(.002,len-light.colorRadius.w);
        if(c<=0) continue;
        if(TraceScene(p,d,dist)==Miss)
        {
            c*=exp2(-CrownDepth(p,d,dist));
            if(spheres)
            {
                // Projected solid angle / pi for a sphere wholly above the
                // horizon. Approximate visibility with one ray to its near face.
                float sine=saturate(light.colorRadius.w/len);
                result+=c*light.colorRadius.rgb*sine*sine;
            }
            else
            {
                float falloff=saturate(1-len*len/(light.positionRange.w*light.positionRange.w));
                result+=c*light.colorRadius.rgb*falloff*falloff/(len*len+.09);
            }
        }
    }
    return result*strength;
}
