#include "Daylight.hlsli"
#include "TreeLight.hlsli"
#include "SurfaceNormals.hlsli"

struct Lamp { float4 positionRange, colorRadius; };
struct Settings
{
    Camera camera;
    uint4 counts;       // capacity, frame, paths per receiver, bounces
    float4 strengths;   // lamps, emission, display mode, node count
    float4 jitter;      // projection offset XY, temporal limit, sphere emitters
    float4 canopy;      // World XZ origin and column count per side, zero indoors
    Lamp lights[4];
    uint4 reuse;        // secondary slots, stochastic search, reset secondary history, warmup paths
    uint4 tuning;       // adaptive rays, history limit, variance filter, flags (1 guiding, 2 detail, 4 reset, 8 interleave, 16 quarter, 32 local, 64 skip traced direct)
    float4 displacement, oldForward, oldRight, oldUp;
    float4 roomOrigin, roomStep, outerOrigin, probeCounts; // W of origin/step holds hybrid detail/probe rays
    float4 cascade[8]; // [7] holds geometry invalidation, diagnostic ID, field age and leaf transmission
};
struct Patch
{
    float4 originAge;
    float3 normal;
    uint key;
    float4 r,g,b; // Irradiance coefficients, constant + linear XYZ
    float4 moments; // Running luminance, variance, hidden frames, paths up to convergence
    float4 response; // Smoothed irradiance at the patch normal, relative noise
};

StructuredBuffer<Settings> settings : register(t0);
Texture2D<float> depthMap : register(t1);
Texture2D<float4> normalMap : register(t2);

#include "../../../Packages/NGIN.Renderer.Lighting/shaders/SurfacePatch.hlsli"

struct SamplePoint
{
    float3 pos, n, shading;
    float z, size, parentWeight;
    uint key;
    bool stone, crown;
};

float OriginBias(SamplePoint s)
{
    return s.stone ? PositionError(s.pos,s.z) : .014;
}

float HitBias(float3 from,float3 dir,float distance)
{
    return PositionError(from+dir*distance,distance);
}

uint2 Extent()
{
    return uint2(skyView.resolution.xy*skyView.resolution.z);
}

SamplePoint ReadSurface(uint2 pixel)
{
    SamplePoint s;
    pixel=min(pixel,Extent()-1);
    float4 surface=normalMap.Load(int3(pixel,0));
    float depth=depthMap.Load(int3(pixel,0));
    s.z=.045/max(depth,1e-8);
    float2 ndc=(float2(pixel)+.5)/float2(Extent())*float2(2,-2)+float2(-1,1);
    bool stone=IsStone(surface.w);
    s.stone=stone;
    s.crown=IsCrown(surface.w);
    s.parentWeight=0;
    if(!stone) ndc-=settings[0].jitter.xy;
    float3 dir=skyView.forwardTan.xyz+skyView.forwardTan.w*
       (skyView.rightAspect.xyz*skyView.rightAspect.w*ndc.x+skyView.upDebug.xyz*ndc.y);
    s.pos=skyView.eyeTime.xyz+dir*s.z;
    s.n=normalize(GeometryNormal(surface));
    s.shading=MaterialNormal(surface);
    // Keep fine patches close to the camera. Broader bins on two-sided
    // plants limit churn as the wind moves individual leaves.
    // Anchor architectural patches in world space even as the viewer turns.
    s.size=stone ? .16 : (surface.w<.75 ? .38 : .16)*exp2(floor(log2(max(1,s.z/5))));
    if(s.crown)
    {
        // Stagger splits across parent cells using radial distance.
        // A camera rotation alone must not replace the crown's history.
        float radius=length(s.pos-skyView.eyeTime.xyz);
        float parentSize=radius<14 ? .76 : 1.52;
        float3 parent=floor(s.pos/parentSize);
        float3 delta=(parent+.5)*parentSize-skyView.eyeTime.xyz;
        uint h=MixBits(asuint(parent.x)*73856093u ^ asuint(parent.y)*19349663u ^ asuint(parent.z)*83492791u);
        float split=parentSize*lerp(11,15,(h&255u)/255.);
        s.size=dot(delta,delta)<split*split ? .5*parentSize : parentSize;
    }
    if(stone && (settings[0].tuning.w&2u) && s.z<5)
    {
        // Split an entire parent cell together. Anchor the transition to
        // its world center so rotating in place never changes resolution.
        float3 parent=floor(s.pos/.16);
        float3 delta=(parent+.5)*.16-skyView.eyeTime.xyz;
        uint h=MixBits(asuint(parent.x)*73856093u ^ asuint(parent.y)*19349663u ^ asuint(parent.z)*83492791u);
        float split2=6.25+13*(h&255u)/255.;
        if(uint(settings[0].displacement.w)&8u)
        {
            // Trace both resolutions in a narrow overlap. The extra 8 cm
            // on each side warms an incoming cache before it can dominate
            // and keeps the outgoing cache live on short reversals.
            float distance=length(delta)-sqrt(split2);
            if(distance<.32)
            {
                s.size=.08;
                if(distance>-.32) s.parentWeight=max(.0001,smoothstep(-.24,.24,distance));
            }
        }
        else if(dot(delta,delta)<split2) s.size=.08;
    }
    int3 cell=(int3)floor(s.pos/s.size);
    uint hash=PatchKey(cell,s.n,s.size,s.crown);
    s.key=(surface.w>0 && s.z<(stone?55:40)) ? hash : 0;
    return s;
}

SamplePoint ParentPatch(SamplePoint s)
{
    s.size=.16;
    s.parentWeight=0;
    s.key=PatchKey((int3)floor(s.pos/s.size),s.n,s.size,false);
    return s;
}

static const uint Ways=4;
uint Bucket(uint key) { return key & (settings[0].counts.x-Ways); }
uint GridShift() { return 1+((settings[0].tuning.w>>4)&1u); }
uint2 GridExtent() { return ((Extent()-1)>>GridShift())+1; }
uint2 PixelOf(uint2 cell)
{
    uint shift=GridShift();
    return min((cell<<shift)+(1u<<(shift-1)),Extent()-1);
}
