#include "Field.hlsli"
StructuredBuffer<Camera> view : register(t0);
StructuredBuffer<float4> field : register(t1);
StructuredBuffer<float4> draws : register(t2);

float2 Ground(uint start,uint i)
{
    float4 pair=field[start+i/2];
    return (i&1)?pair.zw:pair.xy;
}

float3 Breeze(float3 root,float time,float bend)
{
    float phase=dot(root.xz,float2(.61,.39))-1.65*time;
    float flutter=sin(phase*4.65+1.82*root.y+sin(phase+2.1*root.z));
    float sweep=(sin(phase)+.29*flutter)*(.57+.43*sin(phase*.73));
    return bend*float3(.6+sweep,-.13*sweep*sweep,.35*sweep+.18*flutter);
}

float CoverageAt(uint band,float dist,float reach)
{
    float span=band==0 ? 1-smoothstep(5,reach,dist) :
               band==1 ? (.42+.58*smoothstep(2,17,dist))*(1-smoothstep(30,reach,dist)) :
               band==2 ? smoothstep(26,52,dist)*(1-smoothstep(74,reach,dist)) :
                         1-smoothstep(17,reach,dist);
    return span;
}

GrassPixel main(uint index : SV_VertexID,uint instance : SV_InstanceID)
{
    GrassPixel o=(GrassPixel)0;
    Camera c=view[0];
    uint band=index>>20;
    float4 info=field[band];
    float4 plot=field[uint(info.x)+instance];
    uint header=uint(plot.z);
    float4 tile=field[header];
    uint stride=band?4:5;
    uint blade=(index&0xfffff)/stride;
    uint corner=(index&0xfffff)%stride;
    uint side=uint(info.y);
    float spacing=8.0/info.y;
    float2 cell=plot.xy+float2(blade%side,blade/side)*spacing;
    float2 jitter=float2(Hash(cell*43.7),Hash(cell.yx*19.4+6));
    float2 xz=cell+(.04+.92*jitter)*spacing;
    // Close blades share small, irregular crowns. Keep roots inside the
    // patch so its culling bound always includes every generated blade.
    float2 clump=floor(xz*4)*.25+.125;
    clump+=.13*(float2(Hash(clump*43),Hash(clump*29))-.5);
    if(band==0) xz=lerp(xz,clump,.42*Hash(clump*19));
    // The sample locations are stable in world space across all four
    // terrain grids. Interpolate on the terrain's triangle diagonal.
    float2 g=clamp((xz-tile.xy)/tile.z,0,31.9999);
    uint k=uint(g.y)*33+uint(g.x);
    float2 f=frac(g);
    float2 a=Ground(header+1,k);
    float2 b=Ground(header+1,k+1);
    float2 d=Ground(header+1,k+33);
    float2 e=Ground(header+1,k+34);
    float2 sampleAt=a+(e-a)*min(f.x,f.y)+(b-a)*max(0,f.x-f.y)+(d-a)*max(0,f.y-f.x);
    float3 root=float3(xz.x,sampleAt.x,xz.y);
    float dist=length(root-c.eyeTime.xyz);
    float seed=Hash(cell*17.53+3);
    float chance=Hash(cell*114.97+16);
    float density=smoothstep(.22,.96,sampleAt.y)*smoothstep(.65,1.36,sampleAt.x+.28*(jitter.x-.5));
    float survival=smoothstep(0,.14,density-.86*chance)*smoothstep(.15,.55,sampleAt.y);
    float amount=CoverageAt(band,dist,info.z)*survival;
    if(amount<.001)
    {
        o.position=float4(0,0,-1,1);
        return o;
    }
    float variation=Noise(xz*.8);
    float meadow=Noise(xz*.19);
    float bunch=Noise(xz*2.7+.26*variation);
    float height=(.12+.25*seed+.14*bunch)*(.41+.58*variation+.49*meadow)*(.33+.67*sampleAt.y);
    float angle=6.283185*Hash(cell*51.19+8);
    float2 facing=float2(cos(angle),sin(angle));
    float3 right=float3(-facing.y,0,facing.x);
    float3 tip=float3(facing.x,0,facing.y);
    float t=band?float(corner/2):corner==4?1:float(corner/2)*.57;
    float signEdge=(corner&1)?1:-1;
    float width=band==0? (.004+.005*jitter.y+.00041*dist) : band==2?.48:.225;
    width*=clamp(rsqrt(info.w),.78,1.42);
    float inset=band==0?.021:band==2?.13:.058;
    float3 axis=band?right:normalize(right+tip*(t-.5)*1.12);
    float bend=band?.24:.28+.84*jitter.x;
    float3 stem=root+float3(0,(height+inset)*t-inset,0)*sqrt(amount);
    stem+=tip*height*t*t*bend*amount;
    stem+=axis*signEdge*width*(band?1:1-t)*amount;
    if(band)
    {
        float2 slope=(f.x>f.y?float2(b.x-a.x,e.x-b.x):float2(e.x-d.x,d.x-a.x))/tile.z;
        stem.y+=dot(stem.xz-root.xz,clamp(slope,-1.4,1.4));
    }
    float wind=t*t*height*.22*amount;
    float3 pos=stem+Breeze(root,c.eyeTime.w*c.params.w,wind);
    o.mask=float4(draws[6+uint(tile.w)].xy,band,c.upDebug.w);
    o.uv=float2((step(.5,seed)+.015+.97*(corner&1))*.5,t);
#ifdef FIELD_SHADE
    o.position=float4(SunProjection(pos,c.sun.xyz,c.shadow,c.resolution.w,c.cascades.y),1);
#else
    float3 delta=pos-c.eyeTime.xyz;
    float2 xy=float2(dot(c.rightAspect.xyz,delta)/c.rightAspect.w,dot(c.upDebug.xyz,delta));
    float4 pattern=draws[5];
    o.position=float4(xy/c.forwardTan.w,.045,dot(c.forwardTan.xyz,delta));
    o.position.xy+=pattern.xy*o.position.w;
    o.world=pos;
    o.normal=normalize(float3(0,.61+.45*t,0)+tip*(band?.33:.79)+right*signEdge*(band?.19:.36));
    float dry=saturate(variation*.66+meadow*.65+.52*seed-.53+.21*jitter.x);
    float3 green=lerp(float3(.018,.056,.013),float3(.084,.124,.025),dry);
    green*=lerp(float3(.81,.88,1.08),float3(1.08,1,.89),bunch);
    float straw=smoothstep(.87,.97,Hash(cell.yx*23.1+8))*smoothstep(.36,.88,meadow);
    green=lerp(green,float3(.21,.155,.05),straw*.78);
    o.color=float4(green*(.74+.55*jitter.y)*(band?1.34:1),t);
    o.climate=ToClimate(c);
    float4 page=draws[6+uint(tile.w)];
    o.overlay=.53+.34*cos(page.z*1.14+float3(0,2.1,4.2));
    if(c.upDebug.w==2) o.overlay=lerp(float3(.12,.19,.32),float3(1,.51,.07),1-(page.y-page.x));
    if(c.upDebug.w==3) o.overlay=saturate(page.w/35).xxx;
    if(c.upDebug.w==4) o.overlay=float3(abs(o.normal.y),saturate(o.normal.x),saturate(o.normal.z));
    o.viewport=c.resolution.xy*c.resolution.z;
    float4 prior=draws[2];
    if(prior.w>0)
    {
        // Distance changes both the silhouette and wind amplitude during
        // a transition. Reconstruct the prior blade, even when time is held.
        float oldDist=length(root-draws[1].xyz);
        float oldAmount=CoverageAt(band,oldDist,info.z)*survival;
        if(oldAmount<.001) return o;
        float oldWidth=band ? width : (.004+.005*jitter.y+.00041*oldDist)*clamp(rsqrt(info.w),.78,1.42);
        float3 old=root+float3(0,(height+inset)*t-inset,0)*sqrt(oldAmount);
        old+=tip*height*t*t*bend*oldAmount+axis*signEdge*oldWidth*(band?1:1-t)*oldAmount;
        if(band)
        {
            float2 slope=(f.x>f.y?float2(b.x-a.x,e.x-b.x):float2(e.x-d.x,d.x-a.x))/tile.z;
            old.y+=dot(old.xz-root.xz,clamp(slope,-1.4,1.4));
        }
        old+=Breeze(root,draws[1].w*c.params.w,t*t*height*.22*oldAmount)-draws[1].xyz;
        float z=dot(old,prior.xyz);
        float2 projected=float2(dot(old,draws[3].xyz)/draws[3].w,dot(old,draws[4].xyz));
        o.previous=float3(projected/prior.w+pattern.xy*z,z);
    }
#endif
    return o;
}
