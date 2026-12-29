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
    uint4 tuning;       // adaptive rays, history limit, variance filter, flags (1 guiding, 2 detail, 4 reset, 8 interleave, 16 quarter, 32 local)
    float4 displacement, oldForward, oldRight, oldUp;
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

uint MixBits(uint h)
{
    h ^= h>>16;
    h *= 0x7feb352du;
    h ^= h>>15;
    h *= 0x846ca68bu;
    return h^(h>>16);
}

struct SamplePoint
{
    float3 pos, n, shading;
    float z, size;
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

uint PatchKey(int3 cell,float3 n,float size,bool crown)
{
    // Center a bin on zero. Small normal map changes around a principal
    // axis should not alternate between four unrelated surface histories.
    uint3 axis=(uint3)clamp(round(n*1.8)+2,0,4);
    uint bin=axis.x+5*axis.y+25*axis.z+(crown?128:0);
    uint hash=MixBits(asuint(cell.x)*73856093u ^ asuint(cell.y)*19349663u ^
                      asuint(cell.z)*83492791u ^ (bin<<24) ^ asuint(size));
    return hash|0x80000000u;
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
        if(dot(delta,delta)<6.25+13*(h&255u)/255.) s.size=.08;
    }
    int3 cell=(int3)floor(s.pos/s.size);
    uint hash=PatchKey(cell,s.n,s.size,s.crown);
    s.key=(surface.w>0 && s.z<(stone?55:40)) ? hash : 0;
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
