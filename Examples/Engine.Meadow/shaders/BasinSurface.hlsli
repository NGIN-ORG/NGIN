// Each material has sRGB BC7 colour, BC5 tangent XY and linear BC7
// (ambient occlusion, roughness, displacement). Gradients always describe
// the unwrapped projection, even on a boundary between material IDs.
Texture2D<float4> scans[27] : register(t15);

struct SampledSoil
{
    float3 color, normal, properties;
};

float3 TangentNormal(float2 xy,float strength)
{
    xy = (xy*2-1)*float2(strength,-strength);
    return float3(xy,sqrt(saturate(1-dot(xy,xy))));
}

SampledSoil ProjectScan(uint id,float2 uv,float2 u,float2 v,float3 n,float3 dx,float3 dy,float strength)
{
    SampledSoil s;
    s.color=scans[NonUniformResourceIndex(id)].SampleGrad(tiled,uv,u,v).rgb;
    float2 xy=scans[NonUniformResourceIndex(id+1)].SampleGrad(tiled,uv,u,v).xy;
    s.properties=scans[NonUniformResourceIndex(id+2)].SampleGrad(tiled,uv,u,v).rgb;
    s.normal=Perturb(n,TangentNormal(xy,strength),dx,dy,u,v);
    return s;
}

SampledSoil BlendSoil(SampledSoil a, SampledSoil b, float weight)
{
    float edge=weight*(1-weight);
    float t=saturate(weight+edge*1.65*(b.properties.b-a.properties.b));
    a.color=lerp(a.color,b.color,t);
    a.normal=normalize(lerp(a.normal,b.normal,t));
    a.properties=lerp(a.properties,b.properties,t);
    return a;
}

SampledSoil GroundLayer(uint id,float2 pos,float2 dx,float2 dy,float3 n,float3 wx,float3 wy,
                        float scale,float2 axis)
{
    float2x2 rotate=float2x2(axis.x,-axis.y,axis.y,axis.x)*scale;
    return ProjectScan(id,mul(rotate,pos),mul(rotate,dx),mul(rotate,dy),n,wx,wy,.82);
}

void BasinGround(Pixel p,float3 dx,float3 dy,inout float3 base,inout float3 n,inout float ao,inout float rough)
{
    float3 at=p.localWind.xyz;
    float wetBank=1-smoothstep(.05,1.65,at.y);
    float3 up=abs(n);
    float rock=p.surface.x==116 ? 1 : max(1-smoothstep(.43,.85,up.y),smoothstep(134,200,at.y));
    float2 pos=at.xz+.08*at.y;
    float2 gx=dx.xz+.08*dx.y,gy=dy.xz+.08*dy.y;
    float fleck=Noise(pos*.74)-.5;
    float season=Noise(pos*.083+.41*fleck);
    float3 tint=base;
    SampledSoil soil=(SampledSoil)0;
    [branch] if (rock<1)
    {
        // The large and small domains have independent directions. Break
        // up repeating clumps without a discontinuity in derivatives.
        float2 offset=float2(Noise(pos*.32),Noise(pos*.32+31))*.29;
        soil=GroundLayer(0,pos+offset,gx,gy,n,dx,dy,.31,float2(.8,.6));
        soil.color*=float3(.94,1.04,.81);
        float path=saturate(p.uv.x+(fleck*.96)*p.uv.x*(1-p.uv.x));
        float litter=saturate(p.uv.y+(.5-season+fleck)*p.uv.y*(1-p.uv.y));
        [branch] if (litter>.005 && wetBank<1)
        {
            SampledSoil fallen=GroundLayer(3,pos,gx,gy,n,dx,dy,.49,float2(.28,-.96));
            soil=BlendSoil(soil,fallen,litter);
        }
        [branch] if (path>.005)
        {
            SampledSoil dirt=GroundLayer(6,pos,gx,gy,n,dx,dy,.54,float2(.96,.28));
            dirt.color*=float3(1.09,.79,.55);
            soil=BlendSoil(soil,dirt,path);
        }
        [branch] if (wetBank>0)
        {
            SampledSoil bank=GroundLayer(9,pos,gx,gy,n,dx,dy,.4,float2(.6,.8));
            bank.color*=float3(.65,.55,.44)*lerp(.42,1,smoothstep(-.1,.46,at.y));
            soil=BlendSoil(soil,bank,wetBank);
        }
        soil.color*=lerp(float3(.82,.92,1.01),float3(1.33,1.12,.84),season)*(.95+.22*fleck);
        soil.color*=lerp(.73,1.08,saturate(dot(tint,float3(2,6,1))));
    }
    [branch] if (rock>0)
    {
        // A three-axis projection preserves texel density around corners.
        float3 w=up*up;
        w*=w;
        w/=max(.001,w.x+w.y+w.z);
        float scale=.235;
        SampledSoil a=ProjectScan(15,at.zy*scale,dx.zy*scale,dy.zy*scale,n,dx,dy,1.03);
        SampledSoil b=ProjectScan(15,at.xz*scale,dx.xz*scale,dy.xz*scale,n,dx,dy,1.03);
        SampledSoil c=ProjectScan(15,at.xy*scale,dx.xy*scale,dy.xy*scale,n,dx,dy,1.03);
        SampledSoil face;
        face.color=(a.color*w.x+b.color*w.y+c.color*w.z)*(.55+8*tint);
        face.normal=normalize(a.normal*w.x+b.normal*w.y+c.normal*w.z);
        face.properties=a.properties*w.x+b.properties*w.y+c.properties*w.z;
        float moss=p.surface.x==116?p.uv.x:saturate(1-rock);
        moss*=smoothstep(.17,.85,n.y)*saturate(.88+fleck*1.4);
        [branch] if(moss>.01)
        {
            SampledSoil cover=GroundLayer(12,pos,gx,gy,n,dx,dy,.74,float2(.8,-.6));
            cover.color*=float3(.46,.51,.36);
            face=BlendSoil(face,cover,moss);
        }
        soil=BlendSoil(soil,face,rock);
    }
    base=lerp(soil.color,tint,.19);
    n=soil.normal;
    rough=soil.properties.g;
    ao*=lerp(.32,1,soil.properties.r);
}
