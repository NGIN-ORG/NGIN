#include "Surface.hlsli"

float3 Landscape(float3 o,float3 d,float time,bool river,float enabled,out float t)
{
    float3 ray=normalize(d), sun=normalize(float3(-.69,.53,-.42));
    float glow=pow(saturate(dot(ray,sun)),6);
    float3 sky=lerp(float3(.82,1,1.3),float3(.12,.34,.65),saturate(ray.y*1.6));
    float3 c=sky+glow*float3(2,1.42,.85);
    float angle=atan2(ray.x,-ray.z);
    [unroll]for(int k=0;k<4;k++)
    {
        float a=angle*5+17*k;
        float peak=Noise(a.xx)*.084+Noise((a*2.7).xx)*.055+.132-.054*k;
        float root=floor(a*14), local=abs(frac(a*14)-.5)*2;
        float h=.015+.095*Hash(root.xx);
        float crown=sqrt(saturate(1-local*local))*h;
        float leaves=Detail(float2(31*a,ray.y*125));
        peak+=crown+leaves*.06;
        float3 ridge=lerp(float3(.013,.052,.044),float3(.43,.64,.83),exp(-k*.61));
        if(ray.y<peak)
        {
            float canopy=smoothstep(.15,.83,leaves+.4*(ray.y-peak)*14);
            c=ridge*(.49+.51*leaves)+float3(.095,.139,.032)*canopy+glow*.091;
            c=lerp(c,sky*.61,saturate((.03-ray.y)*7));
        }
    }
    t=160;
    if(d.y<-.001&&-o.y/d.y<t)
    {
        t=-o.y/d.y;
        float3 p=o+t*d;
        float freq=Detail(p.xz*4.4);
        float fine=Noise(p.xz*float2(80,57));
        float3 moss=lerp(float3(.016,.038,.006),float3(.18,.22,.053),saturate((freq-.23)*1.95));
        float3 soil=lerp(float3(.049,.028,.017),float3(.24,.153,.083),freq);
        float trail=smoothstep(.86,1.18,abs(p.x-.55*sin(p.z*.73))+fine*.15);
        float3 ground=lerp(soil,moss,trail)*(.66+fine*.53);
        ground*=.12+1.23*smoothstep(.34,.62,Detail(p.xz*.44+float2(2.42,3.2)));
        float glints=smoothstep(.82,.93,Noise(float2(p.x*39+p.z*21,p.z*51)));
        ground+=float3(.38,.23,.095)*glints*smoothstep(8.,3.,t);
        ground*=1-.66*smoothstep(-1.,-11.,p.z);
        if(river)
        {
            float creek=length(p.xz*float2(.7,1));
            float waves=Detail(float2(p.x*3,p.z*21-time*3)+freq*1.25);
            float spec=pow(saturate(waves*1.21),10);
            ground=lerp(float3(.015,.056,.055),float3(.13,.25,.24),waves)+spec*float3(.61,.74,.92);
            ground+=smoothstep(2.3,.24,creek+freq)*saturate(waves*1.8-.33)*.74;
            ground*=.36+.56*smoothstep(2.6,.01,abs(p.x));
            ground+=.021*pow(.5+.5*sin(creek*32-time*10),4);
        }
        c=lerp(ground,c,1-exp(-t*.037));
    }
    if(river)
    {
        [loop]for(int i=0;i<38;i++)
        {
            float r=Hash(float2(i,1)),v=Hash(float2(i,2)),f=Hash(float2(i,3));
            float x=i<19?i*.57-5.2:(i%2?1:-1)*(2.21+r*3.1);
            float z=i<19?-1.48-.42*f:5.8*v-1.6;
            float top=i<19?3.86+smoothstep(1.41,2.,abs(x))*(.67+.34*r):r*r*.85+.09;
            float3 n;
            float h=IntersectBox(o,d,float3(x,top*.47-.03,z),float3(.34+r*.4,.53*top,.55+.32*v),n);
            if(h>=t)continue;
            t=h;
            float3 p=o+t*d;
            float2 uv=float2(p.x+p.z,p.y+.49*p.z);
            float grain=Detail(uv*float2(3.2,1.6));
            float seams=Noise(uv*float2(3.7,21)+grain*3);
            float wet=smoothstep(.4,.1,p.y);
            float3 color=lerp(float3(.014,.019,.02),float3(.125,.127,.106),grain);
            color=lerp(color,float3(.032,.066,.013),smoothstep(.53,.71,grain+.22*n.y-.19*wet));
            c=color*(.78+.42*seams)*(.37+.85*saturate(dot(n,sun)))*(.61+v*.54);
            c*=1-wet*.51;
            c+=float3(.01,.023,.034)*saturate(t*.067);
        }
        // The spillway's continuous water sheet follows the fall time of the
        // dispersed strands. The particle-free comparison hides the sheet.
        if(enabled>0&&d.z<-.01)
        {
            float sheet=(-.107-o.z)/d.z;
            float3 p=o+sheet*d;
            float travel=(sqrt(1+19.62*max(0,4-p.y))-1)/9.81;
            float streak=Detail(float2(27*p.x,4*(time-travel)));
            float top=4.0+.044*streak;
            if(sheet>0&&sheet<t&&p.y>0&&p.y<top&&abs(p.x)<1.53+.07*streak)
            {
                float2 flow=float2(p.x*3.1,(time-travel)*2.8);
                float body=Detail(flow+float2(.21*streak,0));
                float thread=Noise(flow*float2(37,3)+body*1.7);
                float3 water=lerp(float3(.036,.16,.17),float3(.61,.86,.88),saturate(body*1.52+streak*.56+thread*.11-.48));
                water*=.59+.53*streak;
                water+=float3(.21,.32,.32)*smoothstep(.62,.85,thread+.11*streak);
                c=lerp(c,water,smoothstep(1.54,1.31,abs(p.x)+.051*thread)*saturate(.31+.76*streak));
            }
        }
        // Fixed concrete lintel and metal wear lip across the crest.
        [unroll]for(int beam=0;beam<5;beam++){
            float3 n;
            float h=IntersectBox(o,d,float3(0,3.88+beam*.081,-.54),float3(2.12,.039,.18),n);
            if(h<t){
                t=h;
                float3 p=o+t*d;
                c=float3(.076,.097,.088)*(.78+.46*Noise(p.xy*41))*(.28+abs(n.y)+beam*.17);
            }
        }
    }
    return c;
}

