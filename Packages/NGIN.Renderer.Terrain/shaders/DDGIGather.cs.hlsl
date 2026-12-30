#include "SurfaceCache.hlsli"
#include "DDGI.hlsli"

StructuredBuffer<float4> atlas : register(t4);
RWTexture2D<float4> result : register(u8);

Texture2D<float4> contact : register(t5);

// Reconstruct the replacement fraction and its premultiplied bounce
// together. A pixel with no compatible tap keeps its exact DDGI result.
float3 ApplyContact(uint2 pixel,SamplePoint s,float3 light)
{
    float3 ray=(s.pos-skyView.eyeTime.xyz)/s.z;
    float scale=2*skyView.forwardTan.w/Extent().y;
    float3 dx=skyView.rightAspect.xyz*scale,dy=-skyView.upDebug.xyz*scale;
    float4 total=0;
    float weights=0;
    [unroll] for(int y=-1;y<=1;++y)
    [unroll] for(int x=-1;x<=1;++x)
    {
        int2 h=int2(pixel/2)+int2(x,y);
        if(any(h<0) || any(h>=int2((Extent()+1)/2))) continue;
        int2 q=min(h*2+1,int2(Extent())-1);
        float4 encoded=normalMap.Load(int3(q,0));
        float z=.045/max(depthMap.Load(int3(q,0)),1e-8);
        float2 offset=float2(q)-float2(pixel);
        float3 d=(z-s.z)*ray+z*(dx*offset.x+dy*offset.y);
        float3 n=GeometryNormal(encoded);
        float separation=max(abs(dot(d,s.n)),abs(dot(d,n)));
        float w=saturate(1-separation/(.002+.35*s.z*scale))*smoothstep(.85,.98,dot(n,s.n));
        w*=IsStone(encoded.w) && abs(z-s.z)<.06+5*s.z*scale;
        w*=rcp(1+.6*dot(offset,offset));
        total+=w*contact.Load(int3(h,0));
        weights+=w;
    }
    total/=max(.1,weights);
    float edge=min(min(pixel.x,pixel.y),min(Extent().x-1-pixel.x,Extent().y-1-pixel.y));
    return light+saturate(edge/12.)*(total.rgb-total.a*light);
}

uint3 Lobes(float3 d)
{
    return uint3(0,2,4)+uint3(d<0);
}

float3 Irradiance(uint base,float3 n)
{
    uint3 f=Lobes(n)+base+2;
    float3 w=n*n;
    return atlas[f.x].rgb*w.x+atlas[f.y].rgb*w.y+atlas[f.z].rgb*w.z;
}

float2 DistanceTap(uint base,int2 xy)
{
    // The opposite half of an octahedron's edge is its own continuation.
    // Mirror both axes at corners. No padded tile or border pass is needed.
    if(xy.x<0 || xy.x>7) xy=int2(clamp(xy.x,0,7),7-xy.y);
    if(xy.y<0 || xy.y>7) xy=int2(7-xy.x,clamp(xy.y,0,7));
    return UnpackDistance(atlas[base+8+2*xy.y+xy.x/4][xy.x%4]);
}

float2 DistanceMoments(uint base,float3 d,bool directional)
{
    if(!directional)
    {
        uint3 f=Lobes(d)+base+2;
        float3 w=d*d;
        return UnpackDistance(atlas[f.x].w)*w.x+UnpackDistance(atlas[f.y].w)*w.y+
               UnpackDistance(atlas[f.z].w)*w.z;
    }
    float2 uv=EncodeOct(d)*8-.5;
    int2 cell=int2(floor(uv));
    float2 f=frac(uv);
    float2 a=lerp(DistanceTap(base,cell),DistanceTap(base,cell+int2(1,0)),f.x);
    float2 b=lerp(DistanceTap(base,cell+int2(0,1)),DistanceTap(base,cell+1),f.x);
    return lerp(a,b,f.y);
}

