#include "Particle.hlsli"
Texture2D<float> distances : register(t2);

float Hash(float2 p)
{
    float3 q=frac(p.xyx*.1031);
    q+=dot(q,q.yzx+33.33);
    return frac((q.x+q.y)*q.z);
}
float Noise(float2 p)
{
    float2 f=frac(p),a=floor(p);
    f=f*f*(3-2*f);
    return lerp(lerp(Hash(a),Hash(a+float2(1,0)),f.x),
                lerp(Hash(a+float2(0,1)),Hash(a+1),f.x),f.y);
}
float4 main(Varyings p):SV_Target
{
    uint2 pixel=min(uint2(p.clip.xy*p.screen.z),uint2(p.screen.xy)-1);
    float z=distances.Load(int3(pixel,0));
    if(p.linearDepth.x!=0)z=p.linearDepth.x/max(1e-8,z+p.linearDepth.y);
    float gap=z-p.uvDepth.z;
    if(gap<=0||p.uvDepth.z<.02)discard;
    uint shape=uint(p.info.x);
    float2 q=p.uvDepth.xy*2-1;
    float3 c=p.rgba.rgb;
    float density=1;
    if(shape==1||shape==3)
    {
        float core=exp2(-6*q.y*q.y);
        float edge=saturate((1-abs(q.y))*4);
        density=(.28+.72*core)*edge*saturate((1-abs(q.x))*6);
        if(shape==3)density*=smoothstep(0,.41,p.uvDepth.x)*smoothstep(1,.72,p.uvDepth.x);
        c+=core*max(0,c-1)*.52;
    }
    else if(shape==0)
    {
        float r=dot(q,q);
        density=saturate(1-r)*exp2(-2.2*r);
    }
    else if(shape==4)
    {
        float2 uv=q*1.6+p.variationAge.x*41;
        uv.y-=p.variationAge.y*1.2;
        float n=Noise(uv)*.56+Noise(uv*2.15)*.29+Noise(uv*4.8)*.15;
        float radial=saturate(1-dot(q,q));
        density=radial*radial*saturate(n*2-.42);
        c*=.64+.66*n+.18*q.y;
    }
    float strength=saturate(p.rgba.w)*density*saturate(gap/max(.005,p.info.y*.26));
    float opacity=strength*saturate(1-p.info.z);
    float3 light=c*strength;
    if(p.screen.w==1)return float4(.04,.2,.3,0)*density;
    // Affine composition through one covered, non-refractive glass sheet.
    // For a far sample, P' = transmission * P + reflection * alpha.
    if(p.pane.y>0 && (p.viewPos.z-p.pane.x)*(p.world.z-p.pane.x)<0)
    {
        float3 hit=lerp(p.viewPos,p.world,(p.pane.x-p.viewPos.z)/(p.world.z-p.viewPos.z));
        if(abs(hit.x)<p.pane.y&&hit.y>p.pane.z&&hit.y<p.pane.w)
            light=light*float3(.36,.65,.73)+float3(.035,.072,.095)*opacity;
    }
    return float4(light,opacity);
}