struct Background {float4 hdr:SV_Target0;float distance:SV_Target1;};
Background main(float4 at:SV_Position,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1,
      nointerpolation float4 eye:TEXCOORD2,nointerpolation float4 options:TEXCOORD3,
      nointerpolation float4 pane:TEXCOORD4,nointerpolation float4 dims:TEXCOORD5,
      nointerpolation float4 ortho:TEXCOORD6)
{
    int kind=int(options.x);
    float depth=150;
    float3 color;
    if(ortho.w>0)
    {
        float2 grid=abs(frac(uv*dims.xy/44)-.5);
        color=lerp(float3(.006,.009,.012),float3(.016,.023,.027),smoothstep(.473,.49,max(grid.x,grid.y)));
    }
    else if(kind==0||kind==4)color=Workshop(eye.xyz,ray,eye.w,options.y,kind==0,depth);
    else color=Landscape(eye.xyz,ray,eye.w,kind==1,options.y,depth);
    if(pane.y>0)
    {
        float t=(pane.x-eye.z)/(ray.z+1e-8);
        float3 p=eye.xyz+ray*t;
        float edge=min(pane.y-abs(p.x),min(p.y-pane.z,pane.w-p.y));
        if(t>0&&t<depth&&edge>-.022)
        {
            if(edge>0)color=color*float3(.36,.65,.73)+float3(.035,.072,.095);
            else {color=float3(.12,.4,.52)*(.5+.5*cos(edge*310));depth=t;}
        }
    }
    if(options.z>0)
    {
        float3 n;
        float pole=IntersectBox(eye.xyz,ray,float3(sin(eye.w*1.6)*1.33,1.5,1.1),float3(.067,2,.07),n);
        if(pole<depth){depth=pole;color=float3(.07,.08,.096)*(.5+.42*n.z);}
    }
    Background bg;
    bg.hdr=float4(color,1);bg.distance=depth;
    return bg;
}
