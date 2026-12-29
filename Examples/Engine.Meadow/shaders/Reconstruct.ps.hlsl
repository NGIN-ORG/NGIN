Texture2D<float4> radiance : register(t0);
Texture2D<float> depth : register(t1);
Texture2D<float4> vectors : register(t2);
Texture2D<float4> previous : register(t3);
SamplerState linearClamp : register(s4);

float4 main(float4 at : SV_Position,float3 previousSky : TEXCOORD0,
            nointerpolation float2 controls : TEXCOORD1
#ifdef INSPECT_HISTORY
            ,out float4 diagnostic : SV_Target1
#endif
            ) : SV_Target0
{
    uint w,h;
    radiance.GetDimensions(w,h);
    int2 pixel=int2(at.xy);
    float4 motion=vectors.Load(int3(pixel,0));
    float3 center=radiance.Load(int3(pixel,0)).rgb;
    float rawDepth=depth.Load(int3(pixel,0));
    float z=.045/max(rawDepth,.000001);
    if(rawDepth==0 && previousSky.z>0)
    {
        float2 before=.5+float2(.5,-.5)*previousSky.xy/previousSky.z;
        motion=float4(before-at.xy/float2(w,h),z,1);
    }
    // Store the coverage class in the sign of depth. A gap revealing
    // background this frame can still identify last frame's leaf.
    bool leaf=motion.w>1;
    if(leaf) motion.w-=1;
    float storedDepth=leaf?-z:z;
    float2 uv=at.xy/float2(w,h)+motion.xy;
    // The alpha channel holds the depth of the surface at this tap on
    // the previous frame. Rejected samples start a fresh accumulation.
#ifdef INSPECT_HISTORY
    // Keep diagnostics in a separate target so future history stays clean.
    diagnostic=controls.y==1 ? float4(0,0,0,1) :
               motion.w<=0 ? float4(.94,.12,.19,1) : float4(.89,.18,.97,1);
#endif
    if(motion.w<=0 || any(uv<=0) || any(uv>=1))
        return float4(center,storedDepth);
    float4 last=previous.SampleLevel(linearClamp,uv,0);
    // Color can be reconstructed bilinearly. Interpolating a sky depth
    // with a leaf depth would invent a surface that never existed.
    int2 prevPixel=clamp(int2(uv*float2(w,h)),0,int2(w,h)-1);
    float priorDepth=previous.Load(int3(prevPixel,0)).w;
    float priorZ=abs(priorDepth);
    float confidence=1-smoothstep(.008,.045,abs(priorZ-motion.z)/max(.4,motion.z));
    float speed=length(motion.xy*float2(w,h));
    // At a stationary silhouette, jitter alternates which of two surfaces
    // covers the pixel. Reuse its resolved coverage only if the previous
    // depth is still represented locally. Motion and cuts keep strict tests.
    float edge=0;
    float initial=confidence;
    float3 lo=center, hi=center,mean=0;
    [unroll] for(int y=-1;y<=1;++y)
    [unroll] for(int x=-1;x<=1;++x)
    {
        int2 ix=clamp(pixel+int2(x,y),0,int2(w,h)-1);
        float3 c=radiance.Load(int3(ix,0)).rgb;
        if(confidence<1 && speed<3)
        {
            float neighbor=.045/max(depth.Load(int3(ix,0)),.000001);
            edge=max(edge,1-smoothstep(.01,.04,abs(priorZ-neighbor)/max(.4,neighbor)));
        }
        lo=min(lo,c);
        hi=max(hi,c);
        mean+=c/9;
    }
    float3 extent=max(.004,.48*(hi-lo));
    float3 safe=clamp(last.rgb,max(lo,mean-extent),min(hi,mean+extent));
    edge*=1-smoothstep(.12,3,speed);
    safe=lerp(safe,clamp(last.rgb,lo,hi),edge);
    confidence=max(confidence,.96*edge);
    float weight=lerp(.925,.37,smoothstep(.35,22,speed))*confidence*motion.w;
    float reactive=0;
    if(controls.x>0)
    {
        // A passing shadow changes radiance on the *same* receiver. Test
        // unclamped light so the neighbourhood clamp cannot hide the change.
        // Tolerate coverage jitter on leaves when the camera is stationary.
        float3 luma=float3(.2126,.7152,.0722);
        float change=dot(abs(last.rgb-center),luma)/(.065+dot(max(last.rgb,center),luma));
        float highlight=smoothstep(1.6,4,max(dot(last.rgb,luma),dot(center,luma)));
        reactive=smoothstep(.22,.8,change)*lerp(.8,1,highlight);
        // The current subsample can differ even on a static edge. Use
        // changes in the local mean for slow motion, never a single tap.
        float shift=dot(abs(last.rgb-mean),luma)/(.08+dot(max(last.rgb,mean),luma));
        float coherence=smoothstep(.35,.8,shift);
        float moving=smoothstep(.15,1.4,speed);
        reactive*=lerp(.24*coherence,1,moving)*lerp(1,.12,edge);
        // Keep subpixel coverage only while the same silhouette is present.
        // Fast motion and fading tile masks cannot resurrect a missed depth.
        float disocclusion=(1-initial)*smoothstep(.15,1.8,speed);
        weight*=1-max(reactive,disocclusion);
        weight*=lerp(1,lerp(.65,1,smoothstep(.45,.94,motion.w)),moving);

        // A thin leaf often misses every neighbour at the next jitter
        // phase. Accept its integrated coverage in the local colour range
        // only at subpixel speeds, with separate bounds for real motion.
        if(leaf || priorDepth<0)
        {
            float coverage=(1-smoothstep(.045,.32,speed))*smoothstep(.65,.98,motion.w);
            float3 bounded=clamp(last.rgb,lo,hi);
            safe=lerp(safe,bounded,coverage);
            weight=lerp(weight,.956*(1-reactive),coverage);
        }
    }
#ifdef INSPECT_HISTORY
    float3 cause=float3(.12,.77,.44)*weight;
    if(motion.w<.9) cause=float3(.16,.76,.98);
    if(reactive>.35) cause=float3(1,.64,.08);
    if(initial<.5) cause=float3(.2,.3,1);
    diagnostic=float4(controls.y==1 ? weight.xxx : cause,1);
#endif
    return float4(lerp(center,safe,weight),storedDepth);
}
