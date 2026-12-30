// The previous buffer contains incident diffuse light and linear depth.
// Keep direct light, albedo, specular and contact detail out of history.
Texture2D<float4> roomHistory : register(t7);
Texture2D<float4> roomGeometry : register(t8);

float3 ReprojectLight(float3 value,float3 n,float z,float3 ray,float2 pixel,float2 size,
                      float4 displacement,float4 oldF,float4 oldR,float3 oldU,float confidence)
{
    if(!(uint(displacement.w)&1u)) return value;
    // Exact-pixel integration of diffuse irradiance only. Keep the world
    // estimator live. Reject disocclusions and uncovered history texels.
    uint samples=uint(displacement.w)>>4;
    if(samples>1)
    {
        int2 q=int2(pixel);
        float4 old=roomHistory.Load(int3(q,0));
        float4 geometry=roomGeometry.Load(int3(q,0));
        if(old.w>0 && abs(old.w-z)<.001+.001*z && IsStone(geometry.w) &&
           dot(n,GeometryNormal(geometry))>.99)
            return lerp(old.rgb,value,rcp(float(samples)));
    }
    float3 pos=ray*z+displacement.xyz;
    float depth=dot(pos,oldF.xyz);
    if(depth<.045) return value;
    float2 proj=float2(dot(pos,oldR.xyz)/oldR.w,-dot(pos,oldU));
    float2 previous=size*(.5+.5*proj/(oldF.w*depth));
    if(any(previous<.5) || any(previous>size-.5)) return value;

    float4 history=0;
    float footprint=2*oldF.w*depth/size.y;
    float3 horizontal=oldR.xyz*footprint;
    float3 vertical=-oldU*footprint;
    float2 base=floor(previous-.5);
    float3 oldRay=pos/depth;
    // Test the plane at each texel, before interpolation. A single
    // bilinear depth can describe a fictitious wall behind a pillar.
    [unroll] for(int i=0;i<4;i++)
    {
        int2 q=min(int2(size)-1,int2(base)+int2(i&1,i>>1));
        float2 delta=float2(q)+.5-previous;
        float2 area=saturate(1-abs(delta));
        float4 old=roomHistory.Load(int3(q,0));
        old.w=abs(old.w);
        float4 geometry=roomGeometry.Load(int3(q,0));
        float3 other=GeometryNormal(geometry);
        float3 diff=(old.w-depth)*oldRay+(horizontal*delta.x+vertical*delta.y)*(old.w/depth);
        float error=max(abs(dot(n,diff)),abs(dot(other,diff)));
        float span=.003+.0012*depth;
        float w=area.x*area.y*smoothstep(.86,.99,dot(n,other))*(1-smoothstep(span,span*2,error));
        w*=IsStone(geometry.w) && old.w>0 && abs(old.w-depth)<.08+footprint*4;
        history+=w*float4(old.rgb,1);
    }
    if(history.w<.15) return value;
    float3 prior=history.rgb/history.w;
    float speed=length(previous-pixel);
    float3 change=abs(prior-value);
    float3 limit=.009+.42*value;
    float mismatch=max(change.r-limit.r,max(change.g-limit.g,change.b-limit.b));
    float valid=1-smoothstep(.003,.034,mismatch)*confidence;
    float reuse=lerp(.86,.45,smoothstep(1,12,speed))*smoothstep(.15,.83,history.w);
    // World-space patches already integrate stable regions. Keep the
    // longer screen-space history for poorly supported edges.
    reuse*=lerp(1,.48,confidence);
    return lerp(value,clamp(prior,value-limit,value+limit),valid*reuse);
}
