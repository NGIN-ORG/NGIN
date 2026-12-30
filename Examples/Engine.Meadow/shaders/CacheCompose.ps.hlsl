#include "TreeLight.hlsli"
#include "SurfaceNormals.hlsli"
#if defined(PROBE_FIELD) || defined(HYBRID_GI)
#ifdef HYBRID_GI
#define NGIN_PROBE_DIAGNOSTICS
#endif
#include "ProbeMap.hlsli"
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/ProbeLookup.hlsli"
#endif

Texture2D<float> depthMap : register(t1);
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/InteriorOcclusion.hlsli"
Texture2D<float4> normalMap : register(t2);
Texture2D<float4> albedo : register(t3);
Texture2D<float4> direct : register(t4);
Texture2D<float4> irradiance : register(t5);
#ifdef RESOLVE_LOCAL
Texture2D<float4> local : register(t6);
#endif

#ifdef ROOM_HISTORY
#include "RoomHistory.hlsli"
#endif
#ifdef HYBRID_GI
Texture2D<float4> roomProbes : register(t9);
#include "Hybrid.hlsli"
#endif

// March at most 14 cm towards the sun. Only nearby blockers that
// protrude above the receiver count. At a screen edge, or behind the
// nearest visible surface, retain the world-space visibility.
float Contact(float2 at,float2 size,float z,float3 ray,float3 n,float3 dx,float3 dy,float3 sun)
{
    float pixelSpan=z*length(dy);
    float2 slope=sun.xy*float2(1,-1)/length(dy)-(at-size*.5)*sun.z;
    float blocked=0;
    [unroll] for(int stepIndex=1;stepIndex<=7;++stepIndex)
    {
        float t=stepIndex*.02;
        float projectedZ=z+t*sun.z;
        if(projectedZ<=.045) break;
        float2 uv=at+slope*t/projectedZ;
        float edge=min(min(uv.x,uv.y),min(size.x-uv.x,size.y-uv.y));
        if(edge<0) break;
        int2 ix=int2(uv);
        float other=.045/max(depthMap.Load(int3(ix,0)),1e-8);
        float gap=projectedZ-other;
        float2 offset=float2(ix)+.5-at;
        float3 delta=ray*(other-z)+other*(dx*offset.x+dy*offset.y);
        float above=dot(delta,n);
        float hit=smoothstep(.002,.006+pixelSpan,gap)*(1-smoothstep(.035,.085,gap));
        hit*=smoothstep(.002,.006+pixelSpan,above);
        blocked=max(blocked,hit*saturate(edge/12)*(1-smoothstep(.08,.15,t)));
    }
    return blocked*(1-smoothstep(4,10,z));
}

