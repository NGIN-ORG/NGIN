#include "Lamp.hlsli"
float4 main(Surface p): SV_Target0
{
    // Reject geometry behind the reflection plane.
    clip(p.world.y-p.level-.001);
    float3 d=p.eyeTime.xyz-p.world;
    float distance=max(.001,length(d));
    float3 v=d/distance;
    uint id=(uint)p.material;
    float3 color=p.tint;
    if(id==10)
    {
        float2 at=float2(p.world.x+p.world.z*.41,p.world.y+p.world.z*.57);
        float trees=Noise(at*float2(.713,.24))*.44+Noise(at*.147)*.56;
        float exposure=Noise(at*.037)+.347*Noise(at*.151);
        color*=.193+.209*trees+.471*exposure;
        color+=float3(.101,.129,.19)*exp(-max(0,p.world.y)*.274);
    }
    else if(id==17)
    {
        float2 at=p.world.xy;
        float blind=Noise(float2(at.x*14,at.y*.12));
        float screen=Noise(at*float2(2.4,6.12));
        color*=.22+.61*smoothstep(.26,.813,blind+.41*screen);
    }
    else if(id==16)
    {
        float2 uv=p.local.xy+float2(.76,.19)*p.local.z;
        float mask=Noise(uv*float2(1.16,1.034))+.183*Noise(uv*float2(18,3));
        color*=.131+.69*smoothstep(.334,.936,mask);
        color+=float3(.028,.057,.091);
    }
    else if(id!=8)
    {
        float3 n=dot(v,p.n)<0?-p.n:p.n;
        float3 pos=p.local;
        float2 uv=abs(n.y)>.68?pos.xz:abs(n.x)>.68?pos.zy:pos.xy;
        float relief=0,rough=.68;
        float3 base=p.tint;
        float3 dx=ddx(p.world),dy=ddy(p.world);
        if(distance<34)
        {
            float footprint=max(length(dx),length(dy));
            float high=1-smoothstep(.002,.021,footprint);
            float coarse=Noise(uv*1.72)-.5;
            float stain=Noise(uv*8.73)-.5;
            float dust=(Noise(uv*103)-.5)*high;
            float grit=(Noise(uv*397)-.5)*(1-smoothstep(.0007,.008,footprint));
            base*=1+coarse*.32+stain*.14+dust*.39+grit*.31;
            relief=.00195*dust+.00079*grit;
            if(id==1||id==2||id==6||id==15)
            {
                if(id==15)uv=mul(float2x2(.672,.741,-.741,.672),uv);
                else if(id!=2)uv=uv.yx;
                float2 local=uv;
                float board=uv.y*(id==6?5.4:7.41);
                float index=floor(board);
                local.x+=Hash(index)*13;
                local.y+=.018*Noise(local*float2(1.94,4.2))+.002*Noise(local*float2(13,52));
                float grain=(Noise(local*float2(4,73))-.5)*(1-smoothstep(.006,.04,footprint));
                float streak=Noise(local*float2(6,318))-.5;
                float fiber=(1-smoothstep(.001,.006,footprint))*(.16*sin(local.y*711+grain*3)+.45*streak);
                float depth=abs(frac(board+.5)-.5);
                float joint=id==15?0:1-smoothstep(.002,.037+min(.28,footprint*4),depth);
                float split=id==15?0:1-smoothstep(.01,.08,depth);
                float variation=(Hash(index)-.5)*.394+.69*grain+fiber;
                float wear=smoothstep(.24,.56,coarse*.68+stain*.58+dust*.39+grain*.21);
                if(id==1) base=lerp(base,float3(.177,.133,.079),wear*.78);
                base*=max(.193,1+.69*variation)*lerp(1,.29,joint);
                relief+=.00188*variation-.00245*split;
                rough=id==6?.43:.565;
            }
            if(id==3||id==7)
            {
                float rust=smoothstep(.179,.514,stain*.68+coarse*.34+dust*.63);
                base=lerp(base,float3(.22,.067,.028),rust*.55);
                rough=.343+rust*.27;
            }
            if(id==4||id==5||id==11)
            {
                float mottled=Noise(uv*33)-.5;
                base*=1+stain*.313+mottled*.29+dust*.34;
                relief+=mottled*.003;
            }
            if(id==1||id==4||id==5)
                base*=lerp(.46,1,smoothstep(-.102,.477,pos.y+stain*.22));
            float3 tilt=dx*ddx(relief)/max(1e-8,dot(dx,dx))+dy*ddy(relief)/max(1e-8,dot(dy,dy));
            n=normalize(n-tilt*.47);
        }
        color=Radiance(p,n,base,rough);
    }
    return float4(Haze(color,-v,distance),1);
}