// Evaluate the receiver with each level's own bias, normal support and
// distance visibility. Never darken a valid parent by mixing in empty cells.
float4 GatherLevel(SamplePoint s,uint level,uint diagnostic)
{
    Grid g=ProbeGrid(level);
    float unit=min(g.spacing.x,min(g.spacing.y,g.spacing.z));
    float3 receiver=s.pos+s.n*(.10*unit);
    float3 pos=(receiver-g.origin)/g.spacing;
    float fade=1;
    if(level)
    {
        // The lattice centre is floor(eye / spacing). Follow its continuous
        // midpoint instead, reserving half a cell at both ends so the whole
        // trilinear footprint survives a scroll. Frozen grids stay frozen.
        bool scrolling=(uint(settings[0].cascade[0].z)&8u)!=0;
        float3 relative=scrolling ? (receiver-skyView.eyeTime.xyz)/g.spacing+.5
                                  : pos-.5*(g.size-1);
        float3 edge=.5*g.size-1-abs(relative);
        // The 16-row grid has only two thirds the horizontal span. Scale
        // the ramp with it so the floor still gets the finest probes.
        float3 ramp=edge*(12.0/g.size);
        fade=smoothstep(0,1,min(ramp.x,min(ramp.y,ramp.z)));
    }
    if(fade<=0) return 0;
    pos=clamp(pos,0,float3(g.size-1));
    int3 k=min(int3(pos),g.size-2);
    float3 f=pos-k;
    float3 light=0;
    float support=0,visible=0,age=0,relocation=0;
    bool directional=(uint(settings[0].cascade[0].z)&4u)!=0;
    [loop] for(uint j=0;j<8;j++)
    {
        int3 offset=int3(j&1,(j>>1)&1,j>>2);
        uint base=CellAddress(g,k+offset);
        float4 placement=atlas[base];
        if(placement.w<=0) continue;

        float3 probe=g.origin+(k+offset)*g.spacing+placement.xyz;
        float side=dot(probe-s.pos,s.n)/unit;
        if(side<=0) continue;
        float3 v=receiver-probe;
        // Use the surface itself for the wall test. Normal bias should
        // not push the test point through an adjacent thin partition.
        uint3 walls=asuint(atlas[base+24].xyz);
        float3 deltaToSurface=s.pos-probe;
        float3 extent=f16tof32((walls>>(16*uint3(deltaToSurface<0)))&65535u);
        // Permit reconstruction error only along the receiving normal. A
        // uniform millimetre of slack reaches through a perpendicular jamb.
        if(any(abs(deltaToSurface)>extent+.001*abs(s.n))) continue;
        float distance=max(length(v),1e-5);
        float2 m=DistanceMoments(base,v/distance,directional);
        float variance=max(.0006*unit*unit,m.y-m.x*m.x);
        float delta=max(0,distance-m.x-.035*unit);
        float visibility=variance/(variance+delta*delta);
        visibility*=visibility;
        float3 tri=lerp(1-f,f,offset);
        float w=tri.x*tri.y*tri.z*smoothstep(0,.20,side);
        visible+=w;
        w*=visibility;
        light+=Irradiance(base,s.shading)*w;
        support+=w;
        if(diagnostic==21) age+=w*(settings[0].cascade[0].x-atlas[base+1].w);
        if(diagnostic==22) relocation+=w*length(placement.xyz)/unit;
    }
    if(support<1e-5) return 0;
    light/=support;
    if(diagnostic==20) light=level==2?float3(1,.4,.06):(level?float3(.12,.85,.23):float3(.06,.3,1));
    if(diagnostic==21) light=saturate(age/(support*60));
    if(diagnostic==22) light=saturate(relocation/(support*.44));
    if(diagnostic==23) light=saturate(support/visible);
    if(diagnostic==24) light=saturate(support);
    return float4(light,level?fade*smoothstep(.01,.20,support):1);
}

[numthreads(8,8,1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(pixel>=Extent())) return;
    SamplePoint s=ReadSurface(pixel);
    float3 value=0;
    float weight=0;
    if(s.key)
    {
        int levels=int(settings[0].cascade[0].y);
        uint diagnostic=uint(settings[0].cascade[0].w);
        [loop] for(int level=levels-1;level>=0 && weight<.999;level--)
        {
            float4 sampleLevel=GatherLevel(s,level,diagnostic);
            float w=(1-weight)*sampleLevel.w;
            value+=w*sampleLevel.rgb;
            weight+=w;
        }
    }
    float3 light=value/max(weight,.00001);
    [branch] if((uint(skyView.effects.w)>>7)>=2 && settings[0].cascade[0].w==0 && s.stone && weight>0 && s.z<14)
        light=ApplyContact(pixel,s,light);
    result[pixel]=float4(light,weight);
}