float4 main(float4 position : SV_Position,nointerpolation float4 info : TEXCOORD0,
            nointerpolation float3 ambient : TEXCOORD1, float3 ray : TEXCOORD2,
            nointerpolation float3 dx : TEXCOORD3,nointerpolation float3 dy : TEXCOORD4,
            nointerpolation uint shift : TEXCOORD5,
            nointerpolation float4 sun : TEXCOORD6,
            nointerpolation float4 power : TEXCOORD7,
            nointerpolation float3 origin : TEXCOORD8
#ifdef PROBE_FIELD
            ,nointerpolation float4 roomOrigin : TEXCOORD9,
            nointerpolation float4 roomStep : TEXCOORD10,
            nointerpolation float4 outerOrigin : TEXCOORD11,
            nointerpolation float4 probeCounts : TEXCOORD12
            ,nointerpolation float leafTransmission : TEXCOORD13
#endif
#ifdef ROOM_HISTORY
            ,nointerpolation float4 displacement : TEXCOORD9,
            nointerpolation float4 oldF : TEXCOORD10,
            nointerpolation float4 oldR : TEXCOORD11,
            nointerpolation float3 oldU : TEXCOORD12,
#ifdef HYBRID_GI
            nointerpolation float4 roomOrigin : TEXCOORD13,
            nointerpolation float4 roomStep : TEXCOORD14,
            nointerpolation float4 probeCounts : TEXCOORD15,
#endif
            out float4 saved : SV_Target1
#endif
            ) : SV_Target0
{
#ifdef ROOM_HISTORY
    saved=0;
#endif
    int2 pixel=int2(position.xy);
    float4 response=albedo.Load(int3(pixel,0));
    float4 forward=direct.Load(int3(pixel,0));
    float3 base=forward.rgb;
    if(info.z==5) return float4(base+response.rgb*response.a*irradiance.Load(int3(pixel,0)).rgb,1);
    if(response.a==0) return float4(info.z==1 || info.z==4?base:0,1);
    int2 center=pixel>>shift;
    if(info.z==3) return float4(irradiance.Load(int3(center,0)).rgb,1);
    float z=.045/max(depthMap.Load(int3(pixel,0)),1e-8);
    float4 normal=normalMap.Load(int3(pixel,0));
    bool stone=IsStone(normal.w);
    float3 n=normalize(GeometryNormal(normal));
    if(info.z>=6 && !stone) return float4(0,0,0,1);
    if(info.z==9)
    {
        float bias=PositionError(origin+ray*z,z)/.003;
        return float4(bias,0,1-bias,1);
    }
    [branch] if(sun.w>0 && z<10 && forward.a>0 && (info.z==1 || info.z==4))
    {
        float visibilityLoss=.58*Contact(position.xy,info.xy,z,ray,n,dx,dy,sun.xyz);
        // No post-tonemap multiplier. Leave emissive geometry, specular,
        // lamp lighting and all indirect transport alone.
        base=max(0,base-visibilityLoss*response.rgb*response.a*power.rgb*forward.a);
    }
#if !defined(PROBE_FIELD) && !defined(CASCADE_GI)
    float4 basis=float4(1,MaterialNormal(normal));
    float3 rejected=0;
    float4 nearby=0;
    float3 sum=0;
    float weight=0;
#endif
#ifdef RESOLVE_LOCAL
    float4 lamps=0;
#endif
#if (!defined(PROBE_FIELD) && !defined(CASCADE_GI)) || defined(RESOLVE_LOCAL)
    int2 last=int2(info.xy)-1;
    int2 plane=int2(0,(last.y>>shift)+1);
    int radius=int(1u<<(shift-1));
    // Linear depth diverges at grazing angles. Two consecutive samples
    // can still lie on exactly the same plane. Test that plane before
    // discarding a neighbor, especially on the alternating half-rate rows.
    [unroll] for(int y=-1;y<=1;++y)
    [unroll] for(int x=-1;x<=1;++x)
    {
        int2 h=clamp(center+int2(x,y),int2(0,0),last>>shift);
        int2 q=min((h<<shift)+radius,last);
#if !defined(PROBE_FIELD) && !defined(CASCADE_GI)
        float4 red=irradiance.Load(int3(h,0));
#endif
        float otherZ=.045/max(depthMap.Load(int3(q,0)),1e-8);
        float4 encoded=normalMap.Load(int3(q,0));
        float3 other=GeometryNormal(encoded);
        float2 delta=float2(q-pixel);
        float3 d=(otherZ-z)*ray+otherZ*(delta.x*dx+delta.y*dy);
        float tolerance=.012+z*info.w*(6*radius)/info.y+.08*abs(otherZ-z);
        float error=abs(dot(n,d))/tolerance;
        bool sameDepth=abs(otherZ-z)<.15+.12*z;
        float angle=dot(n,other);
        float w=rcp(1+error*error*3)*saturate((angle-.55)*2.3);
        if(stone)
        {
            // Validate both planes. A nearby wall just behind a pillar
            // can otherwise be mistaken for an extension of its face.
            float separation=max(abs(dot(d,n)),abs(dot(d,other)));
            float width=.004+.0009*z*radius;
            float compatible=saturate((angle-.68)*4)*(1-smoothstep(width,3*width,separation));
            w*=IsStone(encoded.w)?compatible:0;
        }
        w*=sameDepth;
#if !defined(PROBE_FIELD) && !defined(CASCADE_GI)
        if(info.z==7)
        {
            if(!sameDepth) rejected.x+=1;
            else if(w<.001) rejected.y+=1;
            else if(red.x<0) rejected.z+=1;
        }
#endif
#ifdef RESOLVE_LOCAL
        // A narrow reconstruction preserves slivers of light under curtains.
        // A missing indirect patch must not hide a valid local-light sample.
        float2 kernel=saturate(1-(.45/radius)*abs(delta));
        lamps+=local.Load(int3(h,0))*(kernel.x*kernel.y*w);
#endif
#if !defined(PROBE_FIELD) && !defined(CASCADE_GI)
        w*=red.x>=0;
        w/=1+(.55/(radius*radius))*dot(delta,delta);
        float4 green=irradiance.Load(int3(h+plane,0));
        float4 blue=irradiance.Load(int3(h+plane*2,0));
        float3 light=float3(dot(red,basis),dot(green,basis),dot(blue,basis));
        sum+=w*light;
        // A thin bevel can have no matching face on the coarse grid.
        // Estimate only the local energy scale from adjoining surfaces.
        if(stone && red.x>=0 && IsStone(encoded.w))
        {
            float support=saturate(1-abs(otherZ-z)/(.04+.012*z));
            nearby+=float4(clamp(light,0,.12),1)*support;
        }
        weight+=w;
#endif
    }
#endif
#ifdef CASCADE_GI
    float3 light=info.z==4?0:irradiance.Load(int3(pixel,0)).rgb;
#elif defined(PROBE_FIELD)
    float3 light=0;
    [branch] if(info.z!=4)
    {
        ProbeMap m=SelectProbes(roomOrigin,roomStep,outerOrigin,probeCounts,!stone && probeCounts.w>0);
        float3 p=origin+ray*z;
        if(!stone) p-=z*.5*(dx*info.x*roomOrigin.w-dy*info.y*roomStep.w);
        float3 shading=MaterialNormal(normal);
        if(stone)
            light=SampleIrradiance(irradiance,p,shading,n,m.origin,m.spacing,m.count-1,m.column,true,0).light;
        else
            light=ProbeIrradiance(irradiance,p,shading,m.origin,m.spacing,m.count-1,m.column,true,0);
        if(IsCrown(normal.w))
        {
            float3 back=ProbeIrradiance(irradiance,p,-shading,m.origin,m.spacing,m.count-1,m.column,true,0);
            light=lerp(light,back*LeafTint,leafTransmission);
        }
    }
#else
    if(info.z==7) return float4(rejected/9,1);
    float support=weight;
    // Search beyond the original nine taps only on a poorly supported
    // full-resolution receiver. Reject samples across intervening geometry.
    [branch] if(stone && support<.12)
    {
        [loop] for(int i=0;i<16;++i)
        {
            int t=i&3;
            int2 offset=i<4?int2(t-2,-2):i<8?int2(2,t-2):i<12?int2(2-t,2):int2(-2,2-t);
            int2 h=clamp(center+offset,int2(0,0),last>>shift);
            int2 q=min((h<<shift)+radius,last);
            float4 encoded=normalMap.Load(int3(q,0));
            float3 other=GeometryNormal(encoded);
            if(!IsStone(encoded.w) || dot(n,other)<.84) continue;
            float otherZ=.045/max(depthMap.Load(int3(q,0)),1e-8);
            float mid=.045/max(depthMap.Load(int3((q+pixel)/2,0)),1e-8);
            if(abs(otherZ-z)>.12+.09*z || mid+.018+.004*z<min(otherZ,z)) continue;
            float2 delta=float2(q-pixel);
            float3 d=(otherZ-z)*ray+otherZ*(delta.x*dx+delta.y*dy);
            float span=.006+.001*z*radius;
            float w=saturate(1-max(abs(dot(n,d)),abs(dot(other,d)))/span);
            float4 red=irradiance.Load(int3(h,0));
            if(w<=0 || red.x<0) continue;
            float4 green=irradiance.Load(int3(h+plane,0));
            float4 blue=irradiance.Load(int3(h+plane*2,0));
            w*=.16*saturate(1-support/.12);
            sum+=w*float3(dot(red,basis),dot(green,basis),dot(blue,basis));
            weight+=w;
        }
    }
    bool missing=weight<=.001;
    bool traced=false;
#ifdef ROOM_HISTORY
    // A negative depth requests a sample on the next live frame. Keep
    // requesting while spatial support is absent, including after repair.
    if(stone && missing) saved.w=-z;
#ifdef RESOLVE_LOCAL
    [branch] if(stone && missing && (uint(displacement.w)&2u))
    {
        float4 repair=local.Load(int3(center+plane,0));
        traced=repair.w==1+(pixel.x&1)+2*(pixel.y&1);
        if(traced)
        {
            // A sparse path must not replace a tiny bevel with a sun speck.
            float3 scale=nearby.rgb/max(1,nearby.w);
            sum=.25*min(repair.rgb,.012+1.5*scale);
            weight=.25;
        }
    }
#endif
#endif
    if(info.z==6) return float4(missing && !traced,support<=.001 && !missing,traced,1);
    float confidence=saturate(weight*1.6);
    if(info.z==8) return float4(confidence.xxx,1);
    float3 fallback=ambient*(normal.w<.75?.57:.22)*(.74+.26*n.y);
    if(stone) fallback=.48*nearby.rgb/max(1,nearby.w);
    float3 light=weight>.001?max(0,sum/max(.001,weight)):fallback;
    if(info.z==4) light=0;
#ifdef ROOM_HISTORY
    if(stone && (info.z==1 || info.z==2))
    {
        light=ReprojectLight(light,n,z,ray,position.xy,info.xy,displacement,oldF,oldR,oldU,confidence);
        saved=float4(light,missing?-z:z);
#ifdef HYBRID_GI
        // Keep only surface light in history. Mixing the result back into the
        // next frame would progressively wash out the surface estimate.
        uint debug=uint(probeCounts.w);
        if(debug==10) return float4(roomProbes.Load(int3(pixel,0)).rgb,1);
        ProbeSample probe=SampleIrradiance(roomProbes,origin+ray*z,MaterialNormal(normal),
                                          debug==13?MaterialNormal(normal):n,
                                          roomOrigin.xyz,roomStep.xyz,int3(probeCounts.xyz)-1,0,true,0);
        float3 patch=light;
        float limited,share;
        if(debug==14) probe.validity=1;
        light=HybridLight(probe,patch,confidence,roomOrigin.w,limited,share,debug==15);
        if(debug!=0) return float4(HybridDebug(probe,patch,light,debug,limited,share,roomStep.w),1);
#endif
    }
#endif
#endif
    if(info.z==2) return float4(light,1);
    light*=IndirectShare(normal.w);
    [branch] if(power.w>0 && info.z==1 && stone && z<14)
        light*=InteriorVisibility(pixel,info.xy,z,ray,n,dx,dy,.045);
#ifdef RESOLVE_LOCAL
    light+=lamps.rgb/max(.001,lamps.a);
#endif
    return float4(base+response.rgb*response.a*light,1);
}
