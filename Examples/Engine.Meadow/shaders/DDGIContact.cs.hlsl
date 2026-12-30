// Therrien, Levesque & Gilet, Screen Space Indirect Lighting with
// Visibility Bitmask. A single layer gives us finite angular intervals,
// not the full hemisphere beyond a silhouette. Fixed slices keep the
// sample pattern identical across frames without a temporal resolve.
#include "SurfaceCache.hlsli"
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/InteriorOcclusion.hlsli"

Texture2D<float4> diffuseMap : register(t3);
Texture2D<float4> directMap : register(t4);
RWTexture2D<float4> contact : register(u5);

// A half-open interval of sector centres, clipped to the hemisphere
// of the projected normal. Avoid an undefined 32-bit shift at either end.
uint SectorPrefix(float angle)
{
    uint end=uint(clamp(floor(16.5+angle*(32/3.14159265)),0,32));
    return end==32 ? 0xffffffffu : (1u<<min(end,31u))-1u;
}

float4 LocalSectors(int2 pixel,SamplePoint s,float3 ray,float3 dx,float3 dy,bool colour)
{
    float3 eye=-normalize(ray);
    float front=dot(s.n,eye);
    if(front<=.01) return 0;
    float span=s.z*length(dy);
    float projected=clamp(.38/span,3,96);
    float4 sum=0;
    static const int2 axes[4]={int2(1,0),int2(1,1),int2(0,1),int2(-1,1)};
    [loop] for(int axis=0;axis<4;++axis)
    {
        int2 stepDir=axes[axis];
        float3 delta=stepDir.x*dx+stepDir.y*dy;
        float3 tangent=normalize(delta-eye*dot(delta,eye));
        float angle=atan2(dot(s.n,tangent),front);
        float extent=projected*rsqrt(dot(float2(stepDir),float2(stepDir)));
        uint occupied=0;
        // Front to back on each half-slice. Only the first surface in a
        // sector can replace the broad irradiance in that sector.
        [loop] for(int side=-1;side<=1;side+=2)
        {
            int last=0;
            [loop] for(int tap=0;tap<7;++tap)
            {
                int offset=int(round(1+(extent-1)*(tap*tap/36.)));
                if(offset<=last) continue;
                last=offset;
                int2 q=pixel+side*offset*stepDir;
                int2 edge=min(q,int2(Extent())-1-q);
                if(any(edge<0)) break;
                float z=.045/max(depthMap.Load(int3(q,0)),1e-8);
                float3 d=(z-s.z)*ray+z*(side*offset)*delta;
                float r2=dot(d,d);
                float above=dot(d,s.n);
                if(r2>=.38*.38 || above<=.001) continue;
                float4 other=normalMap.Load(int3(q,0));
                if(!IsStone(other.w)) continue;
                float along=dot(d,eye),across=dot(d,tangent);
                // The back surface is 6 cm deeper along the view ray.
                uint a=SectorPrefix(atan2(across,along)-angle);
                uint b=SectorPrefix(atan2(across,along-.06)-angle);
                uint mask=a^b;
                uint fresh=mask&~occupied;
                occupied|=mask;
                if(!fresh) continue;
                float confidence=smoothstep(.001,.003+.35*span,above);
                confidence*=saturate(min(edge.x,edge.y)/8.)*(1-smoothstep(.12*.12,.38*.38,r2));
                float amount=countbits(fresh)*confidence;
                float3 bounce=0;
                if(colour)
                {
                    float3 l=d*rsqrt(max(1e-9,r2));
                    float cosine=saturate(dot(s.n,l))*saturate(dot(GeometryNormal(other),-l));
                    // The forward alpha is shadowed N.L. Never feed specular,
                    // sky, bloom or last frame's indirect light back into GI.
                    float sunlight=directMap.Load(int3(q,0)).a;
                    bounce=diffuseMap.Load(int3(q,0)).rgb*SunlightColor()*sunlight*cosine;
                }
                sum+=float4(bounce,1)*amount;
            }
        }
    }
    // A conservative partial replacement. DDGI already includes near
    // transport. The remaining fraction retains the validated world light.
    return sum*(.42/(4*32))*smoothstep(.01,.18,front)*(1-smoothstep(8,14,s.z));
}

[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id>=(Extent()+1)/2)) return;
    uint2 pixel=min(id*2+1,Extent()-1);
    SamplePoint s=ReadSurface(pixel);
    float4 value=0;
    if(s.stone && s.key && s.z<14)
    {
        float3 ray=(s.pos-skyView.eyeTime.xyz)/s.z;
        float scale=2*skyView.forwardTan.w/Extent().y;
        float3 dx=skyView.rightAspect.xyz*scale,dy=-skyView.upDebug.xyz*scale;
        uint mode=uint(skyView.effects.w)>>7;
        if(mode==2) value.a=1-InteriorVisibility(pixel,Extent(),s.z,ray,s.n,dx,dy,.045);
        else value=LocalSectors(pixel,s,ray,dx,dy,mode==4);
    }
    contact[id]=value;
}
